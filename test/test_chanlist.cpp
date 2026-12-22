// SPDX-License-Identifier: LGPL-2.1-or-later
// Host-Test: g++ -Iinclude test/test_chanlist.cpp -o /tmp/t && /tmp/t
#include <cassert>
#include <cstdio>
#include "chanlist.h"

static void put(std::vector<uint8_t> &v, uint8_t idx, uint16_t ct, uint16_t nt, uint16_t lv,
                const char *name, const char *unit, float gain, float off) {
  v.push_back(idx);
  for (uint16_t x : {ct, nt, lv}) { v.push_back(x & 0xFF); v.push_back(x >> 8); }
  uint8_t n[16] = {0};
  memcpy(n, name, strlen(name));
  v.insert(v.end(), n, n + 16);
  if (ct & CH_ANALOG || ct & CH_COUNTER) {
    uint8_t u[8] = {0};
    memcpy(u, unit, strlen(unit));
    v.insert(v.end(), u, u + 8);
    v.insert(v.end(), (uint8_t *)&gain, (uint8_t *)&gain + 4);
    if (ct & CH_ANALOG) v.insert(v.end(), (uint8_t *)&off, (uint8_t *)&off + 4);
  }
}

int main() {
  std::vector<uint8_t> l;
  put(l, 1, 0x0901, 0x0101, 0x0000, "Pac", "W", 1, 0);           // Word
  put(l, 2, 0x0401, 0x0101, 0x0000, "Param", "W", 1, 0);         // Parameter, nicht in der Antwort
  put(l, 3, 0x0901, 0x0104, 0x0000, "Uac", "V", 0.01f, 0);       // Float
  put(l, 4, 0x2901, 0x0101, 0x0000, "Test", "V", 1, 0);          // Testkanal
  put(l, 5, 0x0904, 0x0102, 0x0010, "E-Total", "kWh", 0.001f, 0); // Zaehler, Dword, Level 1
  put(l, 6, 0x0901, 0x0100, 0x0000, "Byte", "%", 1, 0);
  std::vector<SpotChan> s;
  assert(chanlistSpots(l.data(), l.size(), s));
  assert(s.size() == 4);
  {  // Statuskanal mit Texten
    std::vector<uint8_t> m;
    put(m, 1, 0x0901, 0x0101, 0x0000, "Pac", "W", 1, 0);
    const char txt[] = "Aus\0MPP\0Stoerung";
    size_t tl = sizeof(txt) - 1;
    // Kopf wie put(), dann Laenge und Texte
    std::vector<uint8_t> h;
    put(h, 2, 0x0908, 0x0100, 0x0000, "Mode", "", 1, 0);
    h.push_back(tl & 0xFF); h.push_back(tl >> 8);
    h.insert(h.end(), txt, txt + tl);
    m.insert(m.end(), h.begin(), h.end());
    std::vector<SpotChan> ms;
    std::vector<StatusBlob> tx;
    assert(chanlistSpots(m.data(), m.size(), ms, &tx));
    assert(ms.size() == 2 && ms[1].kind == CH_STATUS);
    assert(tx.size() == 1 && tx[0].spot == 1);
    std::string o;
    assert(statusTextAt(tx[0].text, 0, o) && o == "Aus");
    assert(statusTextAt(tx[0].text, 1, o) && o == "MPP");
    assert(statusTextAt(tx[0].text, 2, o) && o == "Stoerung");
    assert(!statusTextAt(tx[0].text, 3, o));
  }
  assert(!strcmp(s[0].name, "Pac") && spotWanted(s[0], 0) && s[0].form == 1);
  assert(!strcmp(s[1].name, "Uac") && s[1].form == 4);
  assert(!strcmp(s[2].name, "E-Total") && !spotWanted(s[2], 0) && spotWanted(s[2], 1) && spotWanted(s[2], 2) &&
         s[2].lvl == 1 && s[2].kind == CH_COUNTER);
  // abgeschnittene Liste wird abgelehnt
  assert(!chanlistSpots(l.data(), l.size() - 3, s));

  std::vector<uint8_t> r(SPOT_HEADER, 0);
  r.push_back(0xE8); r.push_back(0x03);                                  // Pac = 1000
  float f = 23100; r.insert(r.end(), (uint8_t *)&f, (uint8_t *)&f + 4);  // Uac = 231,00
  uint32_t e = 80289012; r.insert(r.end(), (uint8_t *)&e, (uint8_t *)&e + 4);
  r.push_back(7);
  chanlistSpots(l.data(), l.size(), s);
  size_t pos = SPOT_HEADER;
  double v;
  assert(spotValue(s[0], r.data(), r.size(), pos, v) && v == 1000);
  assert(spotValue(s[1], r.data(), r.size(), pos, v) && fabs(v - 231.0) < 1e-3);
  assert(spotValue(s[2], r.data(), r.size(), pos, v) && fabs(v - 80289.012) < 0.05);
  assert(spotValue(s[3], r.data(), r.size(), pos, v) && v == 7);
  assert(!spotValue(s[3], r.data(), r.size(), pos, v));  // zu kurz

  {
    std::vector<uint8_t> nl;
    put(nl, 1, CH_SPOT | CH_COUNTER, 0x0102, 0x00, "Netz-Ein", "", 1, 0);
    std::vector<SpotChan> ns;
    assert(chanlistSpots(nl.data(), nl.size(), ns) && !strcmp(ns[0].unit, "h"));
  }
  // Parameterkanaele: Min/Max statt Faktor, Werte unskaliert, Kopf 5 Byte
  {
    std::vector<uint8_t> pl;
    put(pl, 1, CH_PARA | CH_ANALOG, 0x0102, 0x10, "Plimit", "W", 10.0f, 5000.0f);  // DWORD
    put(pl, 2, CH_SPOT | CH_ANALOG, 0x0101, 0x00, "Pac", "W", 1, 0);               // kein Parameter
    put(pl, 3, CH_PARA | CH_ANALOG, 0x0104, 0x10, "Uzwk", "V", 90.0f, 200.0f);      // Float
    std::vector<SpotChan> ps;
    assert(chanlistParams(pl.data(), pl.size(), ps) && ps.size() == 2);
    assert(!strcmp(ps[0].name, "Plimit") && ps[0].gain == 10.0f && ps[0].offset == 5000.0f);
    std::vector<uint8_t> pr = {0x0F, 0x04, 0x00, 0x02, 0x00};
    uint32_t pv = 7500; pr.insert(pr.end(), (uint8_t *)&pv, (uint8_t *)&pv + 4);
    float pf = 123.5f; pr.insert(pr.end(), (uint8_t *)&pf, (uint8_t *)&pf + 4);
    size_t pp = PARAM_HEADER;
    double q;
    assert(paramValue(ps[0], pr.data(), pr.size(), pp, q) && q == 7500);  // ohne Faktor
    assert(paramValue(ps[1], pr.data(), pr.size(), pp, q) && q == 123.5);
    assert(pp == pr.size());
    // Feld aus 3 Bytes (nType 0x0300): Hexdump, Kopf nur einmal
    SpotChan af = {};
    af.form = 0; af.count = 3; af.kind = CH_STATUS;
    const uint8_t ad[] = {1, 0xAB, 0xFF, 9};
    size_t ap = 1;
    std::string hx;
    assert(paramValue(af, ad, sizeof(ad), ap, q, &hx) && hx == "AB FF 09" && ap == 4);
    ap = 2;
    assert(!paramValue(af, ad, sizeof(ad), ap, q, &hx));
  }

  assert(decimalsFor(0.001) == 3 && decimalsFor(1) == 0 && decimalsFor(0.01) == 2);
  assert(decimalsFor(0.00027778) == 4);
  assert(outUnit("mA").scale == 0.001 && !strcmp(outUnit("mA").unit, "A"));
  char slug[32];
  slugify("Tkk max", slug, sizeof(slug));
  assert(!strcmp(slug, "Tkk_max"));
  slugify("A.Ms.Vol", slug, sizeof(slug));
  assert(!strcmp(slug, "A_Ms_Vol"));
  puts("OK");
}
