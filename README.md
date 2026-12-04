# L One Desktop Robotic Arm 2.0 — ESP32-C6 Controller

Firmware für einen kleinen Desktop-Roboterarm: drehende Basis über einen
TT-Getriebemotor (DRV8833), zwei 360°-Servos als Gelenke und ein 180°-Servo
als Greifer. Bedienung über eine Web-Oberfläche im WLAN, inklusive
AUTO-Modus, OTA-Update und Zustandsspeicher im NVS.

**Version:** v5.4.4 · **Zielboard:** ESP32-C6 (getestet mit CH340-Bridge)

> **Schneller machen lassen — auch kostenlos:** Die Anleitung ist so
> geschrieben, dass eine KI sie abarbeiten kann. ChatGPT-Desktop-App
> ([Download](https://chatgpt.com/download), der Free-Tarif reicht) →
> *Einstellungen → Verbindungen → „Diesen Mac/PC steuern"* → Codex-Chat →
> Link auf dieses Repo plus Auftrag „installiere das in meinem
> ioBroker/Home Assistant". Die KI fragt nur nach Koordinator,
> IEEE-Adresse und `/config`-Pfad; alles andere steht hier ausgeschrieben.
> Läuft ioBroker auf einer Linux-Box, ist der Weg über das Plugin
> **Remote Desktop Commander** (Desktop Commander, Free-Plan: 10.000
> Tool-Calls/Monat) direkter — der Agent wird dort per Skript installiert.

> **Forum-Anleitung (ioBroker):** [L One Roboterarm 2.0 – Einbindung in ioBroker (Zigbee, Web-Adapter, Home Assistant)](https://www.erforscht.com/forum/index.php?thread/503-l-one-roboterarm-2-0-einbindung-in-iobroker-zigbee-web-adapter-home-assistant/)

Zwei Betriebsmodi, umschaltbar ohne Neuflashen:
**WLAN** (Web-UI + OTA) und **Zigbee** (Endgerät am ioBroker-Zigbee-Adapter).

```
Base      TT-Getriebemotor 3–6 V (1:48)  → DRV8833  → GPIO 4 / GPIO 5
Gelenk 1  9G Micro Servo 360°            → GPIO 6
Gelenk 2  9G Micro Servo 360°            → GPIO 10
Greifer   9G Micro Servo 180°            → GPIO 11
```

**Schnellstart:** verkabeln (Abschnitt 2) → fertige
`firmware/robotarm-v5.4.4-merged.bin` flashen (3.1) → WLAN über den Setup-AP
`RobotArm-Setup` einrichten (3.2) → Web-UI auf `http://robotarm.local:8088`.
Für Zigbee: Converter einbinden, Permit Join öffnen, Button **ZIGBEE-MODUS**
(Abschnitt 5). Selbst bauen: 3.4.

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
>
> Das Board selbst darf an derselben 5–6-V-Schiene hängen (5V-Pin) — dann
> **USB nur zum Flashen** anstecken und danach abziehen. Nie USB und Netzteil
> gleichzeitig, sonst speist du in den USB-Port zurück.

---

## 2. Verkabelung

> **Schritt-für-Schritt-Lötanleitung** (Kabel, Reihenfolge, Prüfungen vor dem
> Einschalten): [Beitrag im Forum-Thread](https://www.erforscht.com/forum/index.php?thread/503-l-one-roboterarm-2-0-einbindung-in-iobroker-zigbee-web-adapter-home-assistant/&postID=2220#post2220)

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
| `VCC` (Logik) | **+5–6 V der Netzteil-Schiene** (oder 3V3 des ESP32) — nur Logikversorgung |
| `Motor Power` / `VM` | **+5…6 V externes Netzteil** |
| `GND` | gemeinsame Masse mit ESP32-GND und Netzteil-Minus |
| `IN1` | GPIO 4 |
| `IN2` | GPIO 5 |
| `OUT1` / `OUT2` | TT-Motor (Polung egal, nur Laufrichtung) |
| `ULT` (= nSLEEP) | **HIGH** — sonst schläft der Treiber. Bei den meisten Platinen gibt es dafür keinen eigenen Pin: die beiden Kontakte von **J2** mit einem Lötpunkt brücken. Wird nichts an J2 angeschlossen, muss ULT mit einer Ader auf VCC/3V3 |
| `EEP` | unbelegt |
| Jumper `J1` / `J2` | **J2 verlöten** (Lötbrücke) = ULT auf VCC; alternativ ULT mit einer Ader auf 3V3 |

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

## 3. Flashen und erste Inbetriebnahme

### 3.1 Fertige Firmware flashen (ohne Werkzeuge)

Im Repo liegt eine fertige **`firmware/robotarm-v5.4.4-merged.bin`** (4 MB:
Bootloader, Partitionstabelle, App). Sie enthält **keine** Zugangsdaten —
WLAN wird beim ersten Start eingerichtet.

```bash
esptool --chip esp32c6 --port /dev/ttyUSB0 write-flash 0x0 robotarm-v5.4.2-merged.bin
```

Unter Windows geht auch der *ESP32 Flash Download Tool* (Adresse `0x0`) oder
`esptool.py`. Nach dem Flash startet das Gerät im Setup-Modus.

### 3.2 Erste Inbetriebnahme (WLAN)

1. Der Arm meldet sich als WLAN **`RobotArm-Setup`**, Passwort **`12345678`**.
2. Mit Handy oder Rechner verbinden und **`http://192.168.4.1`** öffnen
   (Captive Portal öffnet sich meist von selbst).
3. WLAN-Name, Passwort und **Gerätename (Hostname)** eintragen, speichern —
   das Gerät rebootet ins Heimnetz.
4. Danach: **`http://robotarm.local:8088`** (oder die IP aus dem Router).

Der Gerätename bestimmt die mDNS-Adresse (`http://<name>.local:8088`) und den
OTA-Namen. Standard ist `robotarm`.

Zugangsdaten ändern oder Gerät umziehen: `http://<ip>:8088/forget?wifi=1`
löscht die gespeicherten Daten und startet wieder den Setup-AP.

### 3.2.1 Mehrere Arme

Jeder Arm hat seine **eigene IP** — der Port bleibt bei allen **8088**, es gibt
also keinen Konflikt. Nur der **Hostname** muss unterschiedlich sein, sonst
kollidiert mDNS:

| Gerät | Hostname | Adresse |
|---|---|---|
| Arm 1 | `robotarm` | `http://robotarm.local:8088` |
| Arm 2 | `robotarm2` | `http://robotarm2.local:8088` |

Der Name wird im Setup-AP gesetzt (Feld „Gerätename") und bleibt im NVS. Zum
Ändern `…/forget?wifi=1` aufrufen — der Setup-AP zeigt den bisherigen Namen
schon vorausgefüllt.

### 3.3 Zugangsdaten im Quelltext (optional)

Wer selbst baut, kann `secrets.h` (Vorlage: `secrets.h.example`) anlegen.
Beim ersten Start wandern die Werte ins NVS und gelten von da an. Ohne
`secrets.h` startet die Firmware im Setup-Modus, wie oben.

`OTA_PASS` ist ebenfalls optional: ohne Passwort wird ArduinoOTA gar nicht
erst gestartet, es bleibt der HTTP-Upload unter `/update`.

### 3.4 Selbst bauen

- Arduino-IDE oder `arduino-cli` mit ESP32-Core ≥ 3.x
- Board: **ESP32C6 Dev Module**
- Bibliotheken: keine externen, nur der ESP32-Core

```bash
# mit Zigbee (volle Firmware)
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

### 3.5 OTA

1. **HTTP-Upload (zuverlaessig):** `http://robotarm.local:8088/update` im
   Browser oeffnen und die `.bin` auswaehlen, oder
   ```bash
   curl -F "update=@robotarm.ino.bin" http://robotarm.local:8088/update
   ```
2. **ArduinoOTA:** Port 3232, nur wenn `OTA_PASS` gesetzt ist.

Erfolg **nur** ueber die Versionskonstante in `/state` pruefen — die
`arduino-cli upload`-Meldung ueber WLAN ist oft kosmetisch falsch.

---

## 4. Bedienung

| Endpunkt | Zweck |
|---|---|
| `/` | Web-UI mit Slidern (Base, Gelenk 1/2, Greifer, AUTO-Schalter) |
| `/api?base=..&j1=..&j2=..&grip=..` | direkte Ansteuerung (läuft, bis 0 gesendet wird) |
| `/api?…&hold=1` | wie oben, aber mit **Totmann**: ohne Nachschub innerhalb 0,8 s gehen Basis und Gelenke auf 0 — so arbeitet die Web-Oberfläche |
| `/api?auto=1` / `auto=0` | AUTO-Modus ein/aus |
| `/state` | JSON: Positionen, `ver`, `host`, `boots`, `rst` (Reset-Grund) |
| `/log` | Ringpuffer der letzten 24 API-Aufrufe |
| `/update` | Firmware-Upload per Browser |
| `/mode?zb=1` | wechselt in den Zigbee-Modus (Reboot) |
| `/mode?zb=1&fresh=1` | wie oben, löscht vorher den Zigbee-Netzwerkspeicher (frisches Pairing) |
| `/forget?wifi=1` | loescht WLAN-Zugang, Neustart in den Setup-AP |

Werte: Base/Gelenk 1/2 **−100…100** (Prozent, Vorzeichen = Richtung),
Greifer **80…180** Grad (80 = zu, darunter mechanischer Anschlag — die Firmware klemmt).

![Web-UI](docs/ui.png)

Die Regler stehen in der Reihenfolge des Arms — oben der Greifer, unten die
Basis. Eine gestrichelte Linie führt von jedem Regler zu seinem Gelenk, die
Farbe markiert den Punkt am Arm. So ist ohne Beschriftung klar, welcher
Regler welche Achse bewegt. Auf schmalen Displays entfallen die Linien, dann
bleiben Farbe und Reihenfolge als Zuordnung.

**Loslassen = Stop:** Basis, Gelenk 1 und Gelenk 2 fahren nur, solange der
Regler gehalten wird; beim Loslassen (Maus, Finger, Stift) geht der Wert
sofort auf 0 und der Antrieb stoppt. Der Greifer bleibt auf dem eingestellten
Winkel stehen.

Damit das auch bei wackligem WLAN gilt, schickt die Seite während des Haltens
alle 200 ms ein Update mit `hold=1`; bleibt es aus, stoppen Basis und Gelenke
nach **0,8 s** von selbst (Totmann, seit v5.4.2). Ein Befehl **ohne** `hold=1`
— etwa aus einem Skript — läuft weiter, bis explizit 0 gesendet wird.

**Gelenk 2 ist gegenläufig:** Positiver Wert dreht es in die andere Richtung
als Gelenk 1. Der Betrag bleibt gleich, also ist die Geschwindigkeit bei
gleichem Reglerwert identisch — nur das Vorzeichen der Drehrichtung ist
umgedreht (`1500 − Offset` statt `1500 + Offset`).

**AUTO-Modus:** alle 3–10 Minuten eine Episode von 5–15 s. Bewegt werden nur
Gelenk 1, Gelenk 2 und der Greifer. **Die Basis bleibt immer stehen** — der
Arm dreht sich im Automatikbetrieb nicht (seit v4.0.2).

**AUTO-Geschwindigkeit:** Gelenk 1 und Gelenk 2 laufen im Automatikbetrieb mit
maximal **±35 %** (seit v5.4.4, davor 80/70 %). Die Handsteuerung bleibt
unverändert bei ±100 %.

**AUTO gehört dem Gerät (seit v5.4.3):** Solange `auto=1` gilt, werden Befehle
auf `base`, `j1`, `j2` und `grip` **ignoriert** — auch `0` und auch ein
wiederholter Wert. Sie beenden AUTO nicht mehr und ändern die gespeicherte
Einstellung nicht. Erst `auto=0` gibt die Achsen wieder frei. Das gilt in
**beiden** Modi (WLAN und Zigbee). Hintergrund: vorher schaltete jeder
Achsbefehl den Automatikbetrieb still ab, während der Datenpunkt weiter „1"
zeigte — siehe `docs/auto-mode.md`.

**Energie:** Servo-Pulse werden nach 2,5 s ohne Bewegung abgeschaltet → kein
Brummen, kein Haltestrom. Der 180°-Greifer ist dann kraftlos (hier
selbsthemmend, unkritisch).

**Persistenz:** AUTO-Zustand und Greiferwinkel liegen im NVS und überleben
einen Stromausfall.

**Verbindungs-Watchdog:** Reißt die WLAN-Verbindung während einer Fahrt ab,
stoppen Basis und Gelenke nach **30 s** ohne Verbindung (nicht im Notfall-AP
und nicht im AUTO-Modus). AUTO läuft lokal weiter und braucht kein Netz.

---

## 5. Zigbee-Integration (ioBroker)

Im Zigbee-Modus läuft kein WLAN-Stack. Das Gerät meldet sich als Endgerät mit
Hersteller `erforscht` und Modell `LOneArm`. Der mitgelieferte Konverter
`iobroker/robotarm-converter.js` erzeugt daraus schreibbare Datenpunkte —
ohne ihn erscheint das Gerät als *unsupported*.

### 5.1 Voraussetzungen

- ioBroker mit `zigbee`-Adapter **≥ 3.5** (getestet mit 3.5.5) und laufendem
  Koordinator (EZSP, ConBee, zStack — jeder Standard-Koordinator geht)
- Firmware mit `ZigbeeMode=ed` gebaut (Abschnitt 3.4), Partitionstabelle
  `custom` mit `zb_storage` (per USB geflasht)
- Der Konverter muss geladen sein, **bevor** das Gerät joint

### 5.2 Converter einbinden

**Variante A — als einziger externer Konverter:**

1. `iobroker/robotarm-converter.js` nach
   `/opt/iobroker/iobroker-data/zigbee_0/` kopieren
2. Instanz-Einstellungen → *Externe Konverter* (`external`) auf
   `robotarm-converter.js` setzen
3. Zigbee-Adapter neu starten

**Variante B — in eine bestehende `including.js` (so läuft es hier):**

1. Inhalt der Datei ab `const ARM_OUT_EP` übernehmen und die Objektdefinition
   mit `module.exports.push({ ... });` anhängen, statt
   `module.exports = [{ ... }];`
2. Adapter neu starten

Im Log muss stehen:
`Model LOneArm_erforscht defined in external converter ...`

### 5.3 Pairing

1. Zigbee-Instanz → Tab **Geräte** → *Permit join* (Netz für 60 s offen)
2. Am Arm: Web-UI → Button **ZIGBEE-MODUS**, oder
   `curl "http://<ip>:8088/mode?zb=1"`
3. Im Log erscheint:
   `Starting interview of 'unknown (0x…)'` →
   `Successfully interviewed 'LOneArm_erforscht'`
4. Gerät bei Bedarf umbenennen und Raum zuweisen

Nur der **erste** Join braucht ein offenes Netz. Danach merkt sich das Gerät
die Netzparameter und joint nach jedem Reboot selbstständig (verifiziert).

**Notfall / frisches Pairing:** In der Web-UI gibt es zwei Knöpfe:

- **ZIGBEE-MODUS** — wechselt ins Zigbee-Netz und nutzt die gespeicherten
  Netzparameter (Rejoin, kein Permit Join nötig).
- **ZIGBEE NEU KOPPELN** — löscht vorher den Zigbee-Netzwerkspeicher. Nötig,
  wenn der Koordinator getauscht wurde, das Netz verloren ging oder das Gerät
  woanders hin soll. Danach Permit Join öffnen und neu suchen lassen.

Kommt in beiden Fällen kein Netz zustande, fällt das Gerät nach 180 s (erster
Versuch) bzw. 10 min (schon einmal gejoint) selbstständig ins WLAN zurück —
man kann sich also nicht aussperren.

### 5.3.1 Andere Koordinatoren

Der Arm ist ein normales Zigbee-3.0-Endgerät mit dem **Default-Link-Key**; er
kann nur beitreten, wenn das Netz offen ist. Der Weg dorthin unterscheidet
sich je Koordinator:

| System | Permit Join | Konverter nötig? |
|---|---|---|
| ioBroker (zigbee-Adapter) | Instanz → *Geräte* → **Permit join** | ja: `iobroker/robotarm-converter.js` (Abschnitt 5.2) |
| Zigbee2MQTT | oben **Permit join (All)** | ja: `z2m/robotarm.mjs` nach `external_converters/`, Eintrag in `configuration.yaml` — getestet mit 2.12.1 |
| Home Assistant ZHA | *Gerät hinzufügen* → **Permit join** | **ja, Quirk** — ohne eigenen Quirk erscheint das Gerät als unbekannt. Noch nicht enthalten. |
| deCONZ / Phoscon | *Gerät hinzufügen* → *Sensor suchen* | nur wenn eigene DDF vorhanden; sonst unbekannt |

Wichtig: Konverter/Quirk **vor** dem Join einspielen. Sonst wird das Gerät
zwar interviewt, bleibt aber „unsupported" und bekommt keine Datenpunkte.

Weitere Voraussetzungen:

- Der Koordinator muss den **Standard-Link-Key** verwenden (kein Install-Code-
  oder Custom-Key-Netz).
- Kanal ist egal — das Gerät scannt alle Kanäle; nach einem Kanalwechsel am
  Koordinator joint es beim nächsten Reboot neu.
- Im Zigbee-Modus ist WLAN aus. Zurück geht es über den Datenpunkt `wlan = 1`;
  ohne erreichbares Netz fällt das Gerät nach 180 s (erster Versuch) bzw.
  10 min (schon einmal gejoint) selbst zurück.

### 5.4 Datenpunkte

| EP | Typ | Datenpunkt | Bereich | Bedeutung |
|---|---|---|---|---|
| 1 | Analog Output | `base` | −100…100 | Fahrgeschwindigkeit Basis |
| 2 | Analog Output | `j1` | −100…100 | Gelenk 1 |
| 3 | Analog Output | `j2` | −100…100 | Gelenk 2 |
| 4 | Analog Output | `grip` | 80…180 | Greiferwinkel (80 = zu, mechanischer Anschlag) |
| 5 | Analog Output | `auto` | 0/1 | AUTO-Modus; `1` sperrt die Achsen, nur `0` gibt sie frei |
| 6 | Analog Output | `wlan` | 0/1 | **1 = zurück in den WLAN-Modus** |
| 11–14 | Analog Input | `base_ist`, `j1_ist`, `j2_ist`, `grip_ist` | | Istwerte |

Vollständige IDs: `zigbee.0.<ieee>.base` usw., z. B.
`zigbee.0.e8f60afffefd3000.grip`.

Im Zigbee-Adapter erscheint der Arm als `LOneArm_erforscht` mit den Ist-Werten:

![LOneArm im Zigbee-Adapter](docs/zigbee-geraete.png)

Die Datenpunkte im Objektbaum:

![Datenpunkte des Geräts](docs/zigbee-datenpunkte.png)

**Sicherheit:** Ohne neuen Fahrbefehl stoppen Basis und Gelenke nach **8 s**
automatisch. Kommt kein Netz zustande, wartet das Gerät **180 s** (erster
Pairing-Versuch) bzw. **10 Minuten** (es hat schon mal gejoint) und startet
dann einmal neu; erst danach bootet es in den WLAN-Modus zurück.

### 5.5 Beispiel: Bewegung per Radar auslösen

```js
// Radar Arbeitszimmer -> Arm dreht 3 s nach links, dann Stop
on({ id: 'zigbee.0.<RADAR_IEEE>.occupancy', val: true }, () => {
  setState('zigbee.0.<ARM_IEEE>.base', -40);
  setTimeout(() => setState('zigbee.0.<ARM_IEEE>.base', 0), 3000);
});
```

Der 8-s-Timeout im Gerät ist nur die zweite Sicherung — ein Skript sollte
immer selbst auf `0` zurückstellen. Für den Greifer reicht ein einzelner
`setState(...grip, 120)`; der Winkel bleibt stehen.

### 5.6 Zurück ins WLAN

`zigbee.0.<ieee>.wlan = 1` → das Gerät rebootet, die Web-UI ist wieder unter
`http://robotarm.local:8088` erreichbar. Von dort führt der Button
**ZIGBEE-MODUS** zurück (Rejoin ohne Permit Join).

### 5.7 Wenn nichts ankommt

- **Gerät erscheint nicht:** Permit Join wirklich offen? Firmware mit
  `ZigbeeMode=ed` gebaut? Serielles Log (`rst`, `boots`) prüfen.
- **Gerät ist „unsupported“:** Converter nicht geladen (Log) oder
  `zigbeeModel`/`fingerprint` passen nicht.
- **Befehle kommen verzögert:** mehrere Schreibvorgänge in kurzer Folge stauen
  sich; 1–2 s Abstand halten.
- **Gerät springt ins WLAN:** kein Join zustande gekommen — das ist der
  Notfallpfad, kein Defekt (180 s beim ersten Pairing, sonst 10 min + Neustart).

### 5.8 Wenn die Verbindung abreißt

**WLAN-Modus:**

- Reconnect alle 15 s, unbegrenzt. Nach 90 s ohne Verbindung kommt zusätzlich
  der Notfall-AP `RobotArm-Setup` (Passwort `12345678`) dazu, während die STA-
  Verbindung weiter sucht. Kommt das WLAN zurück, schaltet der AP ab.
- Läuft gerade eine Fahrt, stoppen Basis und Gelenke nach **30 s** ohne
  Verbindung (seit v4.0.1). Im Notfall-AP und im AUTO-Modus greift das nicht.
- AUTO läuft lokal weiter; ein Netzausfall ändert daran nichts.

**Zigbee-Modus:**

- Das Gerät kennt seine Netzparameter und joint nach einem Mesh-Ausfall
  selbstständig wieder. Solange es getrennt ist, bleiben `available` /
  `link_quality` stehen und Befehle kommen nicht an.
- Der **8-s-Befehls-Timeout** stoppt die Motoren nach dem letzten Befehl —
  ein Verbindungsabriss kann also kein Dauerfahren auslösen.
- Nur wenn **seit dem Boot nie** ein Join zustande kam, greift der Notfallpfad.
  Er hat zwei Stufen: **180 s** beim allerersten Pairing, **10 Minuten** wenn
  das Gerät schon einmal gejoint war — danach ein Neustart für einen zweiten
  Versuch, erst dann der Wechsel ins WLAN. So strandet der Arm nach einem
  Stromblinzeln nicht im WLAN, nur weil der Koordinator kurz weg war.
- Ein späterer, kurzer Ausfall führt **nicht** zum Moduswechsel (seit v4.0.1).

Der Arm verliert dabei nie seine Einstellungen: AUTO-Zustand, Greiferwinkel
und WLAN-Zugang stehen im NVS. Ein Neustart passiert nur im beschriebenen
Notfallpfad (Moduswechsel/Retry), nie im laufenden Betrieb.

---

## 6. Steuerung aus ioBroker / Home Assistant

Im WLAN-Modus ist alles über einfache HTTP-GET-Aufrufe erreichbar — kein
MQTT, kein Plugin nötig. Das ist der Weg für ioBroker, Home Assistant,
Node-RED oder ein Shell-Skript.

Basis-URL: `http://robotarm.local:8088` (oder die aktuelle IP; bei
DHCP-Wechseln hilft eine Reservierung im Router). Bei mehreren Armen den
jeweiligen Gerätenamen nehmen, z. B. `http://robotarm2.local:8088`.

### 6.1 Die drei Aufrufe, die man wirklich braucht

```bash
BASE=http://robotarm.local:8088

curl "$BASE/state"                        # Status lesen
curl "$BASE/api?auto=1"                   # AUTO-Modus an
curl "$BASE/api?auto=0&base=0&j1=0&j2=0"  # AUTO aus + alles stoppen
curl "$BASE/api?auto=0&grip=120"          # Greifer auf 120°
curl "$BASE/mode?zb=1"                    # in den Zigbee-Modus wechseln
```

Wichtig für Automatisierungen:

- **Es gibt im WLAN-Modus keinen Befehls-Timeout.** Anders als im
  Zigbee-Modus (8 s) fährt die Basis weiter, bis ein neuer Wert kommt. Ein
  Skript muss also selbst auf `0` zurückstellen.
- `base`, `j1`, `j2` sind **Geschwindigkeiten** (−100…100), keine Positionen.
  Für „3 Sekunden nach links" also zweimal senden:
  ```bash
  curl "$BASE/api?auto=0&base=-80"
  sleep 3
  curl "$BASE/api?auto=0&base=0"
  ```
- Solange AUTO läuft, werden `base`/`j1`/`j2`/`grip` ignoriert — in WLAN und
  Zigbee. Für manuelle Befehle `auto=0` mitsenden (macht die Web-UI genauso).
  Details und Grenzen: `docs/auto-mode.md`.
- `auto` und der Greiferwinkel liegen im NVS und überleben einen Neustart.

### 6.2 ioBroker (javascript-Adapter)

```js
const BASE = 'http://robotarm.local:8088';
const arm  = q => httpGet(BASE + '/api?' + q, err => err && log(err, 'warn'));

// Schalter in ioBroker -> AUTO
on({ id: '0_userdata.0.RobotArm.auto', ack: false }, obj => {
    arm(obj.state.val ? 'auto=1' : 'auto=0&base=0&j1=0&j2=0');
});

// Greifer-Sollwert
on({ id: '0_userdata.0.RobotArm.grip', ack: false }, obj => {
    arm('auto=0&grip=' + obj.state.val);
});

// Status alle 5 s zurueck in Datenpunkte
setInterval(() => httpGet(BASE + '/state', (err, res) => {
    if (err) return;
    const d = JSON.parse(res);
    setState('0_userdata.0.RobotArm.version', d.ver, true);
    setState('0_userdata.0.RobotArm.base',    d.base, true);
    setState('0_userdata.0.RobotArm.j1',      d.j1, true);
    setState('0_userdata.0.RobotArm.j2',      d.j2, true);
    setState('0_userdata.0.RobotArm.grip',    d.grip, true);
}, 5000));
```

Die Datenpunkte unter `0_userdata.0.RobotArm.*` vorher anlegen; `httpGet`
kommt vom javascript-Adapter und braucht kein zusätzliches Paket.

### 6.3 Home Assistant

```yaml
# configuration.yaml
rest_command:
  robotarm_auto:
    url: "http://robotarm.local:8088/api?auto=1"
  robotarm_stop:
    url: "http://robotarm.local:8088/api?auto=0&base=0&j1=0&j2=0"
  robotarm_grip:
    url: "http://robotarm.local:8088/api?auto=0&grip={{ winkel }}"
  robotarm_zigbee:
    url: "http://robotarm.local:8088/mode?zb=1"

rest:
  - resource: "http://robotarm.local:8088/state"
    scan_interval: 10
    sensor:
      - name: "Robot Arm"
        value_template: "{{ value_json.ver }}"
        json_attributes:
          - base
          - j1
          - j2
          - grip
          - auto
```

Aufruf aus einer Automation: `action: rest_command.robotarm_grip` mit
`data: { winkel: 120 }`.

Das gilt für den **WLAN-Modus** des Arms. Im Zigbee-Modus ist das Gerät nicht
per HTTP erreichbar — dafür gibt es den Weg über den ioBroker-Adapter in
Abschnitt 6.5.

### 6.4 Moduswechsel

- **WLAN → Zigbee:** `GET /mode?zb=1` (oder der Button in der UI). Das Gerät
  speichert den Modus und rebootet; danach ist HTTP weg und nur noch Zigbee
  erreichbar.
- **Zigbee → WLAN:** Datenpunkt `wlan = 1` (im ioBroker-Konverter), Gerät
  rebootet ins WLAN.
- **Kein Parallelbetrieb:** Es läuft immer nur ein Funk-Stack. Wer
  automatisieren will, sollte sich für einen Modus entscheiden — HTTP für
  ioBroker/HA, Zigbee für die direkte Einbindung ohne WLAN.
- Ein Wechsel zurück in den Zigbee-Modus braucht **keinen** neuen Permit-Join
  (Netzparameter sind gespeichert).

---

### 6.5 Home Assistant: direkt über Zigbee2MQTT

Für Haushalte **ohne ioBroker** ist Zigbee2MQTT der Weg. Der Arm wird direkt
an den eigenen Koordinator gekoppelt; MQTT Discovery erzeugt die Entitäten.

> **Warum nicht ZHA?** Der Arm nutzt die ZCL-Cluster *Analog Input/Output*
> (0x000C/0x000D). ZHA hat dafür keine generische Number-Plattform — ein
> Quirk würde das Gerät erkennen, aber keine Entitäten erzeugen. Mit Z2M
> funktioniert es über den externen Konverter.

**Konverter einspielen** (Datei: `z2m/robotarm.mjs`):

```bash
cp z2m/robotarm.mjs <z2m-data>/external_converters/
```

```yaml
# configuration.yaml von Zigbee2MQTT
external_converters:
  - robotarm.mjs
```

Bei `.js`-Dateien zusätzlich `advanced.enable_external_js: true`; `.mjs` läuft
direkt. Nach dem Neustart steht im Log:
`Loaded external converter 'robotarm.mjs'.`

**Koppeln:** In Z2M *Permit Join (All)* öffnen, am Arm **ZIGBEE-MODUS**
drücken (war er vorher in einem anderen Netz: **ZIGBEE NEU KOPPELN**).
Interview abwarten — das Gerät heißt `LOneArm_erforscht`.

**Entitäten in Home Assistant** (per MQTT Discovery, sobald der Arm gekoppelt ist):

| Entität | Bedeutung | Bereich |
|---|---|---|
| `number.…_base`, `…_j1`, `…_j2` | Geschwindigkeit der Achse | −100…100 (0 = Stop) |
| `number.…_grip` | Greiferwinkel | 80…180° (80 = zu) |
| `number.…_auto` | Automatik ein/aus | 0 / 1 |
| `number.…_wlan` | 1 = zurück ins WLAN | 0 / 1 |
| `sensor.…_base_ist`, `…_j1_ist`, `…_j2_ist`, `…_grip_ist` | Istwerte | wie oben |

> **Eigene IEEE-Adresse einsetzen!** Alle Beispiele hier nutzen die IEEE des
> Testgeräts `0xe8f60afffefd3000`. Dein Arm hat eine andere — sie steht in
> Zigbee2MQTT unter *Geräte → LOneArm_erforscht → IEEE-Adresse*. Vor dem
> Kopieren in den Dateien ersetzen:
>
> ```bash
> sed -i 's/0xe8f60afffefd3000/<deine-ieee>/g' \
>     homeassistant/z2m-dashboard.yaml homeassistant/z2m-scripts.yaml
> ```
>
> Wie die Entitäts-ID genau lautet, zeigt Home Assistant unter
> *Einstellungen → Geräte & Dienste → Entitäten* (Suche nach `base`). Dort
> lässt sich die ID auch umbenennen (z. B. in `number.arm_base`) — dann müssen
> Dashboard und Skripte entsprechend angepasst werden.

Beispiel: Greifer auf 140°, Basis 3 s nach links:

```yaml
action:
  - service: number.set_value
    target: { entity_id: number.0xe8f60afffefd3000_grip }
    data: { value: 140 }
  - service: number.set_value
    target: { entity_id: number.0xe8f60afffefd3000_base }
    data: { value: -80 }
  - delay: "00:00:03"
  - service: number.set_value
    target: { entity_id: number.0xe8f60afffefd3000_base }
    data: { value: 0 }
```

Getestet mit Zigbee2MQTT 2.12.1 und Home Assistant 2026.11.1 (EZSP v8):
Koppeln, Konverter, Entitäten und `grip = 140` → `grip_ist = 140` laufen.

#### 6.5.1 Skripte anlegen (`homeassistant/z2m-scripts.yaml`)

> **Bei aktivem AUTO laufen diese Skripte ins Leere.** Das Gerät ignoriert
> Achsbefehle, solange `auto=1` gilt (ab v5.4.3, siehe `docs/auto-mode.md`).
> Vorher `auto` auf 0 setzen — dafür gibt es das Skript
> `script.robotarm_auto_aus` bzw. die Entität `number.…_auto`.


Zwölf Skripte: Basis/Gelenk 1/Gelenk 2 je links+rechts (2 s Puls, dann 0),
Greifer auf/zu, AUTO an/aus, Stop, „zurück ins WLAN".

**Variante A – Datei** (HA OS, Supervised oder Docker mit Zugriff auf `/config`):

1. Datei öffnen: Dateieditor-, Samba- oder SSH-Add-on, alternativ
   `docker exec -it homeassistant vi /config/scripts.yaml`.
2. Inhalt von `homeassistant/z2m-scripts.yaml` **unter** die vorhandenen
   Skripte hängen — ohne zweites `scripts:`, gleiche Einrückung (zwei Leerzeichen).
3. *Entwicklerwerkzeuge → YAML → Skripte* neu laden (oder HA neu starten).

**Variante B – Oberfläche:** *Einstellungen → Automatisierungen & Szenen →
Skripte → **+ Skript hinzufügen** → ⋮ → In YAML bearbeiten* und die Blöcke
einzeln einfügen.

Prüfen: *Einstellungen → Entitäten*, Suche `script.robotarm_` → 12 Treffer.

#### 6.5.2 Dashboard anlegen

**Variante A – YAML-Datei** (so läuft es beim Test):

1. `homeassistant/z2m-dashboard.yaml` nach `/config/robotarm_dashboard.yaml`
   kopieren (gleicher Ordner wie `configuration.yaml`).
2. In `configuration.yaml` ergänzen:

```yaml
lovelace:
  dashboards:
    robot-arm:          # Schlüssel = URL-Pfad, Bindestrich ist Pflicht
      mode: yaml
      title: Roboterarm
      icon: mdi:robot
      show_in_sidebar: true
      filename: robotarm_dashboard.yaml
```

3. HA neu starten. Das Dashboard erscheint links in der Seitenleiste,
   erreichbar unter `/robot-arm`.

> Der Schlüssel **muss** einen Bindestrich enthalten — `robotarm` lehnt HA mit
> „Url path needs to contain a hyphen (-)" ab, das Frontend fällt dann in den
> Wiederherstellungsmodus. `check_config` meldet das nicht.

**Variante B – ohne Dateien:** *Einstellungen → Dashboards → **+ Dashboard
hinzufügen*** → Titel „Roboterarm", URL-Pfad `robot-arm`, „Leeres Dashboard" →
öffnen → ⋮ → *Rohkonfigurationseditor* → Inhalt von `z2m-dashboard.yaml`
einfügen (ab `views:`).

Die Ansicht enthält: Status (vier Istwerte), Greifer (Sollwinkel + Auf/Zu),
sechs Halte-Tasten für Basis und beide Gelenke, Automatik (an/aus/Stop/WLAN).

#### 6.5.3 Halte-Karte: Ressource registrieren

Die Karte `custom:robotarm-hold-button` (`homeassistant/robotarm-hold-button.js`)
fährt eine Achse, solange sie gedrückt wird, und schreibt beim Loslassen sofort
0 — auch bei `pointercancel`, Fokusverlust oder Tab-Wechsel.

1. Datei nach `/config/www/` kopieren (Ordner ggf. anlegen):
   `mkdir -p /config/www && cp homeassistant/robotarm-hold-button.js /config/www/`
2. In Home Assistant: *Einstellungen → Dashboards* → oben rechts **⋮** →
   **Ressourcen** → **+ Ressource hinzufügen**
   - URL: `/local/robotarm-hold-button.js`
   - Typ: **JavaScript-Modul**
3. Browser hart neu laden (**Strg+F5**). Ohne Reload bleibt die Meldung
   „Custom element doesn't exist: robotarm-hold-button".

> Menüpunkt „Ressourcen" fehlt? Im Profil (unten links) den **erweiterten
> Modus** aktivieren.
>
> **Nicht** über `configuration.yaml` → `lovelace: resources:`: Dashboards im
> Storage-Modus ignorieren den Block (Log: „Lovelace is running in storage
> mode"), die Karte zeigt dann „Konfigurationsfehler". Genau daran sind wir
> beim ersten Versuch gescheitert.

**Kartenparameter:**

| Feld | Pflicht | Bedeutung |
|---|---|---|
| `type` | ja | `custom:robotarm-hold-button` |
| `entity` | ja | number-Entität der Achse (`…_base`, `…_j1`, `…_j2`) |
| `value` | nein | Wert beim Drücken, Standard `50`; negativ = Gegenrichtung |
| `name` | nein | Beschriftung, Standard „Arm" |
| `icon` | nein | mdi-Icon, Standard `mdi:gesture-tap-hold` |

Beispiel:

```yaml
type: custom:robotarm-hold-button
entity: number.0xe8f60afffefd3000_base
value: -80
name: Basis links
icon: mdi:rotate-left
```

Rechts in der Karte steht der aktuelle Wert der Entität. Karte einfügen:
Dashboard öffnen → *Bearbeiten → Karte hinzufügen → Manuell* und den Block
einsetzen (oder direkt in `z2m-dashboard.yaml`).

Für den Greifer ist
die Karte nicht gedacht — der soll stehen bleiben, dafür die Skripte bzw. eine
Gradzahl verwenden.

**Kurz-Check nach dem Einbau**

- [ ] `script.robotarm_base_links` existiert und die Basis fährt
- [ ] `http://<ha>:8123/local/robotarm-hold-button.js` liefert 200
- [ ] Dashboard `/robot-arm` zeigt sechs Halte-Tasten ohne Fehlermeldung
- [ ] Taste halten → Arm fährt; loslassen → `number.…_base` steht auf 0

> **Werte:** Basis mit **±80** ansteuern – bei ±40 dreht sie unter Last nicht an.
> Greifer schließt auf **80**, nicht darunter (mechanischer Anschlag); die
> Firmware klemmt jeden Wert auf 80…180.

### 6.6 Optional: über ioBroker (wenn schon vorhanden)

Wer ioBroker ohnehin betreibt, kann HA über den Adapter anbinden, statt einen
zweiten Koordinator zu nutzen. Dafür liegen `homeassistant/robotarm.yaml`
(REST-Sensor, Kommandos, Skripte) und `homeassistant/dashboard.yaml` im Repo.
Voraussetzung: der ioBroker-Adapter läuft (Abschnitt 8) und der Arm ist im
Zigbee-Modus **dieses** ioBroker-Netzes.

## 7. Bekannte Fallstricke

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
10. **Nach dem Flashen kein WLAN?** Das Gerät öffnet `RobotArm-Setup`
    (Passwort `12345678`, Seite `http://192.168.4.1`). Dort WLAN und
    Gerätename eintragen. Zum Ändern später `…/forget?wifi=1`.

---

## 8. ioBroker-Adapter: Web-UI auch im Zigbee-Modus

> **AUTO-Sperre beachten:** Bei `auto=1` ignoriert das Gerät Achsbefehle.
> Der Adapter (ab 0.3.1) schaltet AUTO bei einem Reglerbefehl selbst ab;
> Skripte, die direkt auf `base`/`j1`/`j2`/`grip` schreiben, müssen vorher
> `auto=0` setzen.

Im Zigbee-Modus hat das Gerät kein WLAN und damit keine eigene Web-UI. Damit
du trotzdem dieselbe Oberfläche bekommst, liegt hier ein kleiner
ioBroker-Adapter: **`iobroker-adapter/`**. Er dient gleichzeitig als Brücke für
Home Assistant (Abschnitt 6.5). Er bringt eine Web-Oberfläche auf
den ioBroker-Host und schreibt auf **frei konfigurierbare Datenpunkte** — im
Zigbee-Betrieb also auf `zigbee.0.<ieee>.base` usw.

![Adapter-UI](docs/adapter-ui.png)

### 8.1 Installation

```bash
# auf dem ioBroker-Host
sudo cp -r iobroker-adapter /opt/iobroker/node_modules/iobroker.robotarm
sudo chown -R iobroker:iobroker /opt/iobroker/node_modules/iobroker.robotarm
cd /opt/iobroker
sudo -u iobroker iobroker add robotarm        # legt Instanz robotarm.0 an
sudo -u iobroker iobroker restart robotarm.0
```

Danach läuft die Oberfläche unter `http://<iobroker-host>:8095/` (Port in den
Instanz-Einstellungen änderbar).

### 8.2 Datenpunkte in den Einstellungen

Die Instanz-Einstellungen haben zwei Reiter: *Allgemein* (Port) und
*Anbindung*. Dort trägst du **nur den Geräte-Pfad** ein — die
Unter-Datenpunkte sind bei jeder Firmware gleich und werden automatisch
angehängt.

| Feld | Beispielwert |
|---|---|
| Basis-Pfad | `zigbee.0.e8f60afffefd3000` |

Daraus bindet der Adapter automatisch an:

```
<Basis>.base      <Basis>.j1        <Basis>.j2       <Basis>.grip
<Basis>.auto      <Basis>.wlan
<Basis>.base_ist  <Basis>.j1_ist    <Basis>.j2_ist   <Basis>.grip_ist
```

Der Pfad ist der Eintrag, den der Zigbee-Adapter für das Gerät anlegt — im
ioBroker-Objektbaum der Knoten `LOneArm_erforscht`. Fehlt ein Unter-Datenpunkt
(z. B. weil eine ältere Firmware keine Ist-Werte hat), wird er übersprungen.

![Einstellungen Allgemein](docs/adapter-einstellungen-allgemein.png)

![Einstellungen Anbindung](docs/adapter-einstellungen-anbindung.png)

**Port:** Standard ist **8095**. Steht das Feld auf `0`, nimmt der Adapter
automatisch `8095 + Instanznummer` — der zweite Arm landet damit ohne
Portkonflikt auf 8096.

**Name:** frei wählbar, erscheint im Kopf der Oberfläche (nützlich, wenn
mehrere Arme laufen).

### 8.2.1 Zweiter Arm

1. Admin → **Instanzen** → beim Adapter `robotarm` auf **+**
2. Die neue Instanz ist zunächst **deaktiviert** — in der Instanzliste
   aktivieren (Häkchen setzen)
3. In der neuen Instanz den **Basis-Pfad des zweiten Geräts** eintragen
   (z. B. `zigbee.0.<andere-ieee>`), Port leer bzw. `0` lassen
4. Speichern — der Adapter läuft dann auf 8096

Der Button **WEITERE ARME** in der Oberfläche listet alle aktiven Instanzen
mit Name, Port und Basis-Pfad und verlinkt sie direkt.

Der Adapter schreibt mit `ack=false` auf die Ziele, also genau so, wie es der
Zigbee-Adapter erwartet. Die Oberfläche liest die Werte zyklisch zurück und
zeigt auch Änderungen von außen (Skript, Alexa, anderes Dashboard).

Beim **Greifer** zeigt der Regler den Ist-Winkel aus `…grip_ist`, sofern
eingetragen. Grund: Der Sollwert `…grip` kann nach einem Reboot veraltet sein,
wenn das Gerät seinen Winkel aus dem NVS wiederherstellt. Die Achsen Basis,
Gelenk 1 und 2 zeigen dagegen den Sollwert (also die Geschwindigkeit) — ihr
Istwert ist im Stand immer 0.

### 8.3 Grenzen

- Reine Bedienoberfläche: keine eigene Logik, kein Speichern — alle Werte
  stehen in den Datenpunkten.
- Zeigt die Werte des **gerade aktiven** Modus. Ist der Arm im WLAN, sind die
  Zigbee-Datenpunkte alt; umgekehrt genauso. Das ist kein Fehler des Adapters.
- Der 8-s-Timeout der Firmware gilt zusätzlich: ohne neuen Befehl stoppen die
  Motoren im Zigbee-Modus von selbst.

---

## 9. Dateien

| Datei | Inhalt |
|---|---|
| `robotarm.ino` | komplette Firmware (Web-UI, API, AUTO, OTA, Zigbee) |
| `partitions.csv` | 4-MB-Tabelle: 2 App-Slots (OTA) + `zb_storage` für Zigbee |
| `iobroker/robotarm-converter.js` | externer Konverter für ioBroker.zigbee |
| `z2m/robotarm.mjs` | externer Konverter für Zigbee2MQTT (getestet) |
| `homeassistant/robotarm.yaml` | HA-Paket für die ioBroker-Brücke (optional) |
| `homeassistant/z2m-dashboard.yaml` | Lovelace-Ansicht für Z2M-Entitäten |
| `homeassistant/z2m-scripts.yaml` | Puls-Skripte für Basis/Gelenke (Z2M) |
| `homeassistant/robotarm-hold-button.js` | Lovelace-Karte „halten = fahren, loslassen = 0" |
| `homeassistant/dashboard.yaml` | Lovelace-Ansicht für die ioBroker-Brücke |
| `secrets.h.example` | Vorlage für WLAN-/OTA-Zugang |
| `firmware/robotarm-v5.4.4-merged.bin` | fertige Firmware zum Flashen (ohne Zugangsdaten); ältere Versionen liegen daneben |
| `docs/ui.png` | Screenshot der Web-UI |
| `docs/adapter-ui.png` | Screenshot der Adapter-Oberfläche |
| `iobroker-adapter/` | ioBroker-Adapter (UI auf konfigurierbaren Datenpunkten) |
| `.gitignore` | schließt `secrets.h` und Build-Artefakte aus |

Lizenz: MIT fuer den Adapter, Firmware fuer den privaten Gebrauch freigegeben.
