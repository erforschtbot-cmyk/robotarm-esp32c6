// ============================================================
// L One Robotic Arm 2.0 - ESP32-C6 Controller  (v4)
//
//   Base      = TT-Getriebemotor  -> DRV8833 (GPIO 4 PWM / GPIO 5 PWM)
//   Gelenk 1  = 9G Servo 360°     -> GPIO 6
//   Gelenk 2  = 9G Servo 360°     -> GPIO 10
//   Greifer   = 9G Servo 180°     -> GPIO 11
//
// Zwei Betriebsmodi, umschaltbar zur Laufzeit (NVS "mode"):
//   MODE_WIFI   = Web-UI auf Port 8088 + OTA
//   MODE_ZIGBEE = Zigbee-Endgeraet am ioBroker-Zigbee-Adapter
//
// Umschalten:
//   WLAN  -> Zigbee : Button "ZIGBEE-MODUS" in der Web-UI
//   Zigbee -> WLAN  : Datenpunkt "wlan" = 1 (Analog-Output, EP 6)
//   Notfall: kommt in Zigbee nach 180 s keine Verbindung zustande,
//            bootet das Geraet selbststaendig zurueck in den WLAN-Modus.
// ============================================================

#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <Preferences.h>
#include <Update.h>
#include "esp_timer.h"
#include "driver/gpio.h"
#include "sdkconfig.h"
#include <DNSServer.h>

// Zugangsdaten sind optional: liegen sie in secrets.h, wandern sie beim ersten
// Start ins NVS. Ohne secrets.h startet das Geraet in den WLAN-Setup-Modus.
#if __has_include("secrets.h")
#include "secrets.h"
#endif
#ifndef WIFI_SSID
#define WIFI_SSID ""
#endif
#ifndef WIFI_PASS
#define WIFI_PASS ""
#endif
#ifndef OTA_PASS
#define OTA_PASS ""
#endif

// Zigbee-Code nur, wenn der Core mit Zigbee-Modus gebaut wird
// (CONFIG_ZB_ENABLED steht bei C6 auch ohne Zigbee-Modus auf 1)
#if defined(ZIGBEE_MODE_ED) || defined(ZIGBEE_MODE_ZCZR)
#define ARM_HAS_ZIGBEE 1
#include <Zigbee.h>
#else
#define ARM_HAS_ZIGBEE 0
#endif

// ---------------- Pins ----------------
const char *FW_VERSION = "v5.4.4";
const int M_PWM = 4, M_DIR = 5;
const int S_J1  = 6;
const int S_J2  = 10;
const int S_GRIP = 11;
const int GRIP_MIN = 80;   // mechanischer Anschlag: nicht unter 80 Grad

// ---------------- Betriebsmodus ----------------
#define MODE_WIFI   0
#define MODE_ZIGBEE 1
uint8_t g_mode = MODE_WIFI;

// ---------------- Feste Geschwindigkeiten ----------------
const int SPEED_BASE = 70;   // %
const int SPEED_J1   = 35;   // % (AUTO-Geschwindigkeit Gelenk 1)
const int SPEED_J2   = 35;   // % (AUTO-Geschwindigkeit Gelenk 2)

// Base: 8 s = 360° bei 100%  ->  45°/s ; bei 70% = 31.5°/s
const float BASE_DEG_PER_SEC = 45.0f * 0.70f;
const float BASE_LIMIT_DEG   = 120.0f;

// ---------------- Zustand ----------------
volatile int g_base = 0, g_j1 = 0, g_j2 = 0, g_grip = 90;
volatile uint32_t g_us1 = 1500, g_us2 = 1500, g_us3 = 1500;
volatile bool g_servoOn = true;
uint32_t g_lastMove = 0;
// Totmann fuer die Web-Oberflaeche: solange der Regler gehalten wird, schickt
// die Seite alle 200 ms ein Update. Bleibt es aus (Loslassen, Paketverlust),
// stoppen Basis und Gelenke nach 800 ms von selbst.
bool     g_webHold   = false;
uint32_t g_webCmdAt  = 0;
const uint32_t SERVO_HOLD_MS = 2500;   // Nachlauf, danach Pulse aus

WebServer server(8088);
WebServer setupServer(80);
DNSServer dns;
esp_timer_handle_t servo_timer = nullptr;
Preferences prefs;

String g_ssid, g_wpass, g_host;
bool   g_setupMode = false;

void startSetupPortal(bool keepSta);
void stopSetupPortal();

// ---- Befehls-Log (Ringpuffer) ----
#define LOGN 24
String g_log[LOGN];
uint8_t g_logIdx = 0;
void addLog(const String &s) {
  g_log[g_logIdx % LOGN] = String(millis()) + " " + s;
  g_logIdx++;
}
uint32_t g_boots = 0;
const char *g_rstReason = "?";

// ---------------- AUTO ----------------
bool     g_auto = false;
bool     g_inEp = false;
uint32_t g_nextEpAt = 0;
uint32_t g_epEndAt = 0;
uint32_t g_lastMs = 0;

bool  epBase = false, epJ1 = false, epJ2 = false;
uint32_t tBase = 0, tJ1 = 0, tJ2 = 0, tGrip = 0;
int   dirBase = 1, dirJ1 = 1, dirJ2 = 1;
float basePos = 0.0f;
int   gripTarget = 90;
bool  returning = false;
uint32_t retEndAt = 0;

// ---------------- Servo-Pulse ----------------
void IRAM_ATTR servoPulse(void *arg) {
  if (!g_servoOn) {
    gpio_set_level((gpio_num_t)S_J1, 0);
    gpio_set_level((gpio_num_t)S_J2, 0);
    gpio_set_level((gpio_num_t)S_GRIP, 0);
    return;
  }
  uint32_t p[3];
  int pin[3];
  p[0] = g_us1; pin[0] = S_J1;
  p[1] = g_us2; pin[1] = S_J2;
  p[2] = g_us3; pin[2] = S_GRIP;

  for (int i = 0; i < 3; i++) gpio_set_level((gpio_num_t)pin[i], 1);

  int order[3] = {0, 1, 2};
  for (int i = 0; i < 2; i++)
    for (int j = i + 1; j < 3; j++)
      if (p[order[j]] < p[order[i]]) { int t = order[i]; order[i] = order[j]; order[j] = t; }

  uint32_t prev = 0;
  for (int i = 0; i < 3; i++) {
    uint32_t cur = p[order[i]];
    if (cur > prev) esp_rom_delay_us(cur - prev);
    gpio_set_level((gpio_num_t)pin[order[i]], 0);
    prev = cur;
  }
}

