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

yasdi2mqtt sendet die Momentanwerte (cType 0x0800, ohne Testbit 0x2000), deren
Lese-Level (`Level & 0x00F0`) 0 ist. Bei allen sechs Testgeraeten stimmen die Namen.
