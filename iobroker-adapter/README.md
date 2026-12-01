# ioBroker Roboterarm

Web-Oberfläche für den **L One Desktop Robotic Arm** (ESP32-C6), die nicht
direkt mit dem Gerät spricht, sondern auf **frei wählbare ioBroker-Datenpunkte**
schreibt. Damit lässt sich der Arm auch im **Zigbee-Modus** bedienen, in dem
das Gerät selbst kein WLAN und keine eigene Weboberfläche hat.

```
Browser ──► iobroker.robotarm (Port 8095) ──► zigbee.0.<ieee>.base / j1 / j2 / grip / auto
```

## Installation

1. Ordner `iobroker.robotarm` nach `/opt/iobroker/node_modules/` kopieren
2. Instanz anlegen: `iobroker add robotarm`
3. In den Instanz-Einstellungen die Datenpunkte eintragen

Beispiel für die Zigbee-Variante (IEEE aus dem zigbee-Adapter):

| Feld | Beispiel |
|---|---|
| Basis | `zigbee.0.e8f60afffefd3000.base` |
| Gelenk 1 | `zigbee.0.e8f60afffefd3000.j1` |
| Gelenk 2 | `zigbee.0.e8f60afffefd3000.j2` |
| Greifer | `zigbee.0.e8f60afffefd3000.grip` |
| AUTO | `zigbee.0.e8f60afffefd3000.auto` |
| WLAN | `zigbee.0.e8f60afffefd3000.wlan` |
| Ist-Werte (optional) | `...base_ist`, `...j1_ist`, `...j2_ist`, `...grip_ist` |

Die Oberfläche läuft danach unter `http://<iobroker-host>:8095/`.

## Bedienung

- Slider für Greifer, Gelenk 2, Gelenk 1 und Basis (Reihenfolge wie am Arm)
- Basis und Gelenke fahren **nur solange der Regler gehalten wird** —
  loslassen setzt den Datenpunkt sofort auf 0
- Der Greifer bleibt auf dem eingestellten Winkel
- **AUTO** schaltet den Automatikbetrieb (Basis bleibt dabei stehen)
- **WLAN-MODUS** setzt `wlan = 1`: Das Gerät verlässt das Zigbee-Netz und
  rebootet ins WLAN

Die Oberfläche liest die Datenpunkte zyklisch und zeigt auch Änderungen, die
von außen kommen (z. B. ein Skript oder Alexa).

## Grenzen

- Der Adapter ist eine reine Bedienoberfläche; er rechnet nichts und speichert
  nichts. Alle Werte liegen in den konfigurierten Datenpunkten.
- Im Zigbee-Modus gilt der 8-Sekunden-Timeout der Firmware: Ohne neuen Befehl
  stoppen die Motoren. Das ist die zweite Sicherung hinter „Loslassen = 0".
- Im WLAN-Modus (eigene Geräte-Weboberfläche) braucht man diesen Adapter
  nicht.

## Lizenz

MIT
