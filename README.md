# SMA-yasdi-ESP

SMA-Wechselrichter mit RS485 (SMA-Net / YASDI-Protokoll) direkt mit einem ESP32 nach MQTT bringen.

## Ziele
- Geraete selbst finden, keine Angabe der Anzahl
- Kanaele, Einheiten und Faktoren vom Geraet lesen (keine fest eingebauten Typen)
- MQTT so, dass Home Assistant die Sensoren selbst anlegt (Discovery) und ioBroker je Wert
  einen Datenpunkt bekommt

## Stand (1.1)
Der **Master** sucht die Geraete, holt die Kanallisten (einmal je Geraetetyp, bei 1200 Baud einige
Minuten, danach aus dem Flash), fragt alle `Abfrage alle` Sekunden die Momentwerte ab und sendet sie
per MQTT. **Es darf nur ein Master am Bus sein.**
- Passt die Laenge einer Antwort zweimal hintereinander nicht zur gespeicherten Kanalliste
  (z. B. anderer Softwarestand bei gleichem Typnamen), wird die Liste verworfen und neu geladen.
  Im Reiter Geraete geht das auch von Hand ("Kanallisten neu laden").
- Geraete, die nachts nicht antworten, gelten als offline und werden alle 2 Minuten erneut
  versucht, alle 30 Minuten wird neu gesucht. Neue Geraete werden dabei automatisch gefunden.
- Ein Watchdog startet das Geraet neu, wenn die Hauptschleife 60 s stehen bleibt; der Grund steht danach im Log.
- MQTT laeuft auf Wunsch ueber TLS (Einstellungen, "Verschluesselt"). Mit eingefuegtem CA-Zertifikat (PEM)
  wird der Server geprueft, ohne Zertifikat ist die Verbindung nur verschluesselt. Waehrend einer
  Firmware-Pruefung oder -Installation trennt das Geraet MQTT kurz, weil beide TLS-Verbindungen zusammen
  nicht in den Speicher passen.
- Parameter (Einstellwerte der Geraete) lassen sich im Reiter Geraete ueber "Parameter anzeigen" lesen,
  mit Einheit und Wertebereich. Es wird nur gelesen, nie geschrieben. Gelesen wird in der Pause
  zwischen zwei Abfragerunden (Abfrage `0F 04 00`, ohne SYN_ONLINE).
- Die Update-Pruefung liest die kleine Datei `latest.json` aus dem Branch `updates`; die
  Release-Pipeline traegt dort jedes neue Release ein ("stable" = neueste stabile Version, "beta" =
  neuestes Release ueberhaupt). Das braucht wenig Speicher fuer die TLS-Verbindung.
- Unter "Offset" lassen sich Zaehlerwerte eines Geraets anpassen, z. B. nach einem Tausch
  (E-Total, h-Total, h-On, Netz-Ein ...). Eingetragen wird die **Differenz** (alter minus neuer Stand, auch
  negativ, bis zu 10 Nachkommastellen), die zum Wert addiert wird, in MQTT und in der Anlagensumme.
  Pro Geraet wird der Offset mit einem Haken aktiviert; ohne Haken ist er aus und geloescht.
  Optional meldet sich ein Geraet unter einer anderen Seriennummer ("Melden als"), damit Themen und
  Entitaeten des alten Geraets weiterlaufen. In Home Assistant oder ioBroker gibt es beim Setzen
  einmalig einen Sprung.
- Die Geraeteliste (Seriennummer, Typ, Adresse) liegt im Flash und ueberlebt einen Neustart. Vergessen
  geht im Reiter Geraete ueber "Geraeteliste leeren".
- Kanalebene einstellbar: nur Benutzerebene (Standard), Benutzer und Installateur, oder alle
  Momentwerte. Werte der hoeheren Ebenen erscheinen in Home Assistant als Diagnose.

Es gibt zwei Firmwares: den **Master** (Standard) und einen reinen **Sniffer** (`esp32dev-sniffer`),
der nichts sendet und nur den Busverkehr mitschreibt (Log). Der Sniffer ist eine eigene Datei
und wird bei Bedarf separat geflasht.

## Todo
Offene Punkte. Sobald ein Punkt umgesetzt ist, wird er hier gestrichen.

- [ ] **Hardware-Hinweise** in die README: Transceiver (MAX3485 statt MAX485 bei 3,3 V), Vorspannung,
      kein Abschluss bei 1200 Baud noetig, Fehlersuche-Tabelle. Erst nach dem Test mit dem MAX3485.

## MQTT
- `<Praefix>/<Seriennummer>/<Kanal>` je Wert, retained (Standardpraefix `sma`), z. B. `sma/123456789/Pac`
- `<Praefix>/<Seriennummer>/status` `online`/`offline` je Geraet, `<Praefix>/status` fuer den ESP (Last Will)
- `<Praefix>/firmware/installed`, `…/latest`, `…/status` (`aktuell` oder `update verfügbar`)
- Home-Assistant-Discovery unter `homeassistant/...`: je Wechselrichter ein Geraet mit allen Werten,
  mit Einheit, `device_class` und `state_class` (Energie-Dashboard geeignet), dazu eine
  Update-Entitaet fuer die Firmware des ESP
