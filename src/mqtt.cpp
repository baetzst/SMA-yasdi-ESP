// SPDX-License-Identifier: LGPL-2.1-or-later
// MQTT-Ausgabe: je Wert ein retained Thema (gut fuer ioBroker), optional ein JSON-Thema je Geraet
// und Home-Assistant-Discovery. Die Werte liefert master.cpp.
#include <PubSubClient.h>
#include <WiFi.h>
#include <time.h>
#include "master.h"
#include "state.h"

static WiFiClient net;
static PubSubClient mqtt(net);
static uint32_t nextTry = 0;
static bool wasConnected = false;
static String lastError = "nicht verbunden";

static String jsonEsc(const String &in) {
  String o;
  for (size_t i = 0; i < in.length(); i++) {
    char c = in[i];
    if (c == '"' || c == '\\') o += '\\';
    if ((uint8_t)c >= 0x20) o += c;
  }
  return o;
}

static bool enabled() { return config.master && config.mqttHost.length(); }

void mqttBegin() {
  if (!enabled()) return;
  mqtt.setServer(config.mqttHost.c_str(), config.mqttPort);
  mqtt.setBufferSize(1536);
  mqtt.setKeepAlive(30);
}

String mqttState() {
  if (!config.master) return "aus (Sniffer)";
  if (!config.mqttHost.length()) return "nicht eingerichtet";
  if (mqtt.connected()) return "verbunden mit " + config.mqttHost + ":" + config.mqttPort;
  return lastError;
}

static String base(const Device &d) { return config.mqttPrefix + "/" + String(d.serial); }

static bool connectBroker() {
  String id = "sma-esp-" + String((uint32_t)(ESP.getEfuseMac() >> 16), HEX);
  String will = config.mqttPrefix + "/status";
  bool ok = config.mqttUser.length()
                ? mqtt.connect(id.c_str(), config.mqttUser.c_str(), config.mqttPass.c_str(), will.c_str(), 1, true, "offline")
                : mqtt.connect(id.c_str(), nullptr, nullptr, will.c_str(), 1, true, "offline");
  if (!ok) {
    lastError = "Fehler " + String(mqtt.state()) + " bei " + config.mqttHost;
    return false;
  }
  mqtt.publish(will.c_str(), "online", true);
  for (Device &d : devices) {  // alles neu senden
    d.pubDisc = true;
    d.pubStatus = true;
    d.pubValues = d.vals.size() > 0;
  }
  logMessage("MQTT: verbunden mit " + config.mqttHost);
  return true;
}

static void publishDiscovery(Device &d) {
  if (!config.discovery || !d.dt) return;
  String sn = String(d.serial);
  String dev = "\"dev\":{\"ids\":[\"sma_" + sn + "\"],\"name\":\"SMA " + jsonEsc(d.type) + " " + sn +
               "\",\"mf\":\"SMA\",\"mdl\":\"" + jsonEsc(d.type) + "\"}";
  String avty = ",\"avty\":[{\"t\":\"" + config.mqttPrefix + "/status\"},{\"t\":\"" + base(d) +
                "/status\"}],\"avty_mode\":\"all\"";
  for (const SpotChan &c : d.dt->spots) {
    if (!c.publish) continue;
    char slug[40];
    slugify(c.name, slug, sizeof(slug));
    OutUnit u = outUnit(c.unit);
    double g = (c.kind == CH_ANALOG || c.kind == CH_COUNTER) ? fabs((double)c.gain) * u.scale : 1;
    String p = "{\"name\":\"" + jsonEsc(c.name) + "\",\"uniq_id\":\"sma_" + sn + "_" + slug + "\",\"stat_t\":\"" +
               base(d) + "/" + slug + "\"" + avty;
    if (u.unit[0]) p += String(",\"unit_of_meas\":\"") + u.unit + "\"";
    if (u.deviceClass[0]) p += String(",\"dev_cla\":\"") + u.deviceClass + "\"";
    if (u.stateClass[0]) p += String(",\"stat_cla\":\"") + u.stateClass + "\"";
    if (c.kind == CH_ANALOG || c.kind == CH_COUNTER) p += ",\"sug_dsp_prc\":" + String(decimalsFor(g));
    p += "," + dev + "}";
    String topic = config.discPrefix + "/sensor/sma_" + sn + "/" + slug + "/config";
    mqtt.publish(topic.c_str(), p.c_str(), true);
  }
}

static void publishValues(Device &d) {
  if (!d.dt || d.vals.size() != d.dt->spots.size()) return;
  String json;
  if (config.jsonTopic) json = "{\"sn\":" + String(d.serial) + ",\"type\":\"" + jsonEsc(d.type) + "\",\"time\":" + String((uint32_t)time(nullptr)) + ",\"values\":{";
  bool first = true;
  for (size_t i = 0; i < d.vals.size(); i++) {
    const SpotChan &c = d.dt->spots[i];
    if (!c.publish) continue;
    char buf[24], slug[40];
    formatSpot(c, d.vals[i], buf, sizeof(buf));
    slugify(c.name, slug, sizeof(slug));
    String topic = base(d) + "/" + slug;
    mqtt.publish(topic.c_str(), buf, true);
    if (config.jsonTopic) {
      if (!first) json += ',';
      json += String("\"") + jsonEsc(c.name) + "\":" + buf;
    }
    first = false;
  }
  if (config.jsonTopic) {
    json += "}}";
    String topic = base(d) + "/state";
    mqtt.publish(topic.c_str(), json.c_str(), true);
  }
}

void mqttLoop() {
  if (!enabled()) return;
  uint32_t now = millis();
  if (!mqtt.connected()) {
    if (wasConnected) {
      wasConnected = false;
      lastError = "Verbindung verloren";
    }
    if (!networkOnline() || (int32_t)(now - nextTry) < 0) return;
    nextTry = now + 10000;
    if (connectBroker()) wasConnected = true;
    return;
  }
  mqtt.loop();
  // je Durchlauf ein Geraet bedienen, damit der Master nicht ausgebremst wird
  for (Device &d : devices) {
    if (d.pubStatus) {
      d.pubStatus = false;
      String t = base(d) + "/status";
      mqtt.publish(t.c_str(), d.online ? "online" : "offline", true);
      return;
    }
    if (d.pubDisc && d.dt && d.dt->ready) {
      d.pubDisc = false;
      publishDiscovery(d);
      return;
    }
    if (d.pubValues) {
      d.pubValues = false;
      publishValues(d);
      return;
    }
  }
}