// ---------------- Ausgabe ----------------
void applyAll() {
  int s = constrain(g_base, -100, 100);
  int duty = (abs(s) * 1023) / 100;
  if (s >= 0) { ledcWrite(M_PWM, duty); ledcWrite(M_DIR, 0); }
  else        { ledcWrite(M_PWM, 0);    ledcWrite(M_DIR, duty); }

  g_us1 = 1500 + (constrain(g_j1, -100, 100) * 500) / 100;
  // Gelenk 2 laeuft gegenlaeufig: gleicher Betrag (gleiche Geschwindigkeit),
  // nur die Richtung ist umgedreht.
  g_us2 = 1500 - (constrain(g_j2, -100, 100) * 500) / 100;
  g_us3 = 500 + (uint32_t)((constrain(g_grip, GRIP_MIN, 180) / 180.0f) * 2000.0f);
}

void stopMotors() {
  g_auto = false;
  returning = false;
  g_inEp = false;
  epBase = epJ1 = epJ2 = false;
  g_base = 0; g_j1 = 0; g_j2 = 0;
  applyAll();
}

// ---------------- AUTO-Logik ----------------
void startEpisode(uint32_t now) {
  g_inEp = true;
  returning = false;
  g_epEndAt = now + random(5000, 15000);

  // AUTO bewegt nur noch die Gelenke + Greifer. Die Basis (Drehteller)
  // bleibt immer stehen, damit sich der Arm nicht dreht.
  epBase = false;
  epJ1 = random(0, 2);
  epJ2 = !epJ1 || random(0, 2);
  if (!epJ1 && !epJ2) epJ1 = true;

  tBase = now; tJ1 = now; tJ2 = now; tGrip = now;
  dirBase = random(0, 2) ? 1 : -1;
  dirJ1 = random(0, 2) ? 1 : -1;
  dirJ2 = random(0, 2) ? 1 : -1;
  gripTarget = random(GRIP_MIN, 181);
}

void endEpisode(uint32_t now) {
  g_inEp = false;
  epBase = epJ1 = epJ2 = false;
  g_j1 = 0; g_j2 = 0;
  // Base zurueck zur Mitte
  if (fabs(basePos) > 3.0f) {
    returning = true;
    retEndAt = now + 6000;
    dirBase = (basePos > 0) ? -1 : 1;
    g_base = SPEED_BASE * dirBase;
  } else {
    g_base = 0;
  }
  gripTarget = random(GRIP_MIN, 181);
  g_nextEpAt = now + (uint32_t)random(180000, 600001);  // 3..10 Minuten
}

void autoTick() {
  uint32_t now = millis();
  uint32_t dt = now - g_lastMs;
  if (dt > 200) dt = 200;
  g_lastMs = now;

  // Rueckkehr zur Mitte
  if (returning) {
    basePos += dirBase * BASE_DEG_PER_SEC * (dt / 1000.0f);
    if ((dirBase < 0 && basePos <= 0) || (dirBase > 0 && basePos >= 0) || now > retEndAt) {
      basePos = 0; returning = false; g_base = 0;
    }
    g_lastMove = now;
    g_servoOn = true;
    applyAll();
    return;
  }

  if (!g_inEp) {
    g_base = 0;
    applyAll();
    if (now >= g_nextEpAt) startEpisode(now);
    return;
  }
  // --- Basis: bleibt im AUTO-Modus immer stehen ---
  g_base = 0;

  // --- Gelenk 1 / 2: 0.5..3 s pro Richtung ---
  if (epJ1) {
    if (now >= tJ1) { dirJ1 = random(0, 2) ? 1 : -1; tJ1 = now + random(500, 3000); }
    g_j1 = SPEED_J1 * dirJ1;
  } else g_j1 = 0;

  if (epJ2) {
    if (now >= tJ2) { dirJ2 = random(0, 2) ? 1 : -1; tJ2 = now + random(500, 3000); }
    g_j2 = SPEED_J2 * dirJ2;
  } else g_j2 = 0;

  // --- Greifer: schnelle Wechsel 75..180 ---
  if (now >= tGrip) {
    gripTarget = random(GRIP_MIN, 181);
    tGrip = now + random(300, 1500);
  }
  g_grip = gripTarget;

  if (now >= g_epEndAt) endEpisode(now);

  g_lastMove = now;
  g_servoOn = true;
  applyAll();
}

// ============================================================
//  ZIGBEE-MODUS
// ============================================================
#if ARM_HAS_ZIGBEE

// Endpunkte: 1-6 = Befehle (Analog Output), 11-14 = Istwerte (Analog Input)
ZigbeeAnalog zbBase(1), zbJ1(2), zbJ2(3), zbGrip(4), zbAuto(5), zbWlan(6);
ZigbeeAnalog zbBaseIst(11), zbJ1Ist(12), zbJ2Ist(13), zbGripIst(14);

uint32_t g_zbCmdAt = 0;         // letzter Befehl (Watchdog)
uint32_t g_zbDeadline = 0;      // Fallback nach dieser Zeit
bool     g_zbBeginTried = false;
bool     g_zbEverJoined = false; // schon einmal erfolgreich gejoint?
bool     g_zbJoinedBefore = false; // hat in einem frueheren Boot schon gejoint?
uint8_t  g_zbRetry = 0;            // wie oft nach einem Fehlversuch neu gestartet
uint32_t g_zbLastReport = 0;
int      g_zbRep[4] = {9999, 9999, 9999, 9999};

const uint32_t ZB_CMD_TIMEOUT_MS = 8000;    // ohne neuen Befehl -> Motoren stop
const uint32_t ZB_FALLBACK_MS        = 180000;   // erster Pairing-Versuch: 3 min
const uint32_t ZB_FALLBACK_JOINED_MS = 600000;   // schon mal gejoint: 10 min warten

void switchToMode(uint8_t m) {
  prefs.putUChar("mode", m);
  delay(200);
  ESP.restart();
}

// AUTO owns all axes until an explicit auto=0. Ignore even zero/repeated
// manual writes; do not overwrite the persisted AUTO preference.
bool zbManual() {
  if (g_auto) return false;
  g_zbCmdAt = millis();
  g_lastMove = millis();
  g_servoOn = true;
  g_webHold = false;
  return true;
}

void onZbBase(float v) { if (!zbManual()) return; g_base = constrain((int)lroundf(v), -100, 100); applyAll(); }
void onZbJ1(float v)   { if (!zbManual()) return; g_j1   = constrain((int)lroundf(v), -100, 100); applyAll(); }
void onZbJ2(float v)   { if (!zbManual()) return; g_j2   = constrain((int)lroundf(v), -100, 100); applyAll(); }
void onZbGrip(float v) { if (!zbManual()) return; g_grip = constrain((int)lroundf(v), GRIP_MIN, 180); prefs.putInt("grip", g_grip); applyAll(); }

void onZbAuto(float v) {
  bool a = v >= 0.5f;
  if (a && !g_auto) { g_nextEpAt = 0; g_lastMs = millis(); }
  if (!a) stopMotors();
  g_auto = a;
  prefs.putBool("auto", a);
}

