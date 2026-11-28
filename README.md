# L One Desktop Robotic Arm 2.0 — ESP32-C6 Controller

Firmware für einen kleinen Desktop-Roboterarm: drehende Basis über einen
TT-Getriebemotor (DRV8833), zwei 360°-Servos als Gelenke und ein 180°-Servo
als Greifer. Bedienung über eine Web-Oberfläche im WLAN, inklusive
AUTO-Modus, OTA-Update und Zustandsspeicher im NVS.

**Version:** v4.0 · **Zielboard:** ESP32-C6 (getestet mit CH340-Bridge)

Zwei Betriebsmodi, umschaltbar ohne Neuflashen:
**WLAN** (Web-UI + OTA) und **Zigbee** (Endgerät am ioBroker-Zigbee-Adapter).

```
Base      TT-Getriebemotor 3–6 V (1:48)  → DRV8833  → GPIO 4 / GPIO 5
Gelenk 1  9G Micro Servo 360°            → GPIO 6
Gelenk 2  9G Micro Servo 360°            → GPIO 10
Greifer   9G Micro Servo 180°            → GPIO 11
```

---

## 1. Stückliste

| Teil | Anzahl | Hinweis |
|---|---|---|
| ESP32-C6-Board | 1 | DevKit mit USB; CH340 oder nativer USB |
| DRV8833-Treiberboard | 1 | Aufdruck `DRV8833`, Pins IN1–IN4 / OUT1–OUT4 / VCC / ULT / EEP / J2 |
| TT-Getriebemotor 3–6 V, 1:48 | 1 | für die drehende Basis |
| 9G-Micro-Servo **360°** | 2 | Gelenk 1 + 2, endlos drehend |
| 9G-Micro-Servo **180°** | 1 | Greifer, mit Endanschlag |
| Netzteil 5–6 V, ≥ 2 A | 1 | **eigenes** Netzteil für Motoren + Servos |
| Elkos 470 µF + 100 nF | je 1 | direkt an die 5-V-Schiene, nahe den Servos |

> Servos **niemals** über den 5-V-Pin des ESP32 versorgen. Das killt bei
> Lastspitzen den Regler (auf einem Arduino-Nano-Klon bereits passiert).

---

## 2. Verkabelung

### 2.1 ESP32-C6 → Funktionen

| Funktion | ESP32-C6 GPIO | Gegenstelle |
|---|---|---|
| TT-Motor PWM (IN1) | **GPIO 4** | DRV8833 `IN1` |
| TT-Motor Richtung (IN2) | **GPIO 5** | DRV8833 `IN2` |
| Servo Gelenk 1 (360°) | **GPIO 6** | Servo 1 Signal (orange/gelb) |
| Servo Gelenk 2 (360°) | **GPIO 10** | Servo 2 Signal |
| Servo Greifer (180°) | **GPIO 11** | Greifer-Signal |
| GND | GND | gemeinsame Masse (siehe unten) |

### 2.2 DRV8833-Anschlüsse

| DRV8833 | Verbinden mit |
|---|---|
| `VCC` (Logik) | 3V3 **oder** 5V des ESP32 — nur Logikversorgung |
| `Motor Power` / `VM` | **+5…6 V externes Netzteil** |
| `GND` | gemeinsame Masse mit ESP32-GND und Netzteil-Minus |
| `IN1` | GPIO 4 |
| `IN2` | GPIO 5 |
| `OUT1` / `OUT2` | TT-Motor (Polung egal, nur Laufrichtung) |
| `ULT` (= nSLEEP) | **HIGH / 3V3** — sonst schläft der Treiber, Motoren tot |
| `EEP` | unbelegt |
| Jumper `J1` / `J2` | auf `en` (Enable) stecken, oder `ULT` fest auf 3V3 |

**Wichtig:** `IN2` muss im Betrieb **0** sein, wenn `IN1` PWM führt — nicht
HIGH. HIGH auf beiden Eingängen ist die Bremse; typisches Fehlerbild ist
„Motor läuft rückwärts mit voller Kraft an und wird dann langsamer“.

### 2.3 Servos

| Servo | Signal | V+ | GND |
|---|---|---|---|
| Gelenk 1 (360°) | GPIO 6 | +5 V Netzteil | gemeinsame Masse |
| Gelenk 2 (360°) | GPIO 10 | +5 V Netzteil | gemeinsame Masse |
| Greifer (180°) | GPIO 11 | +5 V Netzteil | gemeinsame Masse |

Alle Massen (ESP32-GND, DRV8833-GND, Netzteil-Minus, Servo-GND) **müssen
verbunden sein**. Sonst zappeln die Servos oder der PWM-Pegel wird
undefiniert.

