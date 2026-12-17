// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <Arduino.h>
#include "logbuf.h"

#define FW_VERSION "0.2.0-beta2"

struct Config {
  String ssid;
  String wifiPass;
  String webPass;  // leer = kein Login
  uint32_t baud = 1200;
  // Betriebsart: false = nur mithoeren (Sniffer), true = Master (sendet auf den Bus)
  bool master = false;
  int rxPin = RS485_RX_PIN, txPin = RS485_TX_PIN, dePin = RS485_DE_PIN;  // -1 = nicht benutzt
  String mqttHost;
  uint16_t mqttPort = 1883;
  String mqttUser, mqttPass;
  String mqttPrefix = "sma";
  String discPrefix = "homeassistant";
  bool discovery = true;   // Home-Assistant-Discovery senden
  bool jsonTopic = false;  // zusaetzlich ein JSON-Thema je Geraet
  uint32_t interval = 30;  // Sekunden zwischen zwei Abfragerunden
};

typedef LogBuffer<65536> SnifferLog;

extern Config config;
extern SnifferLog logBuffer;
extern bool capturePaused;
extern uint32_t rawBytes, frames;

// Pruefung der Pin-Einstellungen, leerer Text = in Ordnung
String validatePins(int rx, int tx, int de);

void loadConfig();
void saveConfig();
void resetConfig();
// eine Log-Zeile als Text (mit Zeilenende) an out anhaengen
void formatEntry(const SnifferLog::Entry &e, String &out);
// Meldung auf USB ausgeben und ins Bus-Log schreiben
void logMessage(const String &text);

// Master (master.cpp), MQTT (mqtt.cpp)
void masterBegin();
void masterLoop();
void masterOnFrame(const uint8_t *frame, size_t len);  // gueltiger Rahmen, ab FF 03, ohne FCS
void masterRediscover();
void masterReloadLists();  // alle Kanallisten verwerfen und neu vom Geraet laden
String masterState();
String devicesJson();
void mqttBegin();
void mqttLoop();
String mqttState();
extern uint32_t lastRxMs;

bool networkOnline();
void networkBegin();
void networkLoop();
String networkStatus();
bool networkApActive();
void webBegin();
void webLoop();
