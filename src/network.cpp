// SPDX-License-Identifier: LGPL-2.1-or-later
// WLAN (und beim WT32-ETH01 LAN). Ohne Verbindung wird ein eigener Access Point geoeffnet.
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <WiFi.h>
#ifdef USE_ETH
#include <ETH.h>
#endif
#include "state.h"

static const IPAddress AP_IP(192, 168, 4, 1);
static DNSServer dns;  // Captive Portal: alle Namen zeigen auf den ESP

static bool apActive = false;
static uint32_t offlineSince = 0;
static String apName;

// WLAN-Ereignisse kommen aus einem anderen Task, ausgegeben wird in networkLoop()
static volatile uint8_t pendingReason = 0;
static volatile bool pendingIp = false;
static String wifiError;

static void onWifiEvent(arduino_event_id_t event, arduino_event_info_t info) {
  if (event == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    uint8_t reason = info.wifi_sta_disconnected.reason;
    if (reason != WIFI_REASON_ASSOC_LEAVE) pendingReason = reason;  // nicht selbst getrennt
  } else if (event == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
    pendingIp = true;
  }
}

static void reportWifi() {
  static uint8_t lastReason = 0;
  static uint32_t lastReport = 0;
  if (pendingIp) {
    pendingIp = false;
    pendingReason = 0;
    lastReason = 0;
    wifiError = "";
    logMessage("WLAN verbunden, IP " + WiFi.localIP().toString());
  }
  uint8_t reason = pendingReason;
  if (!reason) return;
  pendingReason = 0;
  // gleiche Ursache hoechstens alle 10 s melden
  if (reason == lastReason && millis() - lastReport < 10000) return;
  lastReason = reason;
  lastReport = millis();
  wifiError = String(WiFi.disconnectReasonName((wifi_err_reason_t)reason)) + " (" + reason + ")";
  if (reason == WIFI_REASON_NO_AP_FOUND) wifiError += ": Netz nicht gefunden";
  else if (reason == WIFI_REASON_AUTH_FAIL || reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT ||
           reason == WIFI_REASON_HANDSHAKE_TIMEOUT)
    wifiError += ": Passwort pruefen";
  logMessage("WLAN-Fehler " + wifiError, LOG_ERROR);
}

// bei mehreren Zugangspunkten (Mesh, Repeater) alle Kanaele pruefen und den staerksten nehmen
static void connectWifi() {
  logMessage("WLAN: verbinde mit \"" + config.ssid + "\" (Passwort: " +
             String(config.wifiPass.length()) + " Zeichen)", LOG_DEBUG);
  WiFi.begin(config.ssid.c_str(), config.wifiPass.c_str());
}

static bool ethUp() {
#ifdef USE_ETH
  return ETH.linkUp() && (uint32_t)ETH.localIP() != 0;
#else
  return false;
#endif
}

static bool ethCable() {
#ifdef USE_ETH
  return ETH.linkUp();
#else
  return false;
#endif
}

static String ethIp() {
#ifdef USE_ETH
  return ETH.localIP().toString();
#else
  return String();
#endif
}

static void startAp() {
  // Dauernde Verbindungsversuche wechseln den Funkkanal und stoeren den Access Point
  WiFi.setAutoReconnect(false);
  if (config.ssid.length()) WiFi.disconnect(false);
  WiFi.mode(config.ssid.length() ? WIFI_AP_STA : WIFI_AP);
  WiFi.softAPConfig(AP_IP, AP_IP, IPAddress(255, 255, 255, 0));
  apActive = WiFi.softAP(apName.c_str());  // offen, nur zum Einrichten
  if (apActive) dns.start(53, "*", AP_IP);
  Serial.printf("\nAccess Point %s (offen), http://%s\n", apName.c_str(), AP_IP.toString().c_str());
}

void networkBegin() {
  char name[20];
  snprintf(name, sizeof(name), "SMA-ESP-%04X", (unsigned)(ESP.getEfuseMac() >> 32) & 0xFFFF);
  apName = name;
  // TCP/IP-Stack starten, bevor der Webserver einen Socket oeffnet (sonst Absturz)
  Network.begin();
  WiFi.onEvent(onWifiEvent);
#ifdef USE_ETH
  // WT32-ETH01: LAN8720, Adresse 1, Takt-Enable an GPIO16
  ETH.begin(ETH_PHY_LAN8720, 1, 23, 18, 16, ETH_CLOCK_GPIO0_IN);
#endif
  if (config.ssid.length()) {
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.setHostname("sma-esp");
    WiFi.setAutoReconnect(true);
    WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
    WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
    connectWifi();
  } else {
    logMessage("WLAN: kein Netz eingetragen", LOG_WARN);
#ifndef USE_ETH
    startAp();  // nichts konfiguriert: sofort
#endif
  }
  offlineSince = millis();
}

static void stopAp() {
  dns.stop();
  WiFi.softAPdisconnect(true);
  apActive = false;
  WiFi.setAutoReconnect(true);
}

// AP immer dann, wenn kein WLAN verbunden ist und (beim WT32-ETH01) kein LAN-Kabel steckt
void networkLoop() {
  static uint32_t lastCheck = 0, lastRetry = 0;
  static bool mdnsStarted = false;
  if (apActive) dns.processNextRequest();
  reportWifi();
  if (millis() - lastCheck < 1000) return;
  lastCheck = millis();

  bool wifiUp = WiFi.status() == WL_CONNECTED;
  if (wifiUp || ethCable()) {
    offlineSince = millis();
    if (apActive) stopAp();
    if (!mdnsStarted && (wifiUp || ethUp()) && MDNS.begin("sma-esp")) {
      MDNS.addService("http", "tcp", 80);
      mdnsStarted = true;
      Serial.printf("\n%s\n", networkStatus().c_str());
    }
    return;
  }
  // ohne WLAN-Daten kurz auf den LAN-Link warten, sonst 30 s auf das WLAN
  uint32_t wait = config.ssid.length() ? 30000 : 5000;
  if (!apActive) {
    if (millis() - offlineSince > wait) {
      startAp();
      lastRetry = millis();
    }
  } else if (config.ssid.length() && WiFi.softAPgetStationNum() == 0 &&
             millis() - lastRetry > 60000) {
    // solange niemand am AP haengt, ab und zu das WLAN erneut versuchen
    lastRetry = millis();
    connectWifi();
  }
}

bool networkApActive() { return apActive; }

String networkStatus() {
  if (ethUp()) return "LAN " + ethIp();
  if (WiFi.status() == WL_CONNECTED)
    return "WLAN " + WiFi.localIP().toString() + " (" + String(WiFi.RSSI()) + " dBm)";
  String error = wifiError.length() ? " (WLAN: " + wifiError + ")" : String();
  if (apActive) return "Access Point " + apName + error;
  return "nicht verbunden" + error;
}

bool networkOnline() { return WiFi.status() == WL_CONNECTED || ethUp(); }
