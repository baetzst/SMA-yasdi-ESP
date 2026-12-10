// SPDX-License-Identifier: LGPL-2.1-or-later
// Host-Test: g++ -Iinclude test/test_smanet.cpp -o /tmp/t && /tmp/t
#include <cassert>
#include <cstdio>
#include <vector>
#include "smanet.h"

int main() {
  // Pruefwert von CRC-16/X-25
  uint16_t f = 0xFFFF;
  for (const char *p = "123456789"; *p; p++) f = SmaNetDecoder::fcs16(f, *p);
  assert((f ^ 0xFFFF) == 0x906E);

  // Rahmen mit Bytes, die maskiert werden muessen
  std::vector<uint8_t> body = {0xFF, 0x03, 0x40, 0x41, 0, 0, 0, 0, 0x80, 0, 6, 0x7E, 0x7D, 0x11};
  uint16_t fcs = 0xFFFF;
  for (uint8_t b : body) fcs = SmaNetDecoder::fcs16(fcs, b);
  fcs ^= 0xFFFF;
  std::vector<uint8_t> full = body;
  full.push_back(fcs & 0xFF);
  full.push_back(fcs >> 8);
  std::vector<uint8_t> wire = {0x7E};
  for (uint8_t b : full) {
    if (b == 0x7E || b == 0x7D || (b >= 0x11 && b <= 0x13)) {
      wire.push_back(0x7D);
      wire.push_back(b ^ 0x20);
    } else wire.push_back(b);
  }
  wire.push_back(0x7E);

  SmaNetDecoder d;
  int found = 0;
  size_t n = 0;
  for (int round = 0; round < 2; round++)
    for (uint8_t b : wire)
      if (d.push(b, n)) {
        found++;
        assert(n == body.size());
        for (size_t i = 0; i < n; i++) assert(d.buf[i] == body[i]);
      }
  assert(found == 2);
  puts("OK");
}
