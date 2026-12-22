// SPDX-License-Identifier: LGPL-2.1-or-later
// Gemeinsame Daten von Master (master.cpp), MQTT (mqtt.cpp) und Weboberflaeche.
#pragma once
#include <Arduino.h>
#include <vector>
#include "chanlist.h"

// Ein Geraetetyp (z. B. "WR33-008") mit seiner Kanalliste
struct DevType {
  char name[9];
  std::vector<SpotChan> spots;
  std::vector<StatusBlob> statusTexts;  // Textlisten der Statuskanaele
  std::vector<SpotChan> params;         // Parameterkanaele (nur lesen)
  std::vector<StatusBlob> paramTexts;
  bool ready = false;      // Kanalliste liegt vor
  uint32_t retryAt = 0;    // nach einem Fehler frueestens dann wieder laden
  uint8_t mismatch = 0;    // Antworten, deren Laenge nicht zur Kanalliste passt (hintereinander)
};

struct Device {
  uint32_t serial = 0;
  uint16_t addr = 0xFFFF;
  char type[9] = {0};
  DevType *dt = nullptr;
  bool online = false;
  uint8_t fails = 0;
  uint32_t lastOk = 0;     // millis() der letzten gueltigen Antwort
  uint32_t nextTry = 0;    // fuer Geraete ohne Antwort (nachts)
  uint32_t polls = 0;
  uint32_t timeouts = 0;   // Abfragen ohne Antwort seit dem Start
  std::vector<double> vals; // zuletzt gelesene Werte (skaliert), gleiche Reihenfolge wie dt->spots
  bool pubValues = false;  // neue Werte warten auf MQTT
  bool pubStatus = false;  // Online/Offline hat sich geaendert
  bool pubDisc = false;    // Discovery muss (neu) gesendet werden
  std::vector<std::string> parr; // Felder als Hexdump (leer bei einzelnen Werten)
  std::vector<double> pvals; // zuletzt gelesene Parameter, Reihenfolge wie dt->params
  uint32_t paramAt = 0;    // millis() des Lesens, 0 = noch nie
};

extern std::vector<Device> devices;

// Wert fuer die Ausgabe: Einheit vereinheitlichen (mA -> A) und passend runden.
// Rueckgabe: Zeiger auf die Einheit, Text in buf.
const char *formatSpot(const SpotChan &c, double value, char *buf, size_t cap);
