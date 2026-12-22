// SPDX-License-Identifier: LGPL-2.1-or-later
// SMA-ESP: hoert am RS485-Bus mit (Sniffer) oder fragt als Master die Wechselrichter ab.
// Im Sniffer-Betrieb bleibt der Sendetreiber aus und TX wird nicht belegt.
#include <Arduino.h>
#include <Preferences.h>
#include <esp_task_wdt.h>
#include <esp_idf_version.h>
#include "smanet.h"
#include "state.h"

Config config;
SnifferLog logBuffer;
bool capturePaused = false;
uint8_t logLevel = MASTER_BUILD ? LOG_INFO : LOG_TRACE;  // Master: Info; Sniffer: alles
uint32_t rawBytes = 0, frames = 0;
uint32_t lastRxMs = 0;

static SmaNetDecoder decoder;
uint32_t badFrames() { return decoder.bad; }
static uint8_t line[32];
static uint8_t lineLen = 0;
static uint32_t lineStartMs = 0, lastByteMs = 0;

void loadConfig() {
  Preferences prefs;
  prefs.begin("sma", false);
  config.ssid = prefs.getString("ssid", "");
  config.wifiPass = prefs.getString("wifipass", "");
  config.webPass = prefs.getString("webpass", "");
  config.baud = prefs.getUInt("baud", 1200);
  config.master = MASTER_BUILD;
  config.rxPin = prefs.getInt("rx", RS485_RX_PIN);
  config.txPin = prefs.getInt("tx", RS485_TX_PIN);
  config.dePin = prefs.getInt("de", RS485_DE_PIN);
  config.mqttHost = prefs.getString("mqhost", "");
  config.mqttPort = prefs.getUShort("mqport", 1883);
  config.mqttUser = prefs.getString("mquser", "");
  config.mqttPass = prefs.getString("mqpass", "");
  config.mqttPrefix = prefs.getString("mqpre", "sma");
  config.mqttTls = prefs.getBool("mqtls", false);
  config.mqttCa = prefs.getString("mqca", "");
  config.energyOffsets = prefs.getString("eoffs", "");
  config.serialMap = prefs.getString("smap", "");
  config.discPrefix = prefs.getString("mqdisc", "homeassistant");
  config.discovery = prefs.getBool("hadisc", true);
  config.level = prefs.getUChar("level", 0);
  config.betaUpdates = prefs.getBool("beta", false);
  logLevel = prefs.getUChar("loglevel", MASTER_BUILD ? LOG_INFO : LOG_TRACE);
  if (logLevel > LOG_TRACE) logLevel = LOG_INFO;
  config.interval = prefs.getUInt("interval", 30);
  config.discMin = prefs.getUInt("discmin", 30);
  prefs.end();
  // ungueltige Pins aus dem Speicher nie benutzen
  if (validatePins(config.rxPin, config.txPin, config.dePin).length()) {
    config.rxPin = RS485_RX_PIN;
    config.txPin = RS485_TX_PIN;
    config.dePin = RS485_DE_PIN;
  }
}

void saveConfig() {
  Preferences prefs;
  prefs.begin("sma", false);
  prefs.putString("ssid", config.ssid);
  prefs.putString("wifipass", config.wifiPass);
  prefs.putString("webpass", config.webPass);
  prefs.putUInt("baud", config.baud);
  prefs.putInt("rx", config.rxPin);
  prefs.putInt("tx", config.txPin);
  prefs.putInt("de", config.dePin);
  prefs.putString("mqhost", config.mqttHost);
  prefs.putUShort("mqport", config.mqttPort);
  prefs.putString("mquser", config.mqttUser);
  prefs.putString("mqpass", config.mqttPass);
  prefs.putString("mqpre", config.mqttPrefix);
  prefs.putBool("mqtls", config.mqttTls);
  prefs.putString("mqca", config.mqttCa);
  prefs.putString("eoffs", config.energyOffsets);
  prefs.putString("smap", config.serialMap);
  prefs.putString("mqdisc", config.discPrefix);
  prefs.putBool("hadisc", config.discovery);
  prefs.putUChar("level", config.level);
  prefs.putBool("beta", config.betaUpdates);
  prefs.putUChar("loglevel", logLevel);
  prefs.putUInt("interval", config.interval);
  prefs.putUInt("discmin", config.discMin);
  prefs.end();
}

void resetConfig() {
  Preferences prefs;
  prefs.begin("sma", false);
  prefs.clear();
  prefs.end();
}

