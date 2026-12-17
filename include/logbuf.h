// SPDX-License-Identifier: LGPL-2.1-or-later
// Ringpuffer fuer Log-Eintraege. Positionen zaehlen fortlaufend, alte Eintraege fallen weg.
// Ohne Arduino-Abhaengigkeiten, damit auf dem PC testbar.
#pragma once
#include <stddef.h>
#include <stdint.h>

template <size_t SIZE>
class LogBuffer {
 public:
  enum Type : uint8_t { RAW = 0, TEXT = 1, FRAME = 2 };
  struct Entry {
    uint32_t ms;
    uint8_t type;
    uint8_t len;
    uint8_t data[255];
  };

  bool stopWhenFull = false;

  // false: Puffer voll und stopWhenFull gesetzt
  bool add(uint32_t ms, Type type, const uint8_t *data, uint8_t len) {
    const size_t need = HEADER + len;
    while (head - tail + need > SIZE) {
      if (stopWhenFull) return false;
      tail += HEADER + at(tail + 5);
    }
    for (int i = 0; i < 4; i++) put(ms >> (8 * i));
    put(type);
    put(len);
    for (size_t i = 0; i < len; i++) put(data[i]);
    return true;
  }

  // Liest den Eintrag an pos und setzt pos auf den naechsten. false: nichts Neues.
  bool read(uint32_t &pos, Entry &e) const {
    // zu alt oder aus der Zeit vor einem Neustart: beim aeltesten Eintrag beginnen
    if (pos - tail > head - tail) pos = tail;
    if (pos == head) return false;
    e.ms = 0;
    for (int i = 0; i < 4; i++) e.ms |= (uint32_t)at(pos + i) << (8 * i);
    e.type = at(pos + 4);
    e.len = at(pos + 5);
    for (size_t i = 0; i < e.len; i++) e.data[i] = at(pos + HEADER + i);
    pos += HEADER + e.len;
    return true;
  }

  void clear() { tail = head; }
  size_t used() const { return head - tail; }
  uint32_t begin() const { return tail; }

 private:
  static_assert((SIZE & (SIZE - 1)) == 0, "SIZE muss eine Zweierpotenz sein");
  static const size_t HEADER = 6;
  uint8_t buf[SIZE];
  uint32_t head = 0, tail = 0;

  uint8_t at(uint32_t pos) const { return buf[pos % SIZE]; }
  void put(uint8_t b) { buf[head++ % SIZE] = b; }
};
