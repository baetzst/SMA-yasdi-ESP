// SPDX-License-Identifier: LGPL-2.1-or-later
// SMA-Kanallisten (Antwort auf GET_CINFO) lesen und Momentanwerte (GET_DATA) auswerten.
// Ohne Arduino-Abhaengigkeiten, damit auf dem PC testbar. Quelle: eigene Mitschnitte und
// Beschreibung des Formats, kein Code aus YASDI uebernommen.
#pragma once
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

// Kanaltyp (cType)
enum : uint16_t {
  CH_ANALOG = 0x0001, CH_DIGITAL = 0x0002, CH_COUNTER = 0x0004, CH_STATUS = 0x0008,
  CH_PARA = 0x0400, CH_SPOT = 0x0800, CH_TEST = 0x2000
};

struct SpotChan {
  char name[17];
  char unit[9];
  float gain;
  float offset;
  uint8_t form;     // 0 Byte, 1 Word, 2 Dword, 4 Float
  uint8_t count;    // Anzahl Werte (Feld, hoeherwertiges Byte von nType), mindestens 1
  uint8_t kind;     // CH_ANALOG, CH_COUNTER, CH_DIGITAL oder CH_STATUS
  uint8_t lvl;      // Lesestufe: 0 Benutzer, 1 Installateur, 2 Service
  bool eTag;        // Tagesertrag, wird immer gesendet
};

// Texte eines Statuskanals (z. B. Mode, Error): nullgetrennte Liste, der Rohwert ist der Index
struct StatusBlob {
  uint16_t spot;     // Index in der Liste der Momentwerte
  std::string text;
};

// Text zum Rohwert idx aus der Liste; false, wenn es keinen gibt
static inline bool statusTextAt(const std::string &blob, unsigned idx, std::string &out) {
  size_t start = 0;
  for (unsigned n = 0; start <= blob.size(); n++) {
    size_t end = blob.find('\0', start);
    if (end == std::string::npos) end = blob.size();
    if (n == idx) {
      out = blob.substr(start, end - start);
      return start < blob.size() || !out.empty();
    }
    if (end >= blob.size()) break;
    start = end + 1;
  }
  return false;
}

static inline void chanText(char *dst, const uint8_t *src, size_t n) {
  size_t len = 0;
  while (len < n && src[len]) len++;
  while (len && src[len - 1] == ' ') len--;
  memcpy(dst, src, len);
  dst[len] = 0;
}

static inline uint16_t le16(const uint8_t *p) { return p[0] | (p[1] << 8); }

static inline int spotWidth(uint8_t form) {
  switch (form) {
    case 0: return 1;
    case 1: return 2;
    case 2:
    case 4: return 4;
    default: return 0;
  }
}