void onZbWlan(float v) {
  if (v >= 0.5f) {
    stopMotors();
    prefs.putUChar("mode", MODE_WIFI);
    delay(300);
    ESP.restart();
  }
}

void startZigbee() {
  Serial.println(F("=== MODUS: ZIGBEE ==="));

  zbBase.setManufacturerAndModel("erforscht", "LOneArm");
  zbBase.setVersion(40);
  zbBase.addAnalogOutput();
  zbBase.setAnalogOutputMinMax(-100, 100);
  zbBase.setAnalogOutputResolution(1);
  zbBase.onAnalogOutputChange(onZbBase);

  zbJ1.addAnalogOutput();
  zbJ1.setAnalogOutputMinMax(-100, 100);
  zbJ1.setAnalogOutputResolution(1);
  zbJ1.onAnalogOutputChange(onZbJ1);

  zbJ2.addAnalogOutput();
  zbJ2.setAnalogOutputMinMax(-100, 100);
  zbJ2.setAnalogOutputResolution(1);
  zbJ2.onAnalogOutputChange(onZbJ2);

  zbGrip.addAnalogOutput();
  zbGrip.setAnalogOutputMinMax(0, 180);
  zbGrip.setAnalogOutputResolution(1);
  zbGrip.onAnalogOutputChange(onZbGrip);

  zbAuto.addAnalogOutput();
  zbAuto.setAnalogOutputMinMax(0, 1);
  zbAuto.setAnalogOutputResolution(1);
  zbAuto.onAnalogOutputChange(onZbAuto);

  zbWlan.addAnalogOutput();
  zbWlan.setAnalogOutputMinMax(0, 1);
  zbWlan.setAnalogOutputResolution(1);
  zbWlan.onAnalogOutputChange(onZbWlan);

  zbBaseIst.addAnalogInput();
  zbBaseIst.setAnalogInputMinMax(-100, 100);
  zbBaseIst.setAnalogInputResolution(1);
  zbJ1Ist.addAnalogInput();
  zbJ1Ist.setAnalogInputMinMax(-100, 100);
  zbJ1Ist.setAnalogInputResolution(1);
  zbJ2Ist.addAnalogInput();
  zbJ2Ist.setAnalogInputMinMax(-100, 100);
  zbJ2Ist.setAnalogInputResolution(1);
  zbGripIst.addAnalogInput();
  zbGripIst.setAnalogInputMinMax(0, 180);
  zbGripIst.setAnalogInputResolution(1);

  Zigbee.addEndpoint(&zbBase);
  Zigbee.addEndpoint(&zbJ1);
  Zigbee.addEndpoint(&zbJ2);
  Zigbee.addEndpoint(&zbGrip);
  Zigbee.addEndpoint(&zbAuto);
  Zigbee.addEndpoint(&zbWlan);
  Zigbee.addEndpoint(&zbBaseIst);
  Zigbee.addEndpoint(&zbJ1Ist);
  Zigbee.addEndpoint(&zbJ2Ist);
  Zigbee.addEndpoint(&zbGripIst);

  Zigbee.setTimeout(30000);

  // Notfall/frisches Pairing: Netzwerkspeicher loeschen, damit ein neuer
  // Koordinator oder ein verlorenes Netz wieder greift.
  bool freshPair = prefs.getBool("zbreset", false);
  if (freshPair) {
    Serial.println(F("Zigbee: Netzwerkspeicher wird geloescht (frisches Pairing)"));
    prefs.putBool("zbreset", false);
    prefs.putBool("zbjoined", false);
    prefs.putUChar("zbretry", 0);
  }

  g_zbJoinedBefore = prefs.getBool("zbjoined", false);
  g_zbRetry = prefs.getUChar("zbretry", 0);
  g_zbDeadline = millis() + (g_zbJoinedBefore ? ZB_FALLBACK_JOINED_MS : ZB_FALLBACK_MS);
  g_zbCmdAt = millis();
  g_zbBeginTried = true;

  if (Zigbee.begin(ZIGBEE_END_DEVICE, freshPair)) {
    Serial.println(F("Zigbee gestartet"));
  } else {
    Serial.println(F("Zigbee: kein Join (Netz offen?) - Fallback laeuft"));
  }
}

void zigbeeTick() {
  uint32_t now = millis();

  if (Zigbee.connected() && !g_zbEverJoined) {
    g_zbEverJoined = true;
    prefs.putUChar("zbretry", 0);
    if (!g_zbJoinedBefore) {
      prefs.putBool("zbjoined", true);
      g_zbJoinedBefore = true;
    }
    // Ist-Zustand in die Ausgangs-Attribute spiegeln: sonst zeigt ioBroker
    // nach einem Reboot die alten Sollwerte, obwohl das Geraet anders steht.
    zbBase.setAnalogOutput(g_base);
    zbJ1.setAnalogOutput(g_j1);
    zbJ2.setAnalogOutput(g_j2);
    zbGrip.setAnalogOutput(g_grip);
    zbAuto.setAnalogOutput(g_auto ? 1 : 0);
    zbBase.reportAnalogOutput();
    zbJ1.reportAnalogOutput();
    zbJ2.reportAnalogOutput();
    zbGrip.reportAnalogOutput();
    zbAuto.reportAnalogOutput();
    Serial.println(F("Zigbee: verbunden"));
  }

  // Istwerte 1x pro Sekunde melden, wenn geaendert
  if (now - g_zbLastReport > 1000) {
    g_zbLastReport = now;
    int v[4] = {g_base, g_j1, g_j2, g_grip};
    if (v[0] != g_zbRep[0]) { g_zbRep[0] = v[0]; zbBaseIst.setAnalogInput(v[0]); zbBaseIst.reportAnalogInput(); }
    if (v[1] != g_zbRep[1]) { g_zbRep[1] = v[1]; zbJ1Ist.setAnalogInput(v[1]);   zbJ1Ist.reportAnalogInput(); }
    if (v[2] != g_zbRep[2]) { g_zbRep[2] = v[2]; zbJ2Ist.setAnalogInput(v[2]);   zbJ2Ist.reportAnalogInput(); }
    if (v[3] != g_zbRep[3]) { g_zbRep[3] = v[3]; zbGripIst.setAnalogInput(v[3]); zbGripIst.reportAnalogInput(); }
  }

  // Sicherheit: ohne neuen Befehl laufen die Motoren nicht endlos
  if (!g_auto && (g_base || g_j1 || g_j2) && (now - g_zbCmdAt > ZB_CMD_TIMEOUT_MS)) {
    g_base = g_j1 = g_j2 = 0;
    applyAll();
    Serial.println(F("Zigbee: Befehls-Timeout, Motoren stop"));
  }

  // Fallback nur, wenn seit dem Boot NIE ein Join zustande kam.
  // Ein spaeterer kurzer Mesh-Ausfall darf nicht in den WLAN-Modus zwingen.
  if (!g_zbEverJoined && !Zigbee.connected() && now > g_zbDeadline) {
    if (g_zbJoinedBefore && g_zbRetry < 1) {
      // Netz war schon mal da: erst neu starten und ein zweites Mal warten
      prefs.putUChar("zbretry", g_zbRetry + 1);
      Serial.println(F("Zigbee: kein Join, Neustart fuer neuen Versuch"));
      stopMotors();
      delay(200);
      ESP.restart();
    }
    Serial.println(F("Zigbee: keine Verbindung, Fallback WLAN"));
    stopMotors();
    switchToMode(MODE_WIFI);
  }
}
#endif  // ARM_HAS_ZIGBEE