### 2.4 Versorgung

```
Netzteil +5…6 V ──┬── DRV8833 VM
                  ├── Servo 1 V+
                  ├── Servo 2 V+
                  ├── Greifer V+
                  └── 470 µF + 100 nF gegen GND

Netzteil GND ─────┬── DRV8833 GND
                  ├── alle Servo-GND
                  └── ESP32 GND

ESP32 3V3 ──────── DRV8833 VCC (Logik) und ULT/nSLEEP
USB ────────────── ESP32 (nur zum Flashen / Serial-Log)
```

Gemeinsame Masse ist Pflicht, die 5-V-Schiene darf **nicht** vom USB-Port
kommen.

---

## 3. Bauen und Flashen

### 3.1 Voraussetzungen

- Arduino-IDE oder `arduino-cli` mit ESP32-Core ≥ 3.x
- Board: **ESP32C6 Dev Module**
- Partitionierung: **`PartitionScheme=min_spiffs`** (zwei App-Slots à 1,9 MB —
  Voraussetzung für OTA)
- Bibliotheken: keine externen, nur der ESP32-Core

### 3.2 Zugangsdaten

`secrets.h.example` kopieren und ausfüllen:

```c
#pragma once
#define WIFI_SSID "dein-wlan"
#define WIFI_PASS "dein-passwort"
#define OTA_PASS  "ota-passwort"
```

`secrets.h` ist per `.gitignore` ausgeschlossen und gehört **nicht** ins Repo.

> **Warum hier keine fertige `.bin` liegt:** WLAN- und OTA-Passwort werden
> beim Kompilieren fest in die Firmware geschrieben. Ein veröffentlichtes
> Binary würde diese Zugangsdaten im Klartext mitliefern. Deshalb: Quellcode
> veröffentlichen, Firmware selbst bauen.

### 3.3 Kommandozeile

```bash
# mit Zigbee (empfohlen, volle Firmware)
arduino-cli compile --fqbn esp32:esp32:esp32c6:ZigbeeMode=ed,PartitionScheme=custom .
arduino-cli upload  --fqbn esp32:esp32:esp32c6:ZigbeeMode=ed,PartitionScheme=custom -p /dev/ttyUSB0 .

# nur WLAN, ohne Zigbee-Stack (kleiner, passt in min_spiffs)
arduino-cli compile --fqbn esp32:esp32:esp32c6:PartitionScheme=min_spiffs .
```

Bei nativem USB (kein CH340) zusätzlich `CDCOnBoot=cdc` setzen, sonst bleibt
`Serial` stumm.

**Wichtig:** `PartitionScheme=custom` nutzt die beiliegende `partitions.csv`
(2 × 1856 KB App-Slots für OTA + `zb_storage`/`zb_fct` für Zigbee). Ein Wechsel
von `min_spiffs` auf diese Tabelle geht **nur per USB** — OTA schreibt nur die
App, nicht die Partitionstabelle. Danach sind OTA-Updates wieder normal möglich.

### 3.4 OTA

1. **HTTP-Upload (zuverlässig):** `http://robotarm.local:8088/update` im
   Browser öffnen und die `.bin` auswählen, oder
   ```bash
   curl -F "update=@robotarm.ino.bin" http://robotarm.local:8088/update
   ```
2. **ArduinoOTA:** Port 3232, Passwort aus `secrets.h`.

Erfolg **nur** über die Versionskonstante in `/state` prüfen — die
`arduino-cli upload`-Meldung über WLAN ist oft kosmetisch falsch.

---

## 4. Bedienung

| Endpunkt | Zweck |
|---|---|
| `/` | Web-UI mit Slidern (Base, Gelenk 1/2, Greifer, AUTO-Schalter) |
| `/api?base=..&j1=..&j2=..&grip=..` | direkte Ansteuerung |
| `/api?auto=1` / `auto=0` | AUTO-Modus ein/aus |
| `/state` | JSON: Positionen, `ver`, `boots`, `rst` (Reset-Grund) |
| `/log` | Ringpuffer der letzten 24 API-Aufrufe |
| `/update` | Firmware-Upload per Browser |

Werte: Base/Gelenk 1/2 **−100…100** (Prozent, Vorzeichen = Richtung),
Greifer **0…180** (Grad).

### 4.1 Zigbee-Modus

Im Zigbee-Modus läuft kein WLAN-Stack. Das Gerät meldet sich als Endgerät mit
Hersteller `erforscht` und Modell `LOneArm` an.

