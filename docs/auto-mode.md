# AUTO ab v5.4.3

In WLAN und Zigbee besitzt AUTO die Achsen, solange `auto=1` gilt.
Befehle an `base`, `j1`, `j2` und `grip` werden dann ignoriert (auch 0
oder wiederholte Werte). Sie schalten AUTO nicht aus und ändern dessen
NVS-Einstellung nicht. Erst `auto=0` beendet AUTO und erlaubt manuelle
Achsbefehle. In WLAN war diese Sperre bereits vorhanden.

AUTO an/aus wird weiterhin in NVS gespeichert und beim Boot geladen.
Sicherheitsstopps für Updates und Moduswechsel bleiben erhalten; diese
Schutzfunktionen werden durch die Achsensperre nicht aufgehoben.
Die Änderung verhindert keine Hardwarefehler oder Firmware-Abstürze.
Der Zigbee-Sollwert `auto` ist weiterhin kein verlässlicher Istwert.

Prüfung: native Tests der Zigbee-Callbacks mit aktiver/inaktiver AUTO-Sperre,
Null-/wiederholten Befehlen, NVS-Schreibprüfung und Greiferbegrenzung.
WLAN: Prüfung des vorhandenen Guards für alle vier Achsen.
