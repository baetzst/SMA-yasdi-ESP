# SMA-yasdi-ESP

SMA-Wechselrichter mit RS485 (SMA-Net / YASDI-Protokoll) direkt mit einem ESP32 nach MQTT
bringen, als Ersatz fuer [yasdi2mqtt](https://github.com/pkwagner/yasdi2mqtt).

## Ziele
- Geraete selbst finden, keine Angabe der Anzahl
- Kanaele, Einheiten und Faktoren vom Geraet lesen (keine fest eingebauten Typen)
- MQTT so, dass Home Assistant die Sensoren selbst anlegt (Discovery) und ioBroker je Wert
  einen Datenpunkt bekommt

## Stand
Zwei Betriebsarten, umschaltbar in den Einstellungen:
- **Sniffer** (Standard): sendet nichts, laeuft parallel zu einem anderen Master.
- **Master** (`0.2.0-beta`, noch nicht auf Hardware getestet): sucht die Geraete, holt die
  Kanallisten (einmal je Geraetetyp, bei 1200 Baud einige Minuten, danach aus dem Flash),
  fragt alle `Abfrage alle` Sekunden die Momentwerte ab und sendet sie per MQTT.
  **Es darf nur ein Master am Bus sein**, yasdi2mqtt muss gestoppt sein.
  Passt die Laenge einer Antwort zweimal hintereinander nicht zur gespeicherten Kanalliste
  (z. B. anderer Softwarestand bei gleichem Typnamen), wird die Liste verworfen und neu geladen.
  Im Reiter Geraete geht das auch von Hand ("Kanallisten neu laden").
  Geraete, die nachts nicht antworten, gelten als offline und werden alle 2 Minuten
  erneut versucht, alle 30 Minuten wird neu gesucht.

## MQTT
- `<Praefix>/<Seriennummer>/<Kanal>` je Wert, retained (Standardpraefix `sma`), z. B. `sma/123456789/Pac`
- `<Praefix>/<Seriennummer>/status` `online`/`offline` je Geraet, `<Praefix>/status` fuer den ESP (Last Will)
- optional `<Praefix>/<Seriennummer>/state` als JSON mit allen Werten
- Home-Assistant-Discovery unter `homeassistant/sensor/...`: je Wechselrichter ein Geraet mit
  allen Werten, mit Einheit, `device_class` und `state_class` (Energie-Dashboard geeignet)
- Einheiten sind vereinheitlicht (mA wird zu A, `grdC` zu C), Werte sind auf sinnvolle
  Stellen gerundet. Es werden dieselben Kanaele wie bei yasdi2mqtt gesendet (Benutzerebene).

## Weboberflaeche
Kommt keine WLAN-Verbindung zustande (beim WT32-ETH01: und steckt kein LAN-Kabel),
oeffnet der ESP den offenen Access Point `SMA-ESP-xxxx` mit Captive Portal,
Oberflaeche unter http://192.168.4.1. Im Heimnetz ist er unter http://sma-esp.local
oder seiner IP erreichbar.

- **Status:** Version, Netzwerk, Bus-Zaehler
- **Geraete:** gefundene Wechselrichter mit allen Werten, Online-Status, neue Suche
- **Einstellungen:** WLAN mit Netzsuche, Betriebsart, Baudrate, RX/TX/DE-Pins, Abfrageintervall,
  MQTT, optionales Web-Passwort (Benutzer `admin`), Neustart, Werkseinstellungen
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
| DI / TXD (nur Master) | GPIO4 | GPIO5 | TXD (IO17) |
| DE + RE (nur bei Modulen ohne Automatik) | nicht benutzt | nicht benutzt | nicht benutzt |
| VCC | 3V3 | 3V3 | 3V3 |
| GND | GND | GND | GND |

Das sind die Standardwerte je Board, alle Pins sind in den Einstellungen aenderbar (`-1` = nicht benutzt).
A, B und GND des Busses parallel zum vorhandenen Adapter anschliessen. Im Sniffer-Betrieb bleibt TX
unbeschaltet. Das Modul muss die Senderichtung selbst umschalten (Automatik), sonst DE/RE-Pin einstellen.

## Bauen und aufzeichnen

    pio run -e esp32dev -t upload
Dann im Reiter Bus-Log bei "Wenn Speicher voll" "Anhalten" waehlen, das Log leeren, yasdi2mqtt neu starten
(damit die Geraetesuche dabei ist) und nach ein paar Minuten das Log herunterladen.
Kommen Bytes, aber keine Zeile mit `->`: A und B tauschen.
Kommt gar nichts: pruefen, ob am Modul RXD und TXD anders herum bezeichnet sind.

## Werkzeuge
- `tools/parse_channels.py` liest die Kanallisten-Caches von YASDI
- `tools/reassemble_cinfo.py` setzt die Kanallisten aus einem Sniffer-Mitschnitt zusammen
- `docs/protokoll.md` Protokollnotizen

## Lizenz
LGPL 2.1 oder neuer, siehe [LICENSE](LICENSE), wie [YASDI](https://github.com/konstantinblaesi/yasdi)
von SMA Solar Technology AG, dessen Quellen als Protokollreferenz dienen.
Dies ist kein Projekt von SMA.

## Langer Mitschnitt
Der Puffer im ESP (64 KiB) reicht fuer etwa 10 Minuten Busverkehr. Fuer laengere Aufzeichnungen
im Reiter Bus-Log die Seite offen und im Vordergrund lassen: Sie schreibt alles mit, ein Klick auf
"Mitschnitt im Browser speichern" laedt die Datei herunter.