static const char *cmdName(uint8_t cmd);

// Pins pruefen, damit eine falsche Eingabe den ESP nicht unbrauchbar macht.
// tx/de duerfen -1 sein (nicht benutzt), rx nicht.
static bool pinExists(int pin) {
#if CONFIG_IDF_TARGET_ESP32C3
  return pin >= 0 && pin <= 21 && !(pin >= 12 && pin <= 17);  // 12..17: Flash
#else
  return pin >= 0 && pin <= 39 && !(pin >= 6 && pin <= 11);  // 6..11 Flash
#endif
}

static bool pinReserved(int pin, String &why) {
#if CONFIG_IDF_TARGET_ESP32C3
  if (pin == 18 || pin == 19) { why = "USB"; return true; }
#endif
#ifdef USE_ETH
  if (pin == 0 || pin == 16 || pin == 18 || pin == 19 || pin == 21 || pin == 22 || pin == 23 || pin == 25 ||
      pin == 26 || pin == 27) {
    why = "LAN";
    return true;
  }
#endif
  return false;
}

String validatePins(int rx, int tx, int de) {
  String why;
  if (!pinExists(rx) || pinReserved(rx, why)) return "RX-Pin " + String(rx) + " ist nicht verwendbar" + (why.length() ? " (" + why + ")" : "");
  if (tx != -1) {
    if (!pinExists(tx) || pinReserved(tx, why)) return "TX-Pin " + String(tx) + " ist nicht verwendbar" + (why.length() ? " (" + why + ")" : "");
#if !CONFIG_IDF_TARGET_ESP32C3
    if (tx >= 34) return "TX-Pin " + String(tx) + " ist nur ein Eingang";
#endif
  }
  if (de != -1) {
    if (!pinExists(de) || pinReserved(de, why)) return "DE-Pin " + String(de) + " ist nicht verwendbar" + (why.length() ? " (" + why + ")" : "");
#if !CONFIG_IDF_TARGET_ESP32C3
    if (de >= 34) return "DE-Pin " + String(de) + " ist nur ein Eingang";
#endif
  }
  if (tx != -1 && tx == rx) return "RX und TX sind derselbe Pin";
  if (de != -1 && (de == rx || de == tx)) return "DE ist derselbe Pin wie RX oder TX";
  return "";
}

void formatEntry(const SnifferLog::Entry &e, String &out) {
  char tmp[16];
  snprintf(tmp, sizeof(tmp), "[%9lu]", (unsigned long)e.ms);
  out += tmp;
  if (e.type == SnifferLog::RAW) {
    for (size_t i = 0; i < e.len; i++) {
      snprintf(tmp, sizeof(tmp), " %02X", e.data[i]);
      out += tmp;
    }
  } else if (e.type == SnifferLog::FRAME && e.len == 11) {
    // Protokoll (BE) | Quelle (LE) | Ziel (LE) | Ctrl | Paketzaehler | Cmd | Laenge (LE)
    char text[128];
    snprintf(text, sizeof(text),
             " -> prot=%02X%02X src=%u dst=%u ctrl=%02X cnt=%u cmd=%u %s len=%u", e.data[0],
             e.data[1], e.data[2] | (e.data[3] << 8), e.data[4] | (e.data[5] << 8), e.data[6],
             e.data[7], e.data[8], cmdName(e.data[8]), e.data[9] | (e.data[10] << 8));
    out += text;
  } else {
    out += ' ';
    for (size_t i = 0; i < e.len; i++) out += (char)e.data[i];
  }
  out += '\n';
}

static void emit(uint32_t ms, SnifferLog::Type type, const uint8_t *data, uint8_t len, bool keep) {
  static SnifferLog::Entry e;
  e.ms = ms;
  e.type = type;
  e.len = len;
  memcpy(e.data, data, len);
  String text;
  formatEntry(e, text);
  Serial.print(text);
  // Der Loglevel bestimmt, was gespeichert wird; die Pause betrifft nur Frames und Rohdaten
  if (keep && (!capturePaused || type == SnifferLog::TEXT)) logBuffer.add(ms, type, data, len);
}

void logMessage(const String &text, LogLevel level) {
  size_t len = text.length() > 255 ? 255 : text.length();
  emit(millis(), SnifferLog::TEXT, (const uint8_t *)text.c_str(), len, level <= logLevel);
}

static void flushLine() {
  if (lineLen) emit(lineStartMs, SnifferLog::RAW, line, lineLen, logLevel >= LOG_TRACE);
  lineLen = 0;
}

