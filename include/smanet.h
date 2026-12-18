// SPDX-License-Identifier: LGPL-2.1-or-later
// Empfangsseite von SMA-Net (HDLC/PPP-aehnlicher Frames um SMA-Data).
// Ohne Arduino-Abhaengigkeiten, damit auf dem PC testbar.
#pragma once
#include <stddef.h>
#include <stdint.h>

struct SmaNetDecoder {
  static const size_t MAX_FRAME = 600;
  uint8_t buf[MAX_FRAME];
  size_t len = 0;
  bool esc = false;
  bool overflow = false;
  uint32_t bad = 0;  // Abschnitte zwischen zwei 0x7E mit Inhalt, aber falscher Pruefsumme/Aufbau

  // PPP FCS16, Polynom 0x8408 (reflektiert)
  static uint16_t fcs16(uint16_t fcs, uint8_t byte) {
    fcs ^= byte;
    for (int i = 0; i < 8; i++) fcs = (fcs & 1) ? (fcs >> 1) ^ 0x8408 : fcs >> 1;
    return fcs;
  }

  // true: ein gueltiger Frames liegt in buf[0..frameLen) (inkl. FF 03, ohne FCS)
  bool push(uint8_t byte, size_t &frameLen) {
    if (byte == 0x7E) {
      bool ok = false;
      if (!overflow && len >= 6) {
        uint16_t fcs = 0xFFFF;
        for (size_t i = 0; i < len; i++) fcs = fcs16(fcs, buf[i]);
        ok = fcs == 0xF0B8 && buf[0] == 0xFF && buf[1] == 0x03;
        if (ok) frameLen = len - 2;
      }
      if (!ok && len > 0) bad++;
      len = 0;
      esc = false;
      overflow = false;
      return ok;
    }
    if (byte == 0x7D) {
      esc = true;
      return false;
    }
    if (esc) {
      byte ^= 0x20;
      esc = false;
    }
    if (len < MAX_FRAME) buf[len++] = byte;
    else overflow = true;
    return false;
  }
};

// Sendeseite: baut einen kompletten Frames (7E ... 7E) fuer SMA-Data.
// Maskiert werden 7E, 7D und 11/12/13 (ACCM 0x000E0000 wie bei YASDI).
// out braucht im unguenstigsten Fall 2 * (n + 13) + 2 Byte. Rueckgabe: Laenge.
inline size_t smanetBuild(uint8_t *out, uint16_t src, uint16_t dst, uint8_t ctrl, uint8_t cnt,
                          uint8_t cmd, const uint8_t *payload, size_t n) {
  uint8_t raw[SmaNetDecoder::MAX_FRAME];
  size_t len = 0;
  raw[len++] = 0xFF;
  raw[len++] = 0x03;
  raw[len++] = 0x40;  // Protokoll 4041 (SMA-Net)
  raw[len++] = 0x41;
  raw[len++] = src & 0xFF;
  raw[len++] = src >> 8;
  raw[len++] = dst & 0xFF;
  raw[len++] = dst >> 8;
  raw[len++] = ctrl;
  raw[len++] = cnt;
  raw[len++] = cmd;
  for (size_t i = 0; i < n && len < sizeof(raw) - 2; i++) raw[len++] = payload[i];
  uint16_t fcs = 0xFFFF;
  for (size_t i = 0; i < len; i++) fcs = SmaNetDecoder::fcs16(fcs, raw[i]);
  fcs ^= 0xFFFF;
  raw[len++] = fcs & 0xFF;
  raw[len++] = fcs >> 8;
  size_t o = 0;
  out[o++] = 0x7E;
  for (size_t i = 0; i < len; i++) {
    uint8_t b = raw[i];
    if (b == 0x7E || b == 0x7D || b == 0x11 || b == 0x12 || b == 0x13) {
      out[o++] = 0x7D;
      out[o++] = b ^ 0x20;
    } else {
      out[o++] = b;
    }
  }
  out[o++] = 0x7E;
  return o;
}