- Statuskanaele (z. B. `Mode`, `Error`) zusaetzlich als Klartext unter `<Kanal>_text`, in Home Assistant
  als eigene Entitaet "<Kanal> Text"
- Anlage: `<Praefix>/anlage/pac` (Summe der Leistung aller Geraete, die online sind) und
  `<Praefix>/anlage/e_total` (Summe der Gesamterträge, nur wenn von allen Geraeten ein Wert vorliegt)
- Diagnose: `<Praefix>/gateway/{uptime,rssi,heap,minheap,frames,bad_frames}` jede Minute und je Geraet
  `<Seriennummer>/diag_polls`, `diag_timeouts`; in Home Assistant als Diagnose-Entitaeten
- Einheiten sind vereinheitlicht (mA wird zu A, `grdC` zu C), Werte sind auf sinnvolle Stellen gerundet

## Weboberflaeche
Kommt keine WLAN-Verbindung zustande (beim WT32-ETH01: und steckt kein LAN-Kabel),
oeffnet der ESP den offenen Access Point `SMA-ESP-xxxx` mit Captive Portal,
Oberflaeche unter http://192.168.4.1. Im Heimnetz ist er unter http://sma-esp.local
oder seiner IP erreichbar.

- **Status:** Version, Netzwerk, Bus-Zaehler
- **Geraete:** gefundene Wechselrichter mit allen Werten, Online-Status, neue Suche, Geraeteliste leeren,
  je Geraet "Parameter anzeigen"
- **Offset:** Zaehlerwerte je Geraet anpassen, optional unter anderer Seriennummer melden (siehe oben)
- **Einstellungen:** WLAN mit Netzsuche, Baudrate (Standard 1200), RX/TX/DE-Pins, Abfrageintervall,
  Kanalebene, MQTT, optionales Web-Passwort (Benutzer `admin`), Neustart, Werkseinstellungen,
  Einstellungen als Datei sichern und wieder einspielen (die Datei enthaelt auch die Passwoerter)
- **Firmware:** Der ESP prueft nach dem Start, einmal taeglich und beim Oeffnen des Reiters bei
  GitHub, ob es eine neuere Version gibt (Hinweis im Reiter und als Punkt in der Navigation,
  zusaetzlich per MQTT). "Installieren" laedt die Datei fuer das eigene Board aus den Releases und
  startet neu. Testversionen (beta) werden nur angeboten, wenn das Haekchen gesetzt ist.
  Die Verbindung ist verschluesselt, das Zertifikat wird geprueft. Eine Datei hochladen geht weiterhin.
- **Log:** Live-Ansicht, Pause, Leeren, Download (Puffer im RAM: Sniffer 64 KiB, Master 16 KiB).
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
A, B und GND an den Bus anschliessen. Beim Sniffer bleibt TX unbeschaltet. Das Modul muss die Senderichtung selbst umschalten (Automatik), sonst DE/RE-Pin einstellen.

## Bauen und flashen

    pio run -e esp32dev -t upload

Boards: `esp32dev`, `esp32c3-supermini`, `wt32-eth01`, dazu `esp32dev-sniffer`.
Die Partitionierung (`partitions.csv`, zwei App-Partitionen mit je 1,75 MB, 448 KB fuer die
Kanallisten) aendert sich nur beim Flashen per USB. Ein Wechsel auf eine Version mit anderer
Partitionierung geht deshalb nicht per Update. Ab `0.3.0-beta1` bleibt sie gleich.

Releases entstehen, wenn ein Tag `vX.Y.Z` oder `vX.Y.Z-betaN` gepusht wird (der Tag muss zu `FW_VERSION`
in `src/state.h` passen). Der Workflow baut alle Boards und haengt `firmware-<board>.bin` an das Release,
die Beschreibung stammt aus `release-notes/<tag>.md`. Danach traegt er das Release in `latest.json`
(Branch `updates`) ein. Tags mit Zusatz (`-beta1`) sind Vorabversionen.

## Aufzeichnen mit dem Sniffer
Die Sniffer-Firmware flashen. Dann im Reiter Log bei "Wenn Speicher voll" "Anhalten" waehlen,
das Log leeren, einen Master neu starten (damit die Geraetesuche dabei ist) und nach ein paar Minuten
das Log herunterladen. Kommen Bytes, aber keine Zeile mit `->`: A und B tauschen.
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
Der Puffer im Sniffer (64 KiB) reicht fuer etwa 10 Minuten Busverkehr. Fuer laengere Aufzeichnungen
im Reiter Log die Seite offen und im Vordergrund lassen: Sie schreibt alles mit, ein Klick auf
"Mitschnitt im Browser speichern" laedt die Datei herunter.
