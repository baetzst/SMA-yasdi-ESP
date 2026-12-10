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
oeffnet der ESP den Access Point `SMA-ESP-xxxx`
(Passwort `smasniffer`), Oberflaeche unter http://192.168.71.1. Im Heimnetz ist er unter
http://sma-esp.local oder seiner IP erreichbar. Der WT32-ETH01 nutzt auch LAN.

- Live-Log, Pause, Loeschen, Download als Textdatei (Puffer 64 KiB im RAM)
- "Voll: anhalten" behaelt den Anfang einer Aufzeichnung, z. B. die Geraetesuche
- WLAN, Baudrate, optionales Web-Passwort (Benutzer `admin`)
- Firmware-Update (`firmware.bin` aus dem GitHub-Actions-Artefakt)

Das Web-Passwort geht unverschluesselt (HTTP) ueber das Netz.
Vergessen: Flash loeschen (`pio run -t erase`) und neu flashen.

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
Dann in der Weboberflaeche "Voll: anhalten" waehlen, das Log loeschen, yasdi2mqtt neu starten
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
