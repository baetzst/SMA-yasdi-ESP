// SPDX-License-Identifier: LGPL-2.1-or-later
#pragma once
#include <Arduino.h>
#include <utility>
#include <vector>
#include "logbuf.h"

// Zwei getrennte Firmwares: Master (Standard) und Sniffer (nur mithoeren, -DSNIFFER_ONLY)
#ifdef SNIFFER_ONLY
#define MASTER_BUILD false
#else
#define MASTER_BUILD true
#endif
#ifndef BOARD_NAME
#define BOARD_NAME "unbekannt"
#endif

#define FW_VERSION "1.1.0-beta8"

struct Config {
  String ssid;
  String wifiPass;
  String webPass;  // leer = kein Login
  uint32_t baud = 1200;
  bool master = MASTER_BUILD;  // Master sendet auf den Bus, Sniffer (eigene Firmware) hoert nur mit
  int rxPin = RS485_RX_PIN, txPin = RS485_TX_PIN, dePin = RS485_DE_PIN;  // -1 = nicht benutzt
  String mqttHost;
  uint16_t mqttPort = 1883;
  String mqttUser, mqttPass;
  String mqttPrefix = "sma";
  bool mqttTls = false;    // MQTT ueber TLS (meist Port 8883)
  String energyOffsets;    // "Seriennummer/Kanal=Wert;..." Versatz fuer Zaehlerkanaele (z. B. nach Geraetetausch); alt: "Seriennummer=kWh" = E-Total
  String serialMap;        // "echte Nr=gemeldete Nr;..." (z. B. Ersatzgeraet unter der alten Nummer melden)
  String mqttCa;           // CA-Zertifikat (PEM); leer = Zertifikat nicht pruefen
  String discPrefix = "homeassistant";
  bool discovery = true;   // Home-Assistant-Discovery senden
  uint8_t level = 0;       // Kanalebene: 0 Benutzer, 1 Benutzer+Installateur, 2 alle Momentwerte
  bool betaUpdates = false;  // auch Testversionen anbieten
  uint32_t discMin = 30;   // Minuten zwischen zwei Geraetesuchen, 0 = nur auf Knopfdruck
  uint32_t interval = 30;  // Sekunden zwischen dem Beginn zweier Abfragerunden, 0 = kontinuierlich
};

// Der Sniffer braucht Platz fuer Mitschnitte. Der Master zeichnet normalerweise nicht auf; dort bleibt
// der RAM frei, weil der TLS-Aufbau fuer das Update einen grossen zusammenhaengenden Block braucht.
#ifdef SNIFFER_ONLY
#define LOG_SIZE 65536
#else
#define LOG_SIZE 16384
#endif
typedef LogBuffer<LOG_SIZE> SnifferLog;

extern Config config;
extern SnifferLog logBuffer;
extern bool capturePaused;
enum LogLevel : uint8_t { LOG_ERROR = 0, LOG_WARN = 1, LOG_INFO = 2, LOG_DEBUG = 3, LOG_TRACE = 4 };
extern uint8_t logLevel;  // Fehler, Warnung, Info, Debug (+ entschluesselte Frames), Trace (+ Rohdaten)
extern uint32_t rawBytes, frames;
uint32_t badFrames();  // Frames mit falscher PrÃ¼fsumme (SignalqualitÃ¤t)

// Pruefung der Pin-Einstellungen, leerer Text = in Ordnung
String validatePins(int rx, int tx, int de);

void loadConfig();
void saveConfig();
void resetConfig();
// eine Log-Zeile als Text (mit Zeilenende) an out anhaengen
void formatEntry(const SnifferLog::Entry &e, String &out);
// Meldung auf USB ausgeben und ins Log schreiben
void logMessage(const String &text, LogLevel level = LOG_INFO);

// Master (master.cpp), MQTT (mqtt.cpp)
void masterBegin();
void masterLoop();
void masterOnFrame(const uint8_t *frame, size_t len);  // gueltiger Frames, ab FF 03, ohne FCS
void masterRediscover();
uint32_t publishSerial(uint32_t serial);  // Seriennummer fuer MQTT/HA (config.serialMap), sonst die echte
void masterRepublish();                  // alle Werte und Discovery neu senden
double channelOffset(uint32_t serial, const char *channel);  // Versatz eines Zaehlerkanals (config.energyOffsets)
void masterOffsetChannels(uint32_t serial, std::vector<std::pair<String, String>> &out);  // Zaehlerkanaele (Name, Einheit)
void masterDevices(std::vector<std::pair<uint32_t, String>> &out);  // bekannte Geraete (Seriennummer, Typ)
void masterReadParams(uint32_t serial);  // Parameter des Geraets lesen (nur lesen)
void masterForgetDevices();  // Geraeteliste (RAM und Flash) leeren, danach neu suchen
void masterReloadLists();  // alle Kanallisten verwerfen und neu vom Geraet laden
String masterState();
String devicesJson();
String paramsJson(uint32_t serial);  // gelesene Parameter eines Geraets
// Firmware-Update von GitHub (update.cpp)
void updateBegin();
void updateLoop();
void updateCheckNow();       // Pruefung im Hintergrund starten
void updateInstall();        // gefundene Version installieren
String updateJson();         // Stand fuer die Weboberflaeche
bool updateBusy();            // Pruefung oder Installation laeuft (TLS braucht den Speicher)
bool updateAvailable();
bool updateChecked();        // mindestens eine Pruefung erfolgreich
String updateLatest();
String updateReleaseUrl();
bool updateTakeChanged();    // true, wenn sich das Ergebnis seit dem letzten Aufruf geaendert hat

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
