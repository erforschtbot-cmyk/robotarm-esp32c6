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
3. In den Instanz-Einstellungen **nur den Basis-Pfad** eintragen

Der Basis-Pfad ist der Geräte-Knoten aus dem Zigbee-Adapter, z. B.
`zigbee.0.e8f60afffefd3000`. Die Unter-Datenpunkte sind fest und werden
automatisch angehängt:

```
base  j1  j2  grip  auto  wlan  base_ist  j1_ist  j2_ist  grip_ist
```

**Port:** Standard 8095. Feld auf `0` = automatisch `8095 + Instanznummer`.

**Name:** erscheint im Kopf der Oberfläche.

**Zweiter Arm:** Admin → Instanzen → `+` bei `robotarm`, neue Instanz
**aktivieren** (wird deaktiviert angelegt), Basis-Pfad des zweiten Geräts
eintragen, Port auf `0` lassen → läuft auf 8096. Der Button **WEITERE ARME**
in der Oberfläche listet alle Arme.

Die Oberfläche läuft danach unter `http://<iobroker-host>:8095/`.

## Bedienung

- Slider für Greifer, Gelenk 2, Gelenk 1 und Basis (Reihenfolge wie am Arm)
- Basis und Gelenke fahren **nur solange der Regler gehalten wird** —
  loslassen setzt den Datenpunkt sofort auf 0
- Der Greifer bleibt auf dem eingestellten Winkel
- **AUTO** schaltet den Automatikbetrieb (Basis bleibt dabei stehen)
- Ein Reglerbefehl schaltet **AUTO vorher ab** (ab Adapter 0.3.1), weil das
  Gerät Achsbefehle ignoriert, solange `auto=1` gilt — sonst bewegt sich
  beim Ziehen des Reglers scheinbar nichts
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
