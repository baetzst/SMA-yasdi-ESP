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

  // Gesendete Rahmen gegen Mitschnitte vom Bus (Master = yasdi2mqtt)
  struct Case {
    uint16_t src, dst;
    uint8_t ctrl, cnt, cmd;
    std::vector<uint8_t> payload, wire;
  } cases[] = {
      // GET_NET_START (Broadcast)
      {0, 0, 0x80, 0, 6, {}, {0x7E, 0xFF, 0x03, 0x40, 0x41, 0, 0, 0, 0, 0x80, 0, 6, 0xD7, 0xC0, 0x7E}},
      // GET_CINFO, Pruefsumme enthaelt 0x12 und wird maskiert
      {0, 5, 0x00, 0, 9, {}, {0x7E, 0xFF, 0x03, 0x40, 0x41, 0, 0, 5, 0, 0, 0, 9, 0x98, 0x7D, 0x32, 0x7E}},
      // GET_DATA, alle Momentanwerte
      {0, 5, 0x00, 0, 11, {0x0F, 0x09, 0x00}, {0x7E, 0xFF, 0x03, 0x40, 0x41, 0, 0, 5, 0, 0, 0, 0x0B, 0x0F, 0x09, 0x00, 0xFF, 0x8B, 0x7E}},
  };
  for (auto &c : cases) {
    uint8_t out[64];
    size_t n = smanetBuild(out, c.src, c.dst, c.ctrl, c.cnt, c.cmd, c.payload.data(), c.payload.size());
    assert(n == c.wire.size());
    for (size_t i = 0; i < n; i++) assert(out[i] == c.wire[i]);
  }
  // Rundlauf mit Nutzdaten, die maskiert werden muessen
  {
    uint8_t pl[] = {0x7E, 0x7D, 0x11, 0x12, 0x13, 0x00, 0xFF};
    uint8_t out[64];
    size_t n = smanetBuild(out, 0, 0xFFFF, 0x00, 3, 11, pl, sizeof(pl));
    SmaNetDecoder dd;
    size_t fl = 0;
    bool got = false;
    for (size_t i = 0; i < n; i++)
      if (dd.push(out[i], fl)) got = true;
    assert(got && fl == 11 + sizeof(pl));
    for (size_t i = 0; i < sizeof(pl); i++) assert(dd.buf[11 + i] == pl[i]);
  }
  puts("OK");
}
