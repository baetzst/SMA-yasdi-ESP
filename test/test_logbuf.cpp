// SPDX-License-Identifier: LGPL-2.1-or-later
// Host-Test: g++ -Iinclude test/test_logbuf.cpp -o /tmp/l && /tmp/l
#include <cassert>
#include <cstdio>
#include "logbuf.h"

int main() {
  static LogBuffer<256> log;
  static LogBuffer<256>::Entry e;
  uint32_t pos = 0;
  assert(!log.read(pos, e));

  // Ueberlauf: nur die neuesten Eintraege bleiben, in richtiger Reihenfolge
  for (uint8_t i = 0; i < 100; i++) {
    uint8_t data[10] = {i};
    assert(log.add(i * 1000u, LogBuffer<256>::RAW, data, sizeof(data)));
  }
  pos = 0;
  int count = 0, last = -1;
  while (log.read(pos, e)) {
    assert(e.len == 10 && e.ms == e.data[0] * 1000u);
    assert(last < 0 || e.data[0] == last + 1);
    last = e.data[0];
    count++;
  }
  assert(last == 99 && count == 256 / 16);

  log.clear();
  log.stopWhenFull = true;
  uint8_t data[100] = {1};
  assert(log.add(1, LogBuffer<256>::RAW, data, 100));
  assert(log.add(2, LogBuffer<256>::RAW, data, 100));
  assert(!log.add(3, LogBuffer<256>::RAW, data, 100));
  pos = 12345678;  // ungueltige Position wird korrigiert
  assert(log.read(pos, e) && e.ms == 1);
  puts("OK");
}
