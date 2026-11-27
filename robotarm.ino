// ============================================================
// L One Robotic Arm 2.0 - ESP32-C6 Controller  (v3)
//
//   Base      = TT-Getriebemotor  -> DRV8833 (GPIO 4 PWM / GPIO 5 PWM)
//   Gelenk 1  = 9G Servo 360°     -> GPIO 6
//   Gelenk 2  = 9G Servo 360°     -> GPIO 10
//   Greifer   = 9G Servo 180°     -> GPIO 11
//
// Web-UI auf Port 8088 (AP "RobotArm" / 12345678)
// Inkl. AUTO-Modus: zufaellige, fliessende Bewegungen
// ============================================================

#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <ArduinoOTA.h>
#include <Preferences.h>
#include <Update.h>
#include "esp_timer.h"
#include "driver/gpio.h"
#include "secrets.h"

// ---------------- Pins ----------------
const char *FW_VERSION = "v3.8";
const int M_PWM = 4, M_DIR = 5;
const int S_J1  = 6;
const int S_J2  = 10;
const int S_GRIP = 11;

// ---------------- Feste Geschwindigkeiten ----------------
const int SPEED_BASE = 70;   // %
const int SPEED_J1   = 80;   // %
const int SPEED_J2   = 70;   // %

// Base: 8 s = 360° bei 100%  ->  45°/s ; bei 70% = 31.5°/s
const float BASE_DEG_PER_SEC = 45.0f * 0.70f;
const float BASE_LIMIT_DEG   = 120.0f;

// ---------------- Zustand ----------------
volatile int g_base = 0, g_j1 = 0, g_j2 = 0, g_grip = 90;
volatile uint32_t g_us1 = 1500, g_us2 = 1500, g_us3 = 1500;
volatile bool g_servoOn = true;
uint32_t g_lastMove = 0;
const uint32_t SERVO_HOLD_MS = 2500;   // Nachlauf, danach Pulse aus

WebServer server(8088);
esp_timer_handle_t servo_timer = nullptr;
Preferences prefs;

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
  g_us2 = 1500 + (constrain(g_j2, -100, 100) * 500) / 100;
  g_us3 = 500 + (uint32_t)((constrain(g_grip, 0, 180) / 180.0f) * 2000.0f);
}

// ---------------- AUTO-Logik ----------------
void startEpisode(uint32_t now) {
  g_inEp = true;
  returning = false;
  g_epEndAt = now + random(5000, 15000);

  // zufaellig 1..3 Armgelenke gleichzeitig
  int r = random(1, 4);
  epBase = (r == 1) || (r == 3);
  epJ1 = (r == 2) || (r == 3);
  epJ2 = (r >= 2) && (random(0, 2) == 0);

  if (!epBase && !epJ1 && !epJ2) epJ1 = true;

  tBase = now; tJ1 = now; tJ2 = now; tGrip = now;
  dirBase = random(0, 2) ? 1 : -1;
  dirJ1 = random(0, 2) ? 1 : -1;
  dirJ2 = random(0, 2) ? 1 : -1;
  gripTarget = random(75, 181);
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
  gripTarget = random(75, 181);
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
    if (now >= g_nextEpAt) startEpisode(now);
    return;
  }
  // --- Base: pendelt um die Mitte ---
  if (epBase) {
    if (now >= tBase) {
      if (basePos > BASE_LIMIT_DEG) dirBase = -1;
      else if (basePos < -BASE_LIMIT_DEG) dirBase = 1;
      else dirBase = (random(0, 2) ? 1 : -1);
      tBase = now + random(500, 4000);
    }
    basePos += dirBase * BASE_DEG_PER_SEC * (dt / 1000.0f);
    g_base = SPEED_BASE * dirBase;
  } else {
    g_base = 0;
  }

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
    gripTarget = random(75, 181);
    tGrip = now + random(300, 1500);
  }
  g_grip = gripTarget;

  if (now >= g_epEndAt) endEpisode(now);

  g_lastMove = now;
  g_servoOn = true;
  applyAll();
}

