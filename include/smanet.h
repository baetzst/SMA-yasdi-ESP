// SPDX-License-Identifier: LGPL-2.1-or-later
// Empfangsseite von SMA-Net (HDLC/PPP-aehnlicher Rahmen um SMA-Data).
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

  // PPP FCS16, Polynom 0x8408 (reflektiert)
  static uint16_t fcs16(uint16_t fcs, uint8_t byte) {
    fcs ^= byte;
    for (int i = 0; i < 8; i++) fcs = (fcs & 1) ? (fcs >> 1) ^ 0x8408 : fcs >> 1;
    return fcs;
  }

  // true: ein gueltiger Rahmen liegt in buf[0..frameLen) (inkl. FF 03, ohne FCS)
  bool push(uint8_t byte, size_t &frameLen) {
    if (byte == 0x7E) {
      bool ok = false;
      if (!overflow && len >= 6) {
        uint16_t fcs = 0xFFFF;
        for (size_t i = 0; i < len; i++) fcs = fcs16(fcs, buf[i]);
        ok = fcs == 0xF0B8 && buf[0] == 0xFF && buf[1] == 0x03;
        if (ok) frameLen = len - 2;
      }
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
