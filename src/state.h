// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <Arduino.h>
#include "logbuf.h"

#define FW_VERSION "0.1.0-beta6"

struct Config {
  String ssid;
  String wifiPass;
  String webPass;  // leer = kein Login
  uint32_t baud = 1200;
};

typedef LogBuffer<65536> SnifferLog;

extern Config config;
extern SnifferLog logBuffer;
extern bool capturePaused;
extern uint32_t rawBytes, frames;

void loadConfig();
void saveConfig();
void resetConfig();
// eine Log-Zeile als Text (mit Zeilenende) an out anhaengen
void formatEntry(const SnifferLog::Entry &e, String &out);
// Meldung auf USB ausgeben und ins Bus-Log schreiben
void logMessage(const String &text);

void networkBegin();
void networkLoop();
String networkStatus();
bool networkApActive();
void webBegin();
void webLoop();