| EP | Typ | Datenpunkt | Bereich | Bedeutung |
|---|---|---|---|---|
| 1 | Analog Output | `base` | −100…100 | Fahrgeschwindigkeit Basis |
| 2 | Analog Output | `j1` | −100…100 | Gelenk 1 |
| 3 | Analog Output | `j2` | −100…100 | Gelenk 2 |
| 4 | Analog Output | `grip` | 0…180 | Greiferwinkel |
| 5 | Analog Output | `auto` | 0/1 | AUTO-Modus |
| 6 | Analog Output | `wlan` | 0/1 | **1 = zurück in den WLAN-Modus** |
| 11–14 | Analog Input | `base_ist`, `j1_ist`, `j2_ist`, `grip_ist` | | Istwerte |

**Sicherheit:** Ohne neuen Fahrbefehl stoppen Basis und Gelenke nach **8 s**
automatisch. Kommt innerhalb von **180 s** kein Netz zustande, bootet das Gerät
selbstständig in den WLAN-Modus zurück.

Umschalten:

- WLAN → Zigbee: Button **ZIGBEE-MODUS** in der Web-UI (vorher Permit-Join im
  ioBroker-Zigbee-Adapter öffnen).
- Zigbee → WLAN: Datenpunkt `wlan` auf `1` setzen (Gerät startet neu).

Nach dem ersten Pairing merkt sich das Gerät die Netzparameter: der Wechsel
zurück in den Zigbee-Modus braucht **keinen** erneuten Permit-Join, das Gerät
joint von selbst (verifiziert). Datenspunkte in ioBroker:
`zigbee.0.<ieee>.base`, `.j1`, `.j2`, `.grip`, `.auto`, `.wlan` sowie
`.base_ist`, `.j1_ist`, `.j2_ist`, `.grip_ist`.

**AUTO-Modus:** alle 3–10 Minuten eine Episode von 5–15 s, ein bis drei
Gelenke gleichzeitig plus Greifer. Die Basis pendelt um die Mitte
(max. ±120°) und fährt am Ende zurück.

**Energie:** Servo-Pulse werden nach 2,5 s ohne Bewegung abgeschaltet → kein
Brummen, kein Haltestrom. Der 180°-Greifer ist dann kraftlos (hier
selbsthemmend, unkritisch).

**Persistenz:** AUTO-Zustand und Greiferwinkel liegen im NVS und überleben
einen Stromausfall.

---

## 5. Bekannte Fallstricke

1. **LEDC kann nur 14 Bit.** `ledcAttach(pin, 50, 16)` schlägt auf
   ESP32/S3/C6 fehl → kein PWM, Servo bewegt sich nie. Immer 14 Bit.
2. **DRV8833: zweiter Eingang auf 0, nicht HIGH** (HIGH = Bremse).
3. **`boot:0x23 (DOWNLOAD)` nach echtem Reset** = GPIO0/BOOT-Taste gedrückt
   oder klemmt — kein Flash-Problem.
4. **Leere Serial-Ausgabe ≠ Sketch läuft nicht.** Erfolg über
   `esptool --before no-reset chip-id` oder die Web-UI belegen.
5. **Boardwechsel per MAC prüfen** (`esptool chip-id`), sonst flasht man das
   falsche Board.
6. **Gerät bewegt sich „von selbst“?** Zuerst prüfen, ob noch ein Browser-Tab
   mit der alten UI pollt. Das war hier die Ursache für einen Greifer, der
   immer auf 180° fuhr. Nach UI-Änderungen **Strg+F5**.
7. **360° vs. 180° Servo erkennen:** 360er drehen bei konstantem Puls
   durch (kein Anschlag), 180er fahren einen Bogen mit Endanschlag. Test:
   eine Richtung 20 s konstant halten.
8. **Zigbee braucht die passende Partitionstabelle** (`zb_storage`). Mit
   `min_spiffs` startet der Zigbee-Stack nicht; das Gerät fällt nach 180 s
   auf WLAN zurück. Einmal per USB mit `PartitionScheme=custom` flashen.
9. **`CONFIG_ZB_ENABLED` ist bei ESP32-C6 auch ohne Zigbee-Modus definiert.**
   Für Guards im Code `ZIGBEE_MODE_ED`/`ZIGBEE_MODE_ZCZR` prüfen, sonst
   entstehen Linker-Fehler auf die ZBOSS-Symbole.

---

## 6. Dateien

| Datei | Inhalt |
|---|---|
| `robotarm.ino` | komplette Firmware (Web-UI, API, AUTO, OTA, Zigbee) |
| `partitions.csv` | 4-MB-Tabelle: 2 App-Slots (OTA) + `zb_storage` für Zigbee |
| `secrets.h.example` | Vorlage für WLAN-/OTA-Zugang |
| `.gitignore` | schließt `secrets.h` und Build-Artefakte aus |

Lizenz: privat / noch festzulegen.
