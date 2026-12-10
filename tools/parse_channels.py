#!/usr/bin/env python3
# SPDX-License-Identifier: LGPL-2.1-or-later
"""Liest YASDI-Kanallisten-Caches (devices/<Typ>.bin).

Aufruf: parse_channels.py [--all] datei.bin ...
Ohne --all werden nur die Kanaele gezeigt, die yasdi2mqtt auf Benutzerebene sendet.
"""
import struct
import sys


def text(raw):
    return raw.split(b"\0")[0].decode("latin1").strip()


def channels(data):
    if data[0] not in (3, 10):
        raise ValueError("unbekannte Cache-Version")
    i = 1
    while i < len(data):
        index, ctype, ntype, level = struct.unpack_from("<BHHH", data, i)
        name = text(data[i + 7:i + 23])
        i += 23
        unit, gain = "", None
        if ctype & 0x01:  # analog: Einheit, Faktor, Offset (Parameter: Min/Max)
            unit = text(data[i:i + 8])
            gain = struct.unpack_from("<f", data, i + 8)[0]
            i += 16
        elif ctype & 0x02:  # digital: zwei Texte zu je 16 Byte
            i += 32
        elif ctype & 0x04:  # Zaehler: Einheit, Faktor
            unit = text(data[i:i + 8])
            gain = struct.unpack_from("<f", data, i + 8)[0]
            i += 12
        elif ctype & 0x08:  # Status: Laenge + Textliste
            i += 2 + struct.unpack_from("<H", data, i)[0]
        else:
            raise ValueError(f"unbekannter Kanaltyp {ctype:#06x}")
        yield index, ctype, ntype, level, name, unit, gain


def user_spot_value(channel):
    _, ctype, _, level, name, _, _ = channel
    spot = ctype & 0x0800 and not ctype & 0x2000  # Momentanwert, kein Testkanal
    return bool(spot and (not level & 0x00F0 or name == "E-Tag"))


def main():
    show_all = "--all" in sys.argv
    for path in (a for a in sys.argv[1:] if a != "--all"):
        with open(path, "rb") as handle:
            found = list(channels(handle.read()))
        print(f"{path}: {len(found)} Kanaele")
        for c in found:
            if show_all or user_spot_value(c):
                index, ctype, ntype, level, name, unit, gain = c
                factor = "" if gain is None else f"{gain:g}"
                print(f"  {name:18} idx={index:3} ctype={ctype:04x} ntype={ntype:04x} "
                      f"level={level:04x} {unit:6} {factor}")


if __name__ == "__main__":
    main()