// Liest die Kanalliste (Rohdaten der GET_CINFO-Stuecke hintereinander) und liefert alle
// Momentwert-Kanaele in Listenreihenfolge, nur diese stehen in der GET_DATA-Antwort.
// Rueckgabe false: Liste kaputt oder Kanal mit Wertefeld (wird nicht unterstuetzt).
// params = true: statt der Momentwerte die Parameterkanaele (bei Analogkanaelen stehen in gain/offset
// dann Minimum und Maximum, ein Faktor wird nicht angewendet).
static inline bool chanlistSelect(const uint8_t *d, size_t len, bool params, std::vector<SpotChan> &out,
                                  std::vector<StatusBlob> *texts) {
  size_t i = 0;
  out.clear();
  if (texts) texts->clear();
  while (i < len) {
    if (i + 23 > len) return false;
    uint16_t ctype = le16(d + i + 1), ntype = le16(d + i + 3), level = le16(d + i + 5);
    SpotChan c;
    memset(&c, 0, sizeof(c));
    chanText(c.name, d + i + 7, 16);
    i += 23;
    c.gain = 1;
    const uint8_t *tp = nullptr;
    size_t tl = 0;
    if (ctype & CH_ANALOG) {
      if (i + 16 > len) return false;
      chanText(c.unit, d + i, 8);
      memcpy(&c.gain, d + i + 8, 4);
      memcpy(&c.offset, d + i + 12, 4);
      i += 16;
      c.kind = CH_ANALOG;
    } else if (ctype & CH_DIGITAL) {
      i += 32;
      c.kind = CH_DIGITAL;
    } else if (ctype & CH_COUNTER) {
      if (i + 12 > len) return false;
      chanText(c.unit, d + i, 8);
      memcpy(&c.gain, d + i + 8, 4);
      i += 12;
      c.kind = CH_COUNTER;
      // "Netz-Ein" liefert keine Einheit, sind aber Stunden
      if (!c.unit[0] && !strcmp(c.name, "Netz-Ein")) strcpy(c.unit, "h");
    } else if (ctype & CH_STATUS) {
      if (i + 2 > len) return false;
      tp = d + i + 2;
      tl = le16(d + i);
      i += 2 + tl;
      c.kind = CH_STATUS;
    } else {
      return false;
    }
    if (i > len) return false;
    if (params ? (ctype & CH_PARA) != 0 : ((ctype & CH_SPOT) && !(ctype & CH_TEST))) {
      if (ntype & 0x08) return false;  // Wertefeld: Aufbau unbekannt, dann Offsets unsicher
      c.form = ntype & 0x07;
      c.count = (ntype >> 8) ? (ntype >> 8) : 1;
      if (!spotWidth(c.form)) return false;
      c.lvl = (level >> 4) & 0x0F;
      c.eTag = !strcmp(c.name, "E-Tag");
      if (texts && c.kind == CH_STATUS && tp) texts->push_back({(uint16_t)out.size(), std::string((const char *)tp, tl)});
      out.push_back(c);
    }
  }
  return true;
}

static inline bool chanlistSpots(const uint8_t *d, size_t len, std::vector<SpotChan> &out,
                                 std::vector<StatusBlob> *texts = nullptr) {
  return chanlistSelect(d, len, false, out, texts);
}
static inline bool chanlistParams(const uint8_t *d, size_t len, std::vector<SpotChan> &out,
                                  std::vector<StatusBlob> *texts = nullptr) {
  return chanlistSelect(d, len, true, out, texts);
}

// Wird der Kanal bei der eingestellten Ebene gesendet? level: 0 nur Benutzer,
// 1 Benutzer und Installateur, 2 und mehr alle Momentwerte
static inline bool spotWanted(const SpotChan &c, int level) { return c.eTag || level >= 2 || c.lvl <= level; }

// Kopf der Antwort auf GET_DATA mit Maske 090F: Maske(2) Index(1) Anzahl(2) Zeit(4) Zeitbasis(4)
static const size_t SPOT_HEADER = 13;

// Wert eines Kanals aus der Antwort lesen und skalieren (Roh * Faktor + Offset).
// Rueckgabe false: Antwort zu kurz. pos wird weitergeschoben.
static inline bool spotValue(const SpotChan &c, const uint8_t *d, size_t len, size_t &pos,
                             double &value) {
  int w = spotWidth(c.form);
  if (pos + w > len) return false;
  double raw;
  if (c.form == 0) raw = d[pos];
  else if (c.form == 1) raw = le16(d + pos);
  else if (c.form == 2) raw = (uint32_t)le16(d + pos) | ((uint32_t)le16(d + pos + 2) << 16);
  else {
    float f;
    memcpy(&f, d + pos, 4);
    raw = f;
  }
  pos += w;
  if (c.kind == CH_ANALOG) value = raw * c.gain + c.offset;
  else if (c.kind == CH_COUNTER) value = raw * c.gain;
  else value = raw;
  return true;
}

// Antwort auf GET_DATA mit Maske 040F (Parameter): Maske(2) Index(1) Anzahl(2), dann die Werte
// der Parameterkanaele in Listenreihenfolge, unskaliert.
static const size_t PARAM_HEADER = 5;

