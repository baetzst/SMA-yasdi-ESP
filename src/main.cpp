// SPDX-License-Identifier: LGPL-2.1-or-later
// RS485-Sniffer: hoert nur mit, Ausgabe per USB und Weboberflaeche.
// Der Sendetreiber bleibt aus (DE/RE = LOW), ein TX-Pin wird nicht belegt.
#include <Arduino.h>
#include <Preferences.h>
#include "smanet.h"
#include "state.h"

Config config;
SnifferLog logBuffer;
bool capturePaused = false;
uint32_t rawBytes = 0, frames = 0;

static SmaNetDecoder decoder;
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
  prefs.end();
}

void saveConfig() {
  Preferences prefs;
  prefs.begin("sma", false);
  prefs.putString("ssid", config.ssid);
  prefs.putString("wifipass", config.wifiPass);
  prefs.putString("webpass", config.webPass);
  prefs.putUInt("baud", config.baud);
  prefs.end();
}

void resetConfig() {
  Preferences prefs;
  prefs.begin("sma", false);
  prefs.clear();
  prefs.end();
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
  } else {
    out += ' ';
    for (size_t i = 0; i < e.len; i++) out += (char)e.data[i];
  }
  out += '\n';
}

static void emit(uint32_t ms, SnifferLog::Type type, const uint8_t *data, uint8_t len) {
  static SnifferLog::Entry e;
  e.ms = ms;
  e.type = type;
  e.len = len;
  memcpy(e.data, data, len);
  String text;
  formatEntry(e, text);
  Serial.print(text);
  if (!capturePaused) logBuffer.add(ms, type, data, len);
}

void logMessage(const String &text) {
  size_t len = text.length() > 255 ? 255 : text.length();
  emit(millis(), SnifferLog::TEXT, (const uint8_t *)text.c_str(), len);
}

static void flushLine() {
  if (lineLen) emit(lineStartMs, SnifferLog::RAW, line, lineLen);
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
  char text[128];
  int len = snprintf(text, sizeof(text),
                     "-> prot=%02X%02X src=%u dst=%u ctrl=%02X cnt=%u cmd=%u %s len=%u",
                     f[2], f[3], f[4] | (f[5] << 8), f[6] | (f[7] << 8), f[8], f[9],
                     f[10], cmdName(f[10]), (unsigned)(n - 11));
  emit(millis(), SnifferLog::TEXT, (const uint8_t *)text, len);
}

static void sniff() {
  while (Serial1.available()) {
    uint8_t byte = Serial1.read();
    uint32_t now = millis();
    if (lineLen && now - lastByteMs > 100) flushLine();
    if (!lineLen) lineStartMs = now;
    lastByteMs = now;
    line[lineLen++] = byte;
    rawBytes++;
    size_t frameLen = 0;
    if (decoder.push(byte, frameLen)) {
      frames++;
      flushLine();
      emitFrame(decoder.buf, frameLen);
    } else if (lineLen == sizeof(line)) {
      flushLine();
    }
  }
  if (lineLen && millis() - lastByteMs > 100) flushLine();
}

void setup() {
  pinMode(RS485_DE_PIN, OUTPUT);
  digitalWrite(RS485_DE_PIN, LOW);
  Serial.begin(115200);
  loadConfig();
  Serial1.setRxBufferSize(2048);
  Serial1.begin(config.baud, SERIAL_8N1, RS485_RX_PIN, -1);
  delay(1500);
  Serial.printf("\nSMA-Sniffer %s: %lu Baud 8N1, RX=GPIO%d, DE=GPIO%d (LOW)\n", FW_VERSION,
                (unsigned long)config.baud, RS485_RX_PIN, RS485_DE_PIN);
  networkBegin();
  webBegin();
}

void loop() {
  sniff();
  networkLoop();
  webLoop();
  delay(1);
}