// ---------------- Web-UI ----------------
const char PAGE[] PROGMEM = R"HTML(<!DOCTYPE html>
<html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Robot Arm</title>
<style>
*{box-sizing:border-box}
body{margin:0;background:#0a0e17;color:#c8e6ff;font-family:ui-monospace,Menlo,Consolas,monospace}
header{padding:18px 22px;border-bottom:1px solid #1b2b40;display:flex;justify-content:space-between;align-items:center}
h1{margin:0;font-size:17px;letter-spacing:3px;color:#4fd1ff;font-weight:600}
.dot{width:9px;height:9px;border-radius:50%;background:#2ecc71;box-shadow:0 0 10px #2ecc71}
.wrap{padding:18px;display:grid;gap:14px;max-width:760px;margin:0 auto}
.card{background:#101827;border:1px solid #1b2b40;border-radius:12px;padding:14px 16px}
.row{display:flex;justify-content:space-between;align-items:center;margin-bottom:10px}
.name{font-size:13px;letter-spacing:1px;color:#7fa8c9}
.val{font-size:15px;color:#4fd1ff;font-weight:700;min-width:64px;text-align:right}
input[type=range]{-webkit-appearance:none;width:100%;height:26px;background:transparent;cursor:pointer}
input[type=range]::-webkit-slider-runnable-track{height:6px;background:#1b2b40;border-radius:3px}
input[type=range]::-webkit-slider-thumb{-webkit-appearance:none;width:22px;height:22px;margin-top:-8px;border-radius:50%;background:#4fd1ff;box-shadow:0 0 12px #4fd1ff88}
input[type=range]::-moz-range-track{height:6px;background:#1b2b40;border-radius:3px}
input[type=range]::-moz-range-thumb{width:22px;height:22px;border:0;border-radius:50%;background:#4fd1ff}
button{width:100%;padding:14px;border-radius:10px;border:1px solid #ff4d6d55;background:#1a0f14;color:#ff4d6d;font-family:inherit;font-size:14px;letter-spacing:2px;cursor:pointer;margin-bottom:10px}
button:active{background:#2a1620}
button.on{border-color:#2ecc7155;background:#0f1a13;color:#2ecc71}
.hint{font-size:11px;color:#54718c;margin-top:6px;letter-spacing:.5px}
</style></head><body>
<header><h1>ROBOT ARM</h1><div class="dot" id="d"></div></header>
<div class="wrap">
<button id="auto">AUTO: AUS</button>
<div class="card"><div class="row"><span class="name">BASE (TT-Motor)</span><span class="val" id="v0">0</span></div>
<input type="range" id="base" min="-100" max="100" value="0"></div>
<div class="card"><div class="row"><span class="name">GELENK 1 (360°)</span><span class="val" id="v1">0</span></div>
<input type="range" id="j1" min="-100" max="100" value="0">
<div class="hint">0 = Stop · negativ = links · positiv = rechts</div></div>
<div class="card"><div class="row"><span class="name">GELENK 2 (360°)</span><span class="val" id="v2">0</span></div>
<input type="range" id="j2" min="-100" max="100" value="0">
<div class="hint">0 = Stop · negativ = links · positiv = rechts</div></div>
<div class="card"><div class="row"><span class="name">GREIFER (180°)</span><span class="val" id="v3">90</span></div>
<input type="range" id="grip" min="0" max="180" value="90">
<div class="hint">0 = zu · 180 = offen</div></div>
<button id="stop">ALLES STOP</button>
</div>
<script>
const el=id=>document.getElementById(id);
let auto=false,t=0;
function send(){
  const q=`base=${el('base').value}&j1=${el('j1').value}&j2=${el('j2').value}&grip=${el('grip').value}&auto=${auto?1:0}`;
  fetch('/api?'+q).then(()=>{el('d').style.background='#2ecc71';}).catch(()=>{el('d').style.background='#ff4d6d';});
}
function upd(){
  el('v0').textContent=el('base').value; el('v1').textContent=el('j1').value;
  el('v2').textContent=el('j2').value; el('v3').textContent=el('grip').value;
}
['base','j1','j2','grip'].forEach(id=>{
  el(id).addEventListener('input',()=>{if(auto){toggleAuto(false);} upd();clearTimeout(t);t=setTimeout(send,60);});
});
function toggleAuto(v){
  auto=v; el('auto').textContent='AUTO: '+(auto?'AN':'AUS');
  el('auto').className=auto?'on':''; send();
}
el('auto').onclick=()=>toggleAuto(!auto);
el('stop').onclick=()=>{if(auto)toggleAuto(false);['base','j1','j2'].forEach(id=>el(id).value=0);upd();send();};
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
    g_auto = false; returning = false; g_inEp = false;
    g_base = 0; g_j1 = 0; g_j2 = 0;
    applyAll();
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
    if (!a) { g_auto = false; returning = false; g_inEp = false; epBase = epJ1 = epJ2 = false; g_base = 0; g_j1 = 0; g_j2 = 0; }
    g_auto = a;
    prefs.putBool("auto", g_auto);
  }
  if (!g_auto) {
    if (server.hasArg("base")) g_base = server.arg("base").toInt();
    if (server.hasArg("j1"))   g_j1 = server.arg("j1").toInt();
    if (server.hasArg("j2"))   g_j2 = server.arg("j2").toInt();
    if (server.hasArg("grip")) g_grip = server.arg("grip").toInt();
  }
  applyAll();
  server.send(200, "application/json", "{\"ok\":1}");
}

void handleState() {  int b = g_base, a = g_j1, c = g_j2, d = g_grip;
  String j = String("{\"base\":") + b + ",\"j1\":" + a + ",\"j2\":" + c + ",\"grip\":" + d +
             ",\"auto\":\"" + (g_auto ? 1 : 0) + "\",\"ver\":\"" + FW_VERSION +
             "\",\"boots\":" + g_boots + ",\"rst\":\"" + g_rstReason + "\"}";
  server.send(200, "application/json", j);
}

bool g_netInit = false;
bool g_apOn = false;
uint32_t g_lastOk = 0;
uint32_t g_lastTry = 0;

void initNetServices() {
  if (g_netInit) return;
  g_netInit = true;
  if (MDNS.begin("robotarm")) {
    MDNS.addService("http", "tcp", 8088);
    Serial.println(F("mDNS: http://robotarm.local:8088"));
  }
  ArduinoOTA.setHostname("robotarm");
  ArduinoOTA.setPassword(OTA_PASS);
  ArduinoOTA.onStart([]() {
    g_auto = false; returning = false; g_inEp = false;
    g_base = 0; g_j1 = 0; g_j2 = 0;
    applyAll();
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

// WLAN dauerhaft im Auge behalten: kein Umschalten in reinen AP-Modus
void ensureWifi() {
  uint32_t now = millis();

  if (WiFi.status() == WL_CONNECTED) {
    g_lastOk = now;
    initNetServices();
    if (g_apOn) {
      WiFi.softAPdisconnect(true);
      WiFi.mode(WIFI_STA);
      g_apOn = false;
      Serial.println(F("Notfall-AP aus, STA verbunden"));
    }
    return;
  }

  // regelmaessig neu suchen (Scan + Connect), unbegrenzt
  if (now - g_lastTry > 15000) {
    g_lastTry = now;
    Serial.println(F("WLAN-Reconnect..."));
    WiFi.disconnect();
    WiFi.begin(WIFI_SSID, WIFI_PASS);
  }

  // nach 90 s ohne Verbindung: AP zusaetzlich, STA laeuft weiter
  if (!g_apOn && (now - g_lastOk > 90000)) {
    WiFi.mode(WIFI_AP_STA);
    WiFi.softAP("RobotArm", "12345678");
    g_apOn = true;
    Serial.print(F("Notfall-AP aktiv: "));
    Serial.println(WiFi.softAPIP());
  }
}

void setup() {
  Serial.begin(115200);
  delay(800);
  Serial.println();
  Serial.println(F("=== ROBOT ARM v3 (AUTO) ==="));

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

  // Gespeicherten AUTO-Zustand laden
  prefs.begin("arm", false);
  g_auto = prefs.getBool("auto", false);
  g_grip = prefs.getInt("grip", 90);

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

  WiFi.setAutoReconnect(true);
  WiFi.persistent(true);

  g_lastOk = millis();
  g_lastTry = millis();

  WiFi.mode(WIFI_STA);
  WiFi.setHostname("robotarm");
  WiFi.begin(WIFI_SSID, WIFI_PASS);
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
    WiFi.mode(WIFI_AP_STA);
    WiFi.softAP("RobotArm", "12345678");
    g_apOn = true;
    Serial.print(F("Kein WLAN -> Notfall-AP: "));
    Serial.println(WiFi.softAPIP());
  }

  server.on("/", handleRoot);
  server.on("/api", handleApi);
  server.on("/state", handleState);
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

void loop() {
  server.handleClient();
  ArduinoOTA.handle();
  ensureWifi();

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