// ---------------- Web-UI ----------------
const char PAGE[] PROGMEM = R"HTML(<!DOCTYPE html>
<html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Robot Arm</title>
<style>
*{box-sizing:border-box}
body{margin:0;background:#0a0e17;color:#c8e6ff;font-family:ui-monospace,Menlo,Consolas,monospace}
header{padding:16px 22px;border-bottom:1px solid #1b2b40;display:flex;justify-content:space-between;align-items:center}
h1{margin:0;font-size:17px;letter-spacing:3px;color:#4fd1ff;font-weight:600}
.dot{width:9px;height:9px;border-radius:50%;background:#2ecc71;box-shadow:0 0 10px #2ecc71}
.wrap{padding:18px;display:grid;gap:16px;max-width:1020px;margin:0 auto}
.rig{position:relative;display:grid;grid-template-columns:minmax(230px,1fr) minmax(320px,1.35fr);gap:22px;align-items:center}
.armwrap{display:flex;justify-content:center}
svg.arm{width:100%;max-width:340px;height:auto;display:block;transform:scaleX(-1)}
.links{position:absolute;inset:0;width:100%;height:100%;pointer-events:none;overflow:visible}
.sliders{display:grid;gap:13px}
.card{background:#101827;border:1px solid #1b2b40;border-left:3px solid var(--c);border-radius:10px;padding:11px 14px;position:relative}
.card::after{content:"";position:absolute;left:-7px;top:50%;width:7px;height:7px;border-radius:50%;background:var(--c);transform:translateY(-50%);box-shadow:0 0 8px var(--c)}
.row{display:flex;justify-content:space-between;align-items:center;margin-bottom:8px}
.name{font-size:12px;letter-spacing:1px;color:#7fa8c9}
.val{font-size:14px;color:var(--c);font-weight:700;min-width:52px;text-align:right}
input[type=range]{-webkit-appearance:none;width:100%;height:24px;background:transparent;cursor:pointer}
input[type=range]::-webkit-slider-runnable-track{height:5px;background:#1b2b40;border-radius:3px}
input[type=range]::-webkit-slider-thumb{-webkit-appearance:none;width:20px;height:20px;margin-top:-7.5px;border-radius:50%;background:var(--c);box-shadow:0 0 10px var(--c)}
input[type=range]::-moz-range-track{height:5px;background:#1b2b40;border-radius:3px}
input[type=range]::-moz-range-thumb{width:20px;height:20px;border:0;border-radius:50%;background:var(--c)}
.controls{display:grid;grid-template-columns:1fr 1fr;gap:10px}
button{width:100%;padding:13px;border-radius:10px;border:1px solid #ff4d6d55;background:#1a0f14;color:#ff4d6d;font-family:inherit;font-size:13px;letter-spacing:2px;cursor:pointer}
button:active{background:#2a1620}
button.on{border-color:#2ecc7155;background:#0f1a13;color:#2ecc71}
button.zb{grid-column:1/-1;border-color:#a78bfa55;background:#14101f;color:#a78bfa}
button.zb2{grid-column:1/-1;border-color:#ffb86b55;background:#1a130a;color:#ffb86b}
.hint{font-size:11px;color:#54718c;letter-spacing:.4px;line-height:1.5}
@media(max-width:720px){
  .rig{grid-template-columns:1fr;gap:10px}
  svg.arm{max-width:260px}
  .links{display:none}
}
</style></head><body>
<header><h1>ROBOT ARM</h1><div class="dot" id="d"></div></header>
<div class="wrap">
  <div class="rig" id="rig">
    <div class="armwrap">
      <svg class="arm" viewBox="0 0 300 430" xmlns="http://www.w3.org/2000/svg">
        <defs>
          <linearGradient id="g1" x1="0" y1="0" x2="0" y2="1">
            <stop offset="0" stop-color="#cfe6ff"/><stop offset="1" stop-color="#8fb4d4"/>
          </linearGradient>
        </defs>
        <!-- Sockel -->
        <rect x="70" y="352" width="160" height="46" rx="12" fill="#0c1420" stroke="#2b4460" stroke-width="2"/>
        <ellipse cx="150" cy="352" rx="72" ry="17" fill="#0c1420" stroke="#2b4460" stroke-width="2"/>
        <ellipse cx="150" cy="333" rx="62" ry="16" fill="#132033" stroke="#3a5a7a" stroke-width="2"/>
        <!-- Unterarm -->
        <line x1="150" y1="330" x2="141" y2="242" stroke="url(#g1)" stroke-width="34" stroke-linecap="round"/>
        <!-- Schulter -->
        <circle cx="141" cy="242" r="24" fill="#101827" stroke="#9fc6e8" stroke-width="3"/>
        <circle cx="141" cy="242" r="7" fill="#4fd1ff" opacity=".65"/>
        <!-- Oberarm -->
        <line x1="141" y1="239" x2="190" y2="168" stroke="url(#g1)" stroke-width="26" stroke-linecap="round"/>
        <!-- Ellbogen -->
        <circle cx="190" cy="168" r="18" fill="#101827" stroke="#9fc6e8" stroke-width="3"/>
        <circle cx="190" cy="168" r="5.5" fill="#4fd1ff" opacity=".65"/>
        <!-- Handgelenk -->
        <line x1="190" y1="165" x2="206" y2="112" stroke="url(#g1)" stroke-width="17" stroke-linecap="round"/>
        <!-- Greifer -->
        <rect x="195" y="100" width="24" height="18" rx="5" fill="#132033" stroke="#9fc6e8" stroke-width="2"/>
        <path d="M199 104 C191 90 183 82 176 72" stroke="#9fc6e8" stroke-width="9" fill="none" stroke-linecap="round"/>
        <path d="M215 104 C223 90 231 82 238 72" stroke="#9fc6e8" stroke-width="9" fill="none" stroke-linecap="round"/>
        <!-- Ankerpunkte fuer die Verbindungslinien -->
        <circle id="a-base" cx="150" cy="338" r="5" fill="#4fd1ff"/>
        <circle id="a-j1"   cx="141" cy="242" r="5" fill="#7ee787"/>
        <circle id="a-j2"   cx="190" cy="168" r="5" fill="#ffb86b"/>
        <circle id="a-grip" cx="207" cy="109" r="5" fill="#ff79c6"/>
      </svg>
    </div>
    <svg class="links" id="links"></svg>
    <div class="sliders">
      <div class="card" data-axis="grip" style="--c:#ff79c6">
        <div class="row"><span class="name">GREIFER</span><span class="val" id="v3">90</span></div>
        <input type="range" id="grip" min="80" max="180" value="90">
      </div>
      <div class="card" data-axis="j2" style="--c:#ffb86b">
        <div class="row"><span class="name">GELENK 2</span><span class="val" id="v2">0</span></div>
        <input type="range" id="j2" min="-100" max="100" value="0">
      </div>
      <div class="card" data-axis="j1" style="--c:#7ee787">
        <div class="row"><span class="name">GELENK 1</span><span class="val" id="v1">0</span></div>
        <input type="range" id="j1" min="-100" max="100" value="0">
      </div>
      <div class="card" data-axis="base" style="--c:#4fd1ff">
        <div class="row"><span class="name">BASE (Drehteller)</span><span class="val" id="v0">0</span></div>
        <input type="range" id="base" min="-100" max="100" value="0">
      </div>
    </div>
  </div>
  <div class="controls">
    <button id="auto">AUTO: AUS</button>
    <button id="stop">ALLES STOP</button>
    <button class="zb" id="zb">ZIGBEE-MODUS</button>
<button class="zb2" id="zb2">ZIGBEE NEU KOPPELN</button>
  </div>
  <div class="hint">Linie zeigt, welcher Regler welches Gelenk bewegt. 0 = Stop, negativ = links, positiv = rechts.<br>
  <b>Basis und Gelenke fahren nur, solange du den Regler haeltst</b> — loslassen stoppt sofort. Der Greifer bleibt stehen.<br>
  Wechsel ins Zigbee-Netz: WLAN-UI geht aus, zurueck ueber Datenpunkt <b>wlan</b> = 1.<br><b>ZIGBEE NEU KOPPELN</b> loescht den Netzwerkspeicher (neuer Koordinator / verlorenes Netz).</div>
</div>
<script>
const el=id=>document.getElementById(id);
const COLORS={base:'#4fd1ff',j1:'#7ee787',j2:'#ffb86b',grip:'#ff79c6'};
const ANCHOR={base:'a-base',j1:'a-j1',j2:'a-j2',grip:'a-grip'};
let auto=false,t=0;

const drawLinks=()=>{
  const rig=el('rig'), ov=el('links');
  const rr=rig.getBoundingClientRect();
  ov.setAttribute('viewBox','0 0 '+Math.round(rr.width)+' '+Math.round(rr.height));
  while(ov.firstChild) ov.removeChild(ov.firstChild);
  if(rr.width<720) return;
  for(const k in ANCHOR){
    const card=document.querySelector('[data-axis="'+k+'"]');
    const a=el(ANCHOR[k]);
    if(!card||!a) continue;
    const cr=card.getBoundingClientRect(), ar=a.getBoundingClientRect();
    const x1=cr.left-rr.left-8, y1=cr.top-rr.top+cr.height/2;
    const x2=ar.left-rr.left+ar.width/2, y2=ar.top-rr.top+ar.height/2;
    const ns='http://www.w3.org/2000/svg';
    const ln=document.createElementNS(ns,'polyline');
    ln.setAttribute('points', x1+','+y1+' '+(x1-10)+','+y1+' '+x2+','+(y2+0));
    ln.setAttribute('fill','none');
    ln.setAttribute('stroke',COLORS[k]);
    ln.setAttribute('stroke-width','1.4');
    ln.setAttribute('stroke-dasharray','5 4');
    ln.setAttribute('opacity','.85');
    ov.appendChild(ln);
    const dot=document.createElementNS(ns,'circle');
    dot.setAttribute('cx',x2); dot.setAttribute('cy',y2); dot.setAttribute('r','7');
    dot.setAttribute('fill',COLORS[k]); dot.setAttribute('opacity','.18');
    ov.appendChild(dot);
  }
};
window.addEventListener('resize',()=>setTimeout(drawLinks,60));
window.addEventListener('orientationchange',()=>setTimeout(drawLinks,120));

const send=()=>{
  const q=`base=${el('base').value}&j1=${el('j1').value}&j2=${el('j2').value}&grip=${el('grip').value}&auto=${auto?1:0}&hold=1`;
  fetch('/api?'+q).then(()=>{el('d').style.background='#2ecc71';}).catch(()=>{el('d').style.background='#ff4d6d';});
};
const upd=()=>{
  el('v0').textContent=el('base').value; el('v1').textContent=el('j1').value;
  el('v2').textContent=el('j2').value; el('v3').textContent=el('grip').value;
};
['base','j1','j2','grip'].forEach(id=>{
  el(id).addEventListener('input',()=>{if(auto){toggleAuto(false);} upd();clearTimeout(t);t=setTimeout(send,60);});
});

// Basis und Gelenke fahren nur, solange der Regler gehalten wird.
// Beim Loslassen sofort auf 0 (der Greifer bleibt stehen).
let held=null,holdTimer=null;
// Solange der Regler gehalten wird, alle 200 ms nachsendern: die Firmware
// stoppt sonst nach 800 ms von selbst (Totmann).
const keepAlive=()=>{ if(holdTimer)return; holdTimer=setInterval(()=>{ if(held) send(); },200); };
['base','j1','j2'].forEach(id=>{
  el(id).addEventListener('pointerdown',()=>{held=el(id);keepAlive();});
  el(id).addEventListener('keydown',e=>{if(e.key==='ArrowLeft'||e.key==='ArrowRight'){held=el(id);keepAlive();}});
});
const releaseAxis=()=>{
  if(holdTimer){clearInterval(holdTimer);holdTimer=null;}
  if(!held)return;
  const e=held; held=null;
  if(+e.value!==0){e.value=0;}
  upd(); clearTimeout(t); send();
};
window.addEventListener('pointerup',releaseAxis);
window.addEventListener('pointercancel',releaseAxis);
window.addEventListener('touchend',releaseAxis);
window.addEventListener('keyup',releaseAxis);
window.addEventListener('blur',releaseAxis);
const toggleAuto=v=>{
  auto=v; el('auto').textContent='AUTO: '+(auto?'AN':'AUS');
  el('auto').className=auto?'on':''; send();
};
el('auto').onclick=()=>toggleAuto(!auto);
el('stop').onclick=()=>{if(auto)toggleAuto(false);['base','j1','j2'].forEach(id=>el(id).value=0);upd();send();};
el('zb2').onclick=()=>{
  if(confirm('Zigbee NEU koppeln?\nDer gespeicherte Netzwerkzustand wird geloescht.\nDanach im Koordinator Permit Join oeffnen und den Arm neu suchen.')){
    fetch('/mode?zb=1&fresh=1').then(()=>{document.body.innerHTML='<h1 style="padding:30px;color:#ffb86b">Frisches Zigbee-Pairing startet ...</h1>';}).catch(()=>{});
  }
};
el('zb').onclick=()=>{
  if(confirm('In den Zigbee-Modus wechseln?\nDas WLAN-Interface ist danach aus.\nZurueck ueber den Datenpunkt wlan = 1.')){
    fetch('/mode?zb=1').then(()=>{document.body.innerHTML='<h1 style="padding:30px;color:#a78bfa">Zigbee-Modus startet ...</h1>';}).catch(()=>{});
  }
};
setInterval(()=>{
  if(auto){
    fetch('/state').then(r=>r.json()).then(d=>{
      el('base').value=d.base; el('j1').value=d.j1; el('j2').value=d.j2; el('grip').value=d.grip; upd();
    }).catch(()=>{});
  }
},700);
fetch('/state').then(r=>r.json()).then(d=>{
  if(d.auto=="1"){auto=true;el('auto').textContent='AUTO: AN';el('auto').className='on';}
}).catch(()=>{});
upd();
setTimeout(drawLinks,150);
</script></body></html>)HTML";

void handleRoot() {
  server.sendHeader("Cache-Control", "no-store, no-cache, must-revalidate");
  server.send_P(200, "text/html", PAGE);
}

// ---------------- HTTP-Firmware-Upload ----------------
const char UPPAGE[] PROGMEM = R"HTML(<!DOCTYPE html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Update</title>
<style>body{margin:0;background:#0a0e17;color:#c8e6ff;font-family:ui-monospace,Menlo,Consolas,monospace;padding:24px}
h1{font-size:16px;letter-spacing:3px;color:#4fd1ff}
form{background:#101827;border:1px solid #1b2b40;border-radius:12px;padding:20px;max-width:520px}
input[type=file]{color:#7fa8c9;margin-bottom:16px;width:100%}
button{width:100%;padding:14px;border-radius:10px;border:1px solid #4fd1ff55;background:#0f1a22;color:#4fd1ff;font-family:inherit;letter-spacing:2px;cursor:pointer}
a{color:#54718c;font-size:12px;display:block;margin-top:14px}</style></head><body>
<h1>FIRMWARE UPDATE</h1><form method="POST" action="/update" enctype="multipart/form-data">
<input type="file" name="update" accept=".bin" required>
<button type="submit">FLASHEN</button></form>
<a href="/">&larr; zurueck zur Steuerung</a></body></html>)HTML";

void handleUploadDone() {
  bool ok = !Update.hasError();
  server.sendHeader("Connection", "close");
  server.send(200, "text/plain", ok ? "OK - Neustart laeuft" : "FEHLER beim Update");
  delay(600);
  if (ok) ESP.restart();
}

void handleUploadData() {
  HTTPUpload &up = server.upload();
  if (up.status == UPLOAD_FILE_START) {
    stopMotors();
    Serial.printf("Update start: %s\n", up.filename.c_str());
    if (!Update.begin(UPDATE_SIZE_UNKNOWN)) Update.printError(Serial);
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (Update.write(up.buf, up.currentSize) != up.currentSize) Update.printError(Serial);
  } else if (up.status == UPLOAD_FILE_END) {
    if (Update.end(true)) Serial.printf("Update fertig: %u Bytes\n", up.totalSize);
    else Update.printError(Serial);
  }
}

void handleApi() {
  g_lastMove = millis();
  g_servoOn = true;
  String q = "";
  for (int i = 0; i < server.args(); i++) {
    q += server.argName(i) + "=" + server.arg(i) + " ";
  }
  addLog("API " + q);
  if (server.hasArg("auto")) {
    bool a = server.arg("auto").toInt() != 0;
    if (a && !g_auto) { g_nextEpAt = 0; g_lastMs = millis(); }
    if (!a) { stopMotors(); }
    g_auto = a;
    prefs.putBool("auto", g_auto);
  }
  // Same AUTO ownership as Zigbee: only auto=0 unlocks manual axes.
  if (!g_auto) {
    if (server.hasArg("base")) g_base = server.arg("base").toInt();
    // hold=1 schickt nur die Web-Oberflaeche; dann gilt der Totmann.
    if (server.hasArg("hold") && server.arg("hold").toInt() == 1) {
      g_webHold  = true;
      g_webCmdAt = millis();
    }
    if (server.hasArg("j1"))   g_j1 = server.arg("j1").toInt();
    if (server.hasArg("j2"))   g_j2 = server.arg("j2").toInt();
    if (server.hasArg("grip")) g_grip = constrain(server.arg("grip").toInt(), GRIP_MIN, 180);
  }
  applyAll();
  server.send(200, "application/json", "{\"ok\":1}");
}

void handleState() {  int b = g_base, a = g_j1, c = g_j2, d = g_grip;
  String j = String("{\"base\":") + b + ",\"j1\":" + a + ",\"j2\":" + c + ",\"grip\":" + d +
             ",\"auto\":\"" + (g_auto ? 1 : 0) + "\",\"ver\":\"" + FW_VERSION +
             "\",\"mode\":\"wifi\",\"host\":\"" + g_host + "\",\"boots\":" + g_boots + ",\"rst\":\"" + g_rstReason + "\"}";
  server.send(200, "application/json", j);
}

bool g_netInit = false;
bool g_apOn = false;
uint32_t g_lastOk = 0;
uint32_t g_lastTry = 0;
uint32_t g_wifiLostAt = 0;

// Wenn die WLAN-Verbindung waehrend einer Fahrt abreisst, laufen die Motoren
// nicht endlos weiter: nach 30 s ohne Verbindung stoppen (nicht im AP-Modus,
// nicht im AUTO-Modus).
void wifiLinkWatchdog() {
  uint32_t now = millis();
  if (WiFi.status() == WL_CONNECTED || g_apOn || g_lastOk == 0) {
    g_wifiLostAt = 0;
    return;
  }
  if (g_wifiLostAt == 0) {
    g_wifiLostAt = now;
    return;
  }
  if (!g_auto && (g_base || g_j1 || g_j2) && (now - g_wifiLostAt > 30000)) {
    g_base = g_j1 = g_j2 = 0;
    applyAll();
    g_wifiLostAt = now;
    addLog("WLAN weg >30s: Motoren stop");
    Serial.println(F("WLAN weg >30s: Motoren stop"));
  }
}

void initNetServices() {
  if (g_netInit) return;
  g_netInit = true;
  if (MDNS.begin(g_host.c_str())) {
    MDNS.addService("http", "tcp", 8088);
    Serial.println(F("mDNS: http://robotarm.local:8088"));
  }
  if (strlen(OTA_PASS) == 0) {
    Serial.println(F("OTA: kein Passwort gesetzt (secrets.h) -> nur HTTP /update"));
  } else {
  ArduinoOTA.setHostname(g_host.c_str());
  ArduinoOTA.setPassword(OTA_PASS);
  ArduinoOTA.onStart([]() {
    stopMotors();
    Serial.println(F("OTA-Update startet - Motoren gestoppt"));
  });
  ArduinoOTA.onEnd([]() { Serial.println(F("OTA fertig")); });
  ArduinoOTA.onError([](ota_error_t e) {
    Serial.print(F("OTA Fehler: "));
    Serial.println((int)e);
  });
  ArduinoOTA.begin();
  Serial.println(F("OTA bereit"));
  }
}

// WLAN dauerhaft im Auge behalten: kein Umschalten in reinen AP-Modus
void ensureWifi() {
  uint32_t now = millis();

  if (WiFi.status() == WL_CONNECTED) {
    g_lastOk = now;
    initNetServices();
    if (g_apOn) {
      stopSetupPortal();
      Serial.println(F("Notfall-AP aus, STA verbunden"));
    }
    return;
  }

  // regelmaessig neu suchen (Scan + Connect), unbegrenzt
  if (now - g_lastTry > 15000) {
    g_lastTry = now;
    Serial.println(F("WLAN-Reconnect..."));
    WiFi.disconnect();
    WiFi.begin(g_ssid.c_str(), g_wpass.c_str());
  }

  // nach 90 s ohne Verbindung: AP zusaetzlich, STA laeuft weiter
  if (!g_apOn && (now - g_lastOk > 90000)) {
    startSetupPortal(true);
    g_apOn = true;
    Serial.print(F("Notfall-AP aktiv: "));
    Serial.println(WiFi.softAPIP());
  }
}

// ---------------- WLAN-Setup-Portal ----------------
const char SETUP_PAGE[] PROGMEM = R"HTML(<!DOCTYPE html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>Robot Arm Setup</title>
<style>
*{box-sizing:border-box}
body{margin:0;background:#0a0e17;color:#c8e6ff;font-family:ui-monospace,Menlo,Consolas,monospace;padding:24px}
h1{font-size:15px;letter-spacing:3px;color:#4fd1ff}
.card{background:#101827;border:1px solid #1b2b40;border-radius:12px;padding:20px;max-width:460px}
label{display:block;font-size:12px;color:#7fa8c9;margin:14px 0 6px;letter-spacing:1px}
input{width:100%;padding:12px;border-radius:8px;border:1px solid #1b2b40;background:#0c1420;color:#c8e6ff;font-family:inherit;font-size:14px}
button{width:100%;margin-top:18px;padding:14px;border-radius:10px;border:1px solid #4fd1ff55;background:#0f1a22;color:#4fd1ff;font-family:inherit;letter-spacing:2px;cursor:pointer}
p{font-size:11px;color:#54718c;line-height:1.6}
</style></head><body>
<h1>ROBOT ARM · WLAN</h1>
<div class="card">
<form method="POST" action="/save">
<label>WLAN-NAME (SSID)</label>
<input name="ssid" maxlength="32" required autocomplete="off">
<label>PASSWORT</label>
<input name="pass" type="password" maxlength="64">
<label>GERAETENAME (HOSTNAME)</label>
<input name="host" maxlength="31" value="<!--HOST-->" pattern="[a-zA-Z0-9-]+">
<p style="margin-top:6px">Name fuer <b>http://NAME.local</b>. Bei zwei Armen verschieden
waehlen, z. B. <b>robotarm</b> und <b>robotarm2</b>.</p>
<button>SPEICHERN &amp; NEUSTART</button>
</form>
<p>Danach ist der Arm im Heimnetz unter <b>http://robotarm.local:8088</b> erreichbar.
Zigbee ist optional: erst im Adapter „Permit Join" oeffnen, dann in der Web-UI
<b>ZIGBEE-MODUS</b> druecken.</p>
</div></body></html>)HTML";

void handleSetupPage() {
  String page = FPSTR(SETUP_PAGE);
  page.replace("<!--HOST-->", g_host);
  setupServer.send(200, "text/html", page);
}

void handleSetupSave() {
  String ssid = setupServer.arg("ssid");
  String pass = setupServer.arg("pass");
  if (ssid.length() == 0) {
    setupServer.send(400, "text/plain", "SSID fehlt");
    return;
  }
  String host = setupServer.arg("host");
  host.toLowerCase();
  String clean = "";
  for (size_t i = 0; i < host.length() && clean.length() < 31; i++) {
    char c = host[i];
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-') clean += c;
  }
  if (clean.length() == 0) clean = "robotarm";
  prefs.putString("host", clean);

  prefs.putString("ssid", ssid);
  prefs.putString("wpass", pass);
  setupServer.send(200, "text/html",
    "<meta charset=utf-8><body style='background:#0a0e17;color:#c8e6ff;font-family:monospace;padding:24px'>"
    "<h2>Gespeichert</h2><p>Neustart laeuft ...</p></body>");
  delay(900);
  ESP.restart();
}

void startSetupPortal(bool keepSta) {
  g_setupMode = !keepSta;
  WiFi.mode(keepSta ? WIFI_AP_STA : WIFI_AP);
  WiFi.softAP("RobotArm-Setup", "12345678");
  dns.start(53, "*", WiFi.softAPIP());
  setupServer.begin();
  Serial.print(F("Setup-AP: RobotArm-Setup / 12345678  ->  http://"));
  Serial.println(WiFi.softAPIP());
}

void stopSetupPortal() {
  dns.stop();
  setupServer.stop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  g_apOn = false;
  g_setupMode = false;
}

void setupWifi() {
  Serial.println(F("=== MODUS: WLAN ==="));
  setupServer.on("/", handleSetupPage);
  setupServer.on("/save", HTTP_POST, handleSetupSave);
  setupServer.onNotFound([]() {
    setupServer.sendHeader("Location", "http://192.168.4.1/", true);
    setupServer.send(302, "text/plain", "");
  });
  WiFi.setAutoReconnect(true);
  WiFi.persistent(true);

  g_lastOk = millis();
  g_lastTry = millis();

  WiFi.mode(WIFI_STA);
  WiFi.setHostname(g_host.c_str());
  WiFi.begin(g_ssid.c_str(), g_wpass.c_str());
  Serial.print(F("Verbinde mit WLAN"));
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) {
    delay(250);
    Serial.print('.');
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.print(F("IP: "));
    Serial.println(WiFi.localIP());
    initNetServices();
  } else {
    startSetupPortal(true);
    g_apOn = true;
    Serial.print(F("Kein WLAN -> Setup-AP: "));
    Serial.println(WiFi.softAPIP());
  }

  server.on("/", handleRoot);
  server.on("/api", handleApi);
  server.on("/state", handleState);
  server.on("/mode", []() {
    if (server.arg("zb").toInt() != 0) {
      stopMotors();
      if (server.arg("fresh").toInt() != 0) {
        prefs.putBool("zbreset", true);
        addLog("Zigbee: frisches Pairing angefordert");
      }
      prefs.putUChar("mode", MODE_ZIGBEE);
      server.send(200, "text/plain", "Wechsel in Zigbee-Modus, Neustart...");
      delay(400);
      ESP.restart();
    } else {
      server.send(400, "text/plain", "zb=1 fehlt");
    }
  });
  server.on("/forget", []() {
    if (server.arg("wifi").toInt() != 0) {
      prefs.remove("ssid");
      prefs.remove("wpass");
      server.send(200, "text/plain", "WLAN-Zugang geloescht, Neustart in den Setup-Modus");
      delay(500);
      ESP.restart();
    } else {
      server.send(400, "text/plain", "wifi=1 fehlt");
    }
  });
  server.on("/update", HTTP_GET, []() { server.send_P(200, "text/html", UPPAGE); });
  server.on("/update", HTTP_POST, handleUploadDone, handleUploadData);
  server.on("/log", []() {
    String out = "";
    for (int i = 0; i < LOGN; i++) {
      int idx = (g_logIdx + i) % LOGN;
      if (g_log[idx].length()) out += g_log[idx] + "\n";
    }
    server.send(200, "text/plain", out);
  });
  server.begin();
  Serial.println(F("Webserver Port 8088 laeuft"));
}

void setup() {
  Serial.begin(115200);
  delay(800);
  Serial.println();
  Serial.println(F("=== ROBOT ARM v4 (WLAN/Zigbee) ==="));

  pinMode(M_DIR, OUTPUT);
  ledcAttach(M_PWM, 25000, 10);
  ledcAttach(M_DIR, 25000, 10);
  ledcWrite(M_PWM, 0);
  ledcWrite(M_DIR, 0);

  int sp[3] = {S_J1, S_J2, S_GRIP};
  for (int i = 0; i < 3; i++) {
    gpio_reset_pin((gpio_num_t)sp[i]);
    gpio_set_direction((gpio_num_t)sp[i], GPIO_MODE_OUTPUT);
    gpio_set_level((gpio_num_t)sp[i], 0);
  }
  esp_timer_create_args_t sa = {};
  sa.callback = &servoPulse;
  sa.name = "servo3";
  esp_timer_create(&sa, &servo_timer);
  esp_timer_start_periodic(servo_timer, 20000);

  g_lastMs = millis();
  g_lastMove = millis();
  applyAll();

  // Gespeicherten Zustand laden
  prefs.begin("arm", false);
  g_auto = prefs.getBool("auto", false);
  g_grip = constrain((int)prefs.getInt("grip", 90), GRIP_MIN, 180);
  g_mode = prefs.getUChar("mode", MODE_WIFI);

  // WLAN-Zugang: NVS hat Vorrang, sonst einkompilierte secrets.h
  g_ssid = prefs.getString("ssid", "");
  g_wpass = prefs.getString("wpass", "");
  g_host = prefs.getString("host", "robotarm");
  if (g_host.length() == 0) g_host = "robotarm";

  if (g_ssid.length() == 0 && strlen(WIFI_SSID) > 0) {
    g_ssid = WIFI_SSID;
    g_wpass = WIFI_PASS;
    prefs.putString("ssid", g_ssid);
    prefs.putString("wpass", g_wpass);
  }

  g_boots = prefs.getUInt("boots", 0) + 1;
  prefs.putUInt("boots", g_boots);
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:  g_rstReason = "POWERON"; break;
    case ESP_RST_EXT:      g_rstReason = "EXT"; break;
    case ESP_RST_SW:       g_rstReason = "SW"; break;
    case ESP_RST_PANIC:    g_rstReason = "PANIC"; break;
    case ESP_RST_INT_WDT:  g_rstReason = "INT_WDT"; break;
    case ESP_RST_TASK_WDT: g_rstReason = "TASK_WDT"; break;
    case ESP_RST_WDT:      g_rstReason = "WDT"; break;
    case ESP_RST_BROWNOUT: g_rstReason = "BROWNOUT"; break;
    case ESP_RST_DEEPSLEEP:g_rstReason = "DEEPSLEEP"; break;
    default:               g_rstReason = "?"; break;
  }
  Serial.print(F("Boot #"));
  Serial.print(g_boots);
  Serial.print(F(" Grund: "));
  Serial.println(g_rstReason);

  applyAll();
  Serial.print(F("AUTO gespeichert: "));
  Serial.println(g_auto ? F("AN") : F("AUS"));

#if ARM_HAS_ZIGBEE
  if (g_mode == MODE_ZIGBEE) {
    startZigbee();
    return;
  }
#else
  if (g_mode == MODE_ZIGBEE) {
    Serial.println(F("Zigbee-Modus gespeichert, aber Firmware ohne Zigbee gebaut -> WLAN"));
    prefs.putUChar("mode", MODE_WIFI);
    g_mode = MODE_WIFI;
  }
#endif

  if (g_ssid.length() == 0) {
    setupServer.on("/", handleSetupPage);
    setupServer.on("/save", HTTP_POST, handleSetupSave);
    setupServer.onNotFound([]() {
      setupServer.sendHeader("Location", "http://192.168.4.1/", true);
      setupServer.send(302, "text/plain", "");
    });
    startSetupPortal(false);
    return;
  }

  setupWifi();
}

void loop() {
#if ARM_HAS_ZIGBEE
  if (g_mode == MODE_ZIGBEE) {
    zigbeeTick();
    if (g_auto) autoTick();
  if (g_servoOn && (millis() - g_lastMove > SERVO_HOLD_MS)) g_servoOn = false;
    delay(5);
    return;
  }
#endif

  // Totmann: Web-Regler nicht mehr gehalten -> Achsen stoppen
  if (g_webHold && (millis() - g_webCmdAt > 800)) {
    g_webHold = false;
    if (g_base != 0 || g_j1 != 0 || g_j2 != 0) {
      g_base = 0; g_j1 = 0; g_j2 = 0;
      applyAll();
    }
  }

  if (g_setupMode) {
    dns.processNextRequest();
    setupServer.handleClient();
    delay(2);
    return;
  }

  server.handleClient();
  if (g_apOn) { dns.processNextRequest(); setupServer.handleClient(); }
  ArduinoOTA.handle();
  ensureWifi();
  wifiLinkWatchdog();

  if (g_auto) autoTick();

  // Servo-Pulse abschalten, wenn laenger nichts bewegt wurde
  if (g_servoOn && (millis() - g_lastMove > SERVO_HOLD_MS)) {
    g_servoOn = false;
  }

  // Greifer-Winkel gelegentlich sichern (NVS schonen)
  static uint32_t lastSave = 0;
  static int lastGrip = -1;
  if (millis() - lastSave > 10000 && g_grip != lastGrip) {
    lastSave = millis();
    lastGrip = g_grip;
    prefs.putInt("grip", g_grip);
  }
}
