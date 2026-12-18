# Protokollnotizen (aus den YASDI-Quellen und einem Cache von fuenf Geraetetypen)

## Leitung
RS485, 1200 Baud 8N1 (Standard in `yasdi.ini`), halbduplex.

## SMA-Net-Rahmen
`7E | FF 03 | Protokoll (BE, SMA-Data = 4041) | SMA-Data | FCS16 (LE) | 7E`

- Maskierung: `7D`, danach Byte XOR 0x20 (fuer 7E, 7D und die Zeichen der ACCM 0x000E0000)
- FCS: PPP FCS16 (CRC-16/X-25)

## SMA-Data-Kopf (7 Byte)
`Quelle (LE16) | Ziel (LE16) | Ctrl | Paketzaehler | Kommando`

Ctrl: 0x40 = Antwort, 0x80 = Broadcast/Gruppe.

| Cmd | Name |
|-----|------|
| 1 | GET_NET |
| 2 | SEARCH_DEV |
| 3 | CFG_NETADR |
| 6 | GET_NET_START |
| 9 | GET_CINFO (Kanalliste) |
| 10 | SYN_ONLINE |
| 11 | GET_DATA |

## Kanalliste
Pro Kanal: Index (1), cType (2), nType (2), Level (2), Name (16), danach je nach cType
analog: Einheit (8) + Faktor (float) + Offset (float); digital: 2 x 16 Byte;
Zaehler: Einheit (8) + Faktor (float); Status: Laenge (2) + Texte.
Die Cache-Datei von YASDI hat davor ein Versionsbyte (10).

Momentwerte haben cType 0x0800 (ohne Testbit 0x2000). Die Lesestufe steht in `Level & 0x00F0`:
0 = Benutzer, 0x10 = Installateur, 0x20 = Service. Bei den Testgeraeten sind je Typ etwa die Haelfte
der Momentwerte auf Stufe 0, der Rest auf Stufe 1 und 2 (z. B. Temperaturen, Phasenstroeme).

## Am Bus bestaetigt (Mitschnitt mit dem Sniffer, 6 Geraete, 5 Typen, ca. 6 Minuten)
534 von 535 Rahmen hatten eine gueltige Pruefsumme (beim letzten fehlt der Rest, weil der 64-KiB-Puffer nach knapp 6 Minuten voll war).
Verdrahtung, 1200 Baud und die Maskierung (7D + Byte XOR 20 auch fuer 11 und 13) stimmen.

Ctrl: 0x80 = Broadcast-Anfrage, 0x00 = Anfrage an ein Geraet, 0x40 = Antwort.

### Geraetesuche (vorhandener Master, ca. 19 s bei 6 Geraeten)
1. Master (Adresse 0) sendet Broadcast `GET_NET_START` (Cmd 6). Jedes Geraet antwortet mit
   Seriennummer (LE32) + Typ (8 Zeichen, z. B. `WR33-008`).
2. Fuer jedes Geraet ein `CFG_NETADR` (Cmd 3) mit Seriennummer + Adresse (LE16), das Geraet bestaetigt.
3. Broadcast `GET_NET` (Cmd 1): Geraete ohne Adresse melden sich mit Quelle 0xFFFF und Typ.
   Ein Geraet blieb bei Adresse 0xFFFF, es wurde danach mit Ziel 0xFFFF abgefragt.
   Ursache (YASDI `stateconfig.c`/`plant.c`): Der Master aendert eine Adresse nur, wenn sie doppelt
   vorkommt oder ausserhalb des erlaubten Bereichs liegt (unteres Byte 1..255, Bus-ID im Bereich).
   0xFFFF liegt im Bereich und ist eindeutig, also bekommt das Geraet per `CFG_NETADR` wieder 0xFFFF.
   Im Mitschnitt antworten die fuenf anderen Geraete bei `GET_NET_START` schon mit ihrer gespeicherten
   Adresse (1..5), das sechste meldet 0xFFFF (noch nie vergeben).
4. Es gibt keine Angabe zur Geraeteanzahl auf dem Bus, die Suche endet nach einer Wartezeit.

### Abfrage (Zyklus)
- Pro Geraet: `SYN_ONLINE` (Cmd 10, Broadcast) mit der aktuellen Unix-Zeit (LE32), danach `GET_DATA`
  (Cmd 11) mit Nutzdaten `0F 09 00` (alle Momentanwerte). Die Antwort kommt in zwei Teilen:
  erster Teil Paketzaehler 1, der Master fragt mit leerem `GET_DATA` nach, der Rest hat Zaehler 0.
- Antwort beginnt mit `01 00` + Zeit (LE32) + `01 00 00 00`, dann die Rohwerte in Reihenfolge der Kanalliste.
- Antwortzeit eines Geraets ca. 100 bis 150 ms, ein Durchlauf aller 6 Geraete dauert ca. 19 s.
- Im ersten Mitschnitt kamen die Kanallisten aus dem Cache, `GET_CINFO` (Cmd 9) wurde nicht gesendet.

### Kanalliste holen (`GET_CINFO`, zweiter Mitschnitt, Cache war geleert)
- Pro Geraetetyp einmal, nach der Adressvergabe (hier ca. 11 Minuten fuer 5 Geraete, bei 1200 Baud).
- Master sendet `GET_CINFO` (ctrl 0x00, cnt 0, **leere Nutzdaten**) an das Geraet.
- Das Geraet antwortet mit Stuecken (ctrl 0x40) von meist 80 bis 81 Byte. Der Zaehler `cnt` zaehlt
  **abwaerts** (z. B. 91, 90, ... 0). Der Master holt jedes weitere Stueck mit einem leeren `GET_CINFO`
  (ctrl 0x00) mit demselben `cnt`. Das Stueck mit `cnt` 0 ist das letzte.
- Alle Stuecke hintereinander ergeben die Kanalliste im Cache-Format (ohne das Versionsbyte).
  Bei allen 5 Typen stimmt sie Byte fuer Byte mit der Cache-Datei von YASDI ueberein.
- Groesse: 7,0 bis 8,1 KB bei den vier alten Typen, 15,0 KB beim WRTP2S39. Zeit: 94 bis 108 s bzw. 151 s je Typ.
- Sonderfall WRTP2S39: Zaehler startet bei 255 und zaehlt nur bis 194 abwaerts, das letzte Stueck hat 0
  (insgesamt 63 Stuecke, Stuecke 222 bis 248 Byte). Also nicht auf lueckenlosen Zaehler pruefen, sondern
  bis `cnt` = 0 lesen und jeweils den zuletzt empfangenen Zaehler zurueckschicken.
- Die Liste muss im Flash (LittleFS) liegen, ein Typ braucht bis 15 KB, die Verarbeitung also stueckweise.
