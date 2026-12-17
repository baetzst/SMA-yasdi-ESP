# SMA-yasdi-ESP

SMA-Wechselrichter mit RS485 (SMA-Net / YASDI-Protokoll) direkt mit einem ESP32 nach MQTT
bringen, als Ersatz fuer [yasdi2mqtt](https://github.com/pkwagner/yasdi2mqtt).

## Ziele
- Geraete selbst finden, keine Angabe der Anzahl
- Kanaele, Einheiten und Faktoren vom Geraet lesen (keine fest eingebauten Typen)
- MQTT-Format wie yasdi2mqtt: `<prefix>/<sn>` mit `sn`, `time`, `values`

## Stand
Nur der **Bus-Sniffer**. Er sendet nichts und laeuft parallel zu yasdi2mqtt.
Noch nicht auf Hardware getestet.

## Weboberflaeche
Kommt keine WLAN-Verbindung zustande (beim WT32-ETH01: und steckt kein LAN-Kabel),
oeffnet der ESP den offenen Access Point `SMA-ESP-xxxx` mit Captive Portal,
Oberflaeche unter http://192.168.4.1. Im Heimnetz ist er unter http://sma-esp.local
oder seiner IP erreichbar.

- **Status:** Version, Netzwerk, Bus-Zaehler
- **Einstellungen:** WLAN mit Netzsuche, Baudrate, optionales Web-Passwort (Benutzer `admin`),
  Neustart, Werkseinstellungen
- **Firmware:** Update mit `firmware.bin` aus dem GitHub-Actions-Artefakt
- **Bus-Log:** Live-Ansicht, Pause, Leeren, Download (Puffer 64 KiB im RAM).
  "Wenn Speicher voll: Anhalten" behaelt den Anfang einer Aufzeichnung, z. B. die Geraetesuche

Der Access Point ist ohne Passwort: Solange er offen ist, kann jeder in Reichweite die
Einstellungen aendern, wenn kein Web-Passwort gesetzt ist. HTTP ist unverschluesselt.
Web-Passwort vergessen: Flash loeschen (`pio run -t erase`) und neu flashen.

## Verdrahtung

| RS485-Modul | ESP32 DevKit | C3 SuperMini | WT32-ETH01 |
|---|---|---|---|
| RO / RXD (Daten zum ESP) | GPIO16 | GPIO4 | RXD (IO5) |
| DE + RE (falls vorhanden) | GPIO4 | GPIO6 | 485_EN (IO33) |
| VCC | 3V3 | 3V3 | 3V3 |
| GND | GND | GND | GND |

A, B und GND des Busses parallel zum vorhandenen Adapter anschliessen.
DI / TXD des Moduls bleibt beim Sniffer unbeschaltet.

## Bauen und aufzeichnen

    pio run -e esp32dev -t upload
Dann im Reiter Bus-Log bei "Wenn Speicher voll" "Anhalten" waehlen, das Log leeren, yasdi2mqtt neu starten
(damit die Geraetesuche dabei ist) und nach ein paar Minuten das Log herunterladen.
Kommen Bytes, aber keine Zeile mit `->`: A und B tauschen.
Kommt gar nichts: pruefen, ob am Modul RXD und TXD anders herum bezeichnet sind.

## Werkzeuge
- `tools/parse_channels.py` liest die Kanallisten-Caches von YASDI
- `docs/protokoll.md` Protokollnotizen

## Lizenz
LGPL 2.1 oder neuer, siehe [LICENSE](LICENSE), wie [YASDI](https://github.com/konstantinblaesi/yasdi)
von SMA Solar Technology AG, dessen Quellen als Protokollreferenz dienen.
Dies ist kein Projekt von SMA.

## Langer Mitschnitt
Der Puffer im ESP (64 KiB) reicht fuer etwa 10 Minuten Busverkehr. Fuer laengere Aufzeichnungen
im Reiter Bus-Log die Seite offen und im Vordergrund lassen: Sie schreibt alles mit, ein Klick auf
"Mitschnitt im Browser speichern" laedt die Datei herunter.