static const char *cmdName(uint8_t cmd) {
  switch (cmd) {
    case 1: return "GET_NET";
    case 2: return "SEARCH_DEV";
    case 3: return "CFG_NETADR";
    case 6: return "GET_NET_START";
    case 9: return "GET_CINFO";
    case 10: return "SYN_ONLINE";
    case 11: return "GET_DATA";
    case 12: return "SET_DATA";
    default: return "?";
  }
}

static void emitFrame(const uint8_t *f, size_t n) {
  // FF 03 | Protokoll (BE) | Quelle (LE) | Ziel (LE) | Ctrl | Paketzaehler | Cmd
  if (n < 11) return;
  uint8_t d[11];
  memcpy(d, f + 2, 9);  // Protokoll, Quelle, Ziel, Ctrl, Zaehler, Cmd
  d[9] = (n - 11) & 0xFF;
  d[10] = (n - 11) >> 8;
  emit(millis(), SnifferLog::FRAME, d, sizeof(d), logLevel >= LOG_DEBUG);
}

static void sniff() {
  while (Serial1.available()) {
    uint8_t byte = Serial1.read();
    uint32_t now = millis();
    if (lineLen && now - lastByteMs > 100) flushLine();
    if (!lineLen) lineStartMs = now;
    lastByteMs = now;
    lastRxMs = now;
    line[lineLen++] = byte;
    rawBytes++;
    size_t frameLen = 0;
    if (decoder.push(byte, frameLen)) {
      frames++;
      flushLine();
      emitFrame(decoder.buf, frameLen);
      masterOnFrame(decoder.buf, frameLen);
    } else if (lineLen == sizeof(line)) {
      flushLine();
    }
  }
  if (lineLen && millis() - lastByteMs > 100) flushLine();
}

// Watchdog: bleibt die Hauptschleife laenger als WDT_SECONDS stehen, startet das Geraet neu.
// Der Update-Task laeuft separat und beruehrt die Hauptschleife nicht.
static const uint32_t WDT_SECONDS = 60;

static void watchdogBegin() {
#if ESP_IDF_VERSION_MAJOR >= 5
  esp_task_wdt_config_t c = {};
  c.timeout_ms = WDT_SECONDS * 1000;
  c.idle_core_mask = (1 << portNUM_PROCESSORS) - 1;
  c.trigger_panic = true;
  if (esp_task_wdt_reconfigure(&c) != ESP_OK) esp_task_wdt_init(&c);
#else
  esp_task_wdt_init(WDT_SECONDS, true);
#endif
  esp_task_wdt_add(nullptr);  // aktuelle Task (Arduino-loopTask)
}

static void logResetReason() {
  esp_reset_reason_t r = esp_reset_reason();
  if (r == ESP_RST_TASK_WDT || r == ESP_RST_INT_WDT || r == ESP_RST_WDT)
    logMessage("Neustart durch Watchdog (Hauptschleife h\xC3\xA4ngte)", LOG_ERROR);
  else if (r == ESP_RST_PANIC)
    logMessage("Neustart nach Absturz (Panic)", LOG_ERROR);
  else if (r == ESP_RST_BROWNOUT)
    logMessage("Neustart wegen Unterspannung (Brownout)", LOG_ERROR);
}

void setup() {
  Serial.begin(115200);
  loadConfig();
  if (config.dePin >= 0) {
    pinMode(config.dePin, OUTPUT);
    digitalWrite(config.dePin, LOW);  // Sender aus, nur im Master-Betrieb beim Senden an
  }
  Serial1.setRxBufferSize(2048);
  // Sniffer: kein TX-Pin. Master: TX-Pin nur, wenn einer eingestellt ist.
  Serial1.begin(config.baud, SERIAL_8N1, config.rxPin, config.master ? config.txPin : -1);
  delay(1500);
  Serial.printf("\nSMA-ESP %s (%s): %lu Baud 8N1, RX=GPIO%d, TX=GPIO%d, DE=GPIO%d\n", FW_VERSION,
                config.master ? "Master" : "Sniffer", (unsigned long)config.baud, config.rxPin,
                config.master ? config.txPin : -1, config.dePin);
  networkBegin();
  masterBegin();
  mqttBegin();
  updateBegin();
  webBegin();
  logResetReason();
  watchdogBegin();
}

void loop() {
  esp_task_wdt_reset();
  sniff();
  networkLoop();
  masterLoop();
  mqttLoop();
  updateLoop();
  webLoop();
  delay(1);
}