// Felder (count > 1, z. B. Versionsstaende aus 10 Bytes) kommen als Hexdump nach arr, value bleibt 0.
static inline bool paramValue(const SpotChan &c, const uint8_t *d, size_t len, size_t &pos, double &value,
                              std::string *arr = nullptr) {
  int w = spotWidth(c.form);
  if (arr) arr->clear();
  if (c.count > 1) {
    size_t n = (size_t)w * c.count;
    if (pos + n > len) return false;
    if (arr)
      for (size_t i = 0; i < n; i++) {
        char b[4];
        snprintf(b, sizeof(b), i ? " %02X" : "%02X", d[pos + i]);
        *arr += b;
      }
    value = 0;
    pos += n;
    return true;
  }
  if (pos + w > len) return false;
  if (c.form == 0) value = d[pos];
  else if (c.form == 1) value = le16(d + pos);
  else if (c.form == 2) value = (uint32_t)le16(d + pos) | ((uint32_t)le16(d + pos + 2) << 16);
  else {
    float f;
    memcpy(&f, d + pos, 4);
    value = f;
  }
  pos += w;
  return true;
}

// Einheit und Wert fuer MQTT vereinheitlichen. Ergebnis: Einheit, Faktor fuer den Wert und
// Nachkommastellen. Home Assistant braucht die Einheiten in gaengiger Schreibweise, und der
// Strom kommt je nach Typ in mA oder A.
struct OutUnit {
  const char *unit;
  double scale;
  const char *deviceClass;  // oder ""
  const char *stateClass;   // oder ""
};

static inline OutUnit outUnit(const char *u) {
  if (!strcmp(u, "mA")) return {"A", 0.001, "current", "measurement"};
  if (!strcmp(u, "A")) return {"A", 1, "current", "measurement"};
  if (!strcmp(u, "V")) return {"V", 1, "voltage", "measurement"};
  if (!strcmp(u, "W")) return {"W", 1, "power", "measurement"};
  if (!strcmp(u, "VA")) return {"VA", 1, "apparent_power", "measurement"};
  if (!strcmp(u, "VAr")) return {"var", 1, "reactive_power", "measurement"};
  if (!strcmp(u, "Hz")) return {"Hz", 1, "frequency", "measurement"};
  if (!strcmp(u, "grdC")) return {"\xC2\xB0" "C", 1, "temperature", "measurement"};
  if (!strcmp(u, "kWh")) return {"kWh", 1, "energy", "total_increasing"};
  if (!strcmp(u, "Wh")) return {"Wh", 1, "energy", "total_increasing"};
  if (!strcmp(u, "kW")) return {"kW", 1, "power", "measurement"};
  if (!strcmp(u, "h")) return {"h", 1, "duration", "total_increasing"};
  if (!strcmp(u, "Ohm")) return {"\xCE\xA9", 1, "", "measurement"};
  if (!strcmp(u, "kOhm")) return {"k\xCE\xA9", 1, "", "measurement"};
  if (!strcmp(u, "%")) return {"%", 1, "", "measurement"};
  return {u, 1, "", ""};
}

// Nachkommastellen aus dem Faktor (0.001 -> 3), begrenzt auf 0..4
static inline int decimalsFor(double gain) {
  if (gain <= 0) return 0;
  int d = (int)ceil(-log10(gain) - 1e-6);
  return d < 0 ? 0 : (d > 4 ? 4 : d);
}

// "Tkk max" -> "Tkk_max", "A.Ms.Vol" -> "A_Ms_Vol" (Themen und IDs ohne Leerzeichen und Sonderzeichen;
// Punkte sind in Home Assistant als Objekt-ID unzulaessig und machen in ioBroker aus einem Datenpunkt Ordner)
static inline void slugify(const char *in, char *out, size_t cap) {
  size_t o = 0;
  for (; *in && o + 1 < cap; in++) {
    char c = *in;
    bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              c == '-';
    out[o++] = ok ? c : '_';
  }
  out[o] = 0;
}
