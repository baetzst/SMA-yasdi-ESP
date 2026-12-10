// SPDX-License-Identifier: LGPL-2.1-or-later
// RS485-Sniffer: hoert nur mit und gibt den Busverkehr als Hex aus.
// Der Sendetreiber bleibt aus (DE/RE = LOW), ein TX-Pin wird nicht belegt.
#include <Arduino.h>
#include "smanet.h"

#ifndef SMA_BAUD
#define SMA_BAUD 1200
#endif

static SmaNetDecoder decoder;
static uint32_t lastByteMs = 0;
static size_t column = 0;
static uint32_t rawBytes = 0, frames = 0, lastStatusMs = 0;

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

static void printFrame(const uint8_t *f, size_t n) {
  // FF 03 | Protokoll (BE) | Quelle (LE) | Ziel (LE) | Ctrl | Paketzaehler | Cmd
  if (n < 11) return;
  Serial.printf("\n  -> prot=%02X%02X src=%u dst=%u ctrl=%02X cnt=%u cmd=%u %s len=%u\n",
                f[2], f[3], f[4] | (f[5] << 8), f[6] | (f[7] << 8), f[8], f[9],
                f[10], cmdName(f[10]), (unsigned)(n - 11));
  column = 0;
}

void setup() {
  pinMode(RS485_DE_PIN, OUTPUT);
  digitalWrite(RS485_DE_PIN, LOW);
  Serial.begin(115200);
  Serial1.setRxBufferSize(1024);
  Serial1.begin(SMA_BAUD, SERIAL_8N1, RS485_RX_PIN, -1);
  delay(1500);
  Serial.printf("\nSMA-Sniffer: %d Baud 8N1, RX=GPIO%d, DE=GPIO%d (LOW)\n",
                SMA_BAUD, RS485_RX_PIN, RS485_DE_PIN);
}

void loop() {
  while (Serial1.available()) {
    uint8_t byte = Serial1.read();
    uint32_t now = millis();
    // neue Zeile mit Zeitstempel nach 100 ms Pause oder 32 Bytes
    if (column == 0 || now - lastByteMs > 100 || column >= 32) {
      Serial.printf("\n[%9lu]", (unsigned long)now);
      column = 0;
    }
    lastByteMs = now;
    Serial.printf(" %02X", byte);
    column++;
    rawBytes++;
    size_t frameLen = 0;
    if (decoder.push(byte, frameLen)) {
      frames++;
      printFrame(decoder.buf, frameLen);
    }
  }
  if (millis() - lastStatusMs > 60000) {
    lastStatusMs = millis();
    Serial.printf("\n# Status: %lu Bytes, %lu gueltige Rahmen\n",
                  (unsigned long)rawBytes, (unsigned long)frames);
    column = 0;
  }
}
