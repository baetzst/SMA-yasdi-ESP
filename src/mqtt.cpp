// SPDX-License-Identifier: LGPL-2.1-or-later
// MQTT-Ausgabe: je Wert ein retained Thema (gut fuer ioBroker) und Home-Assistant-Discovery.
// Dazu der Firmware-Stand (installiert, neueste, Update verfuegbar). Die Werte liefert master.cpp.
#include <PubSubClient.h>
#include <NetworkClientSecure.h>
#include <WiFi.h>
#include <time.h>
#include "master.h"
#include "state.h"

static WiFiClient net;
static NetworkClientSecure secNet;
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

static bool enabled() { return config.mqttHost.length() > 0; }

void mqttBegin() {
  if (!enabled()) return;
  if (config.mqttTls) {
    if (config.mqttCa.length())
      secNet.setCACert(config.mqttCa.c_str());
    else
      secNet.setInsecure();  // verschluesselt, aber ohne Pruefung des Servers
    secNet.setTimeout(8);
    mqtt.setClient(secNet);
  }
  mqtt.setServer(config.mqttHost.c_str(), config.mqttPort);
  mqtt.setBufferSize(1536);
  mqtt.setKeepAlive(30);
}

String mqttState() {
  if (!config.mqttHost.length()) return "nicht eingerichtet";
  if (mqtt.connected()) return "verbunden mit " + config.mqttHost + ":" + config.mqttPort + (config.mqttTls ? " (TLS)" : "");
  return lastError;
}

static bool fwPending = false;
static bool plantPending = false, plantDisc = false, diagDisc = false;
static uint32_t nextDiag = 0;

static String base(const Device &d) { return config.mqttPrefix + "/" + String(publishSerial(d.serial)); }

static bool connectBroker() {
  String id = "sma-esp-" + String((uint32_t)(ESP.getEfuseMac() >> 16), HEX);
  String will = config.mqttPrefix + "/status";
  bool ok = config.mqttUser.length()
                ? mqtt.connect(id.c_str(), config.mqttUser.c_str(), config.mqttPass.c_str(), will.c_str(), 1, true, "offline")
                : mqtt.connect(id.c_str(), nullptr, nullptr, will.c_str(), 1, true, "offline");
  if (!ok) {
    lastError = "Fehler " + String(mqtt.state()) + " bei " + config.mqttHost;
    if (config.mqttTls && mqtt.state() == MQTT_CONNECT_FAILED) {
      char buf[100];
      int e = secNet.lastError(buf, sizeof(buf));
      if (e) lastError += String(" (TLS: ") + buf + ", " + e + ")";
    }
    logMessage("MQTT: " + lastError, LOG_WARN);
    return false;
  }
  mqtt.publish(will.c_str(), "online", true);
  for (Device &d : devices) {  // alles neu senden
    d.pubDisc = true;
    d.pubStatus = true;
    d.pubValues = d.vals.size() > 0;
  }
  fwPending = true;
  plantPending = plantDisc = diagDisc = true;
  nextDiag = millis();
  logMessage("MQTT: verbunden mit " + config.mqttHost);
  return true;
}

static const StatusBlob *blobFor(const DevType *t, size_t spot) {
  for (const StatusBlob &b : t->statusTexts)
    if (b.spot == spot) return &b;
  return nullptr;
}

static void publishDiscovery(Device &d) {
  if (!config.discovery || !d.dt) return;
  String sn = String(publishSerial(d.serial));
  String dev = "\"dev\":{\"ids\":[\"sma_" + sn + "\"],\"name\":\"SMA " + jsonEsc(d.type) + " " + sn +
               "\",\"mf\":\"SMA\",\"mdl\":\"" + jsonEsc(d.type) + "\"}";
  String avty = ",\"avty\":[{\"t\":\"" + config.mqttPrefix + "/status\"},{\"t\":\"" + base(d) +
                "/status\"}],\"avty_mode\":\"all\"";
  for (size_t si = 0; si < d.dt->spots.size(); si++) {
    const SpotChan &c = d.dt->spots[si];
    char slug[40];
    slugify(c.name, slug, sizeof(slug));
    String topic = config.discPrefix + "/sensor/sma_" + sn + "/" + slug + "/config";
    const StatusBlob *tb = blobFor(d.dt, si);
    String ttopic = config.discPrefix + "/sensor/sma_" + sn + "/" + slug + "_text/config";
    if (!spotWanted(c, config.level)) {  // Kanal ist (nicht mehr) gewaehlt: Entitaet in HA entfernen
      mqtt.publish(topic.c_str(), "", true);
      if (tb) mqtt.publish(ttopic.c_str(), "", true);
      continue;
    }
    OutUnit u = outUnit(c.unit);
    double g = (c.kind == CH_ANALOG || c.kind == CH_COUNTER) ? fabs((double)c.gain) * u.scale : 1;
    String p = "{\"name\":\"" + jsonEsc(c.name) + "\",\"uniq_id\":\"sma_" + sn + "_" + slug + "\",\"stat_t\":\"" +
               base(d) + "/" + slug + "\"" + avty;
    if (u.unit[0]) p += String(",\"unit_of_meas\":\"") + u.unit + "\"";
    if (u.deviceClass[0]) p += String(",\"dev_cla\":\"") + u.deviceClass + "\"";
    if (u.stateClass[0]) p += String(",\"stat_cla\":\"") + u.stateClass + "\"";
    if (c.kind == CH_ANALOG || c.kind == CH_COUNTER) p += ",\"sug_dsp_prc\":" + String(decimalsFor(g));
    if (c.lvl > 0 && !c.eTag) p += ",\"ent_cat\":\"diagnostic\"";  // Werte der hoeheren Ebenen: Diagnose
    p += "," + dev + "}";
    mqtt.publish(topic.c_str(), p.c_str(), true);
    if (tb) {  // Statuskanal: zusaetzlich der Klartext
      String t = "{\"name\":\"" + jsonEsc(c.name) + " Text\",\"uniq_id\":\"sma_" + sn + "_" + slug + "_text\",\"stat_t\":\"" +
                 base(d) + "/" + slug + "_text\"" + avty;
      if (c.lvl > 0) t += ",\"ent_cat\":\"diagnostic\"";
      t += "," + dev + "}";
      mqtt.publish(ttopic.c_str(), t.c_str(), true);
    }
  }
  // Diagnose je Geraet: Zahl der Abfragen und der Abfragen ohne Antwort
  const char *dk[2] = {"diag_polls", "diag_timeouts"};
  const char *dn[2] = {"Abfragen", "Timeouts"};
  for (int k = 0; k < 2; k++) {
    String p = String("{\"name\":\"") + dn[k] + "\",\"uniq_id\":\"sma_" + sn + "_" + dk[k] + "\",\"stat_t\":\"" + base(d) + "/" +
               dk[k] + "\"" + avty + ",\"stat_cla\":\"total_increasing\",\"ent_cat\":\"diagnostic\"," + dev + "}";
    mqtt.publish((config.discPrefix + "/sensor/sma_" + sn + "/" + dk[k] + "/config").c_str(), p.c_str(), true);
  }
}

static void publishValues(Device &d) {
  if (!d.dt || d.vals.size() != d.dt->spots.size()) return;
  for (size_t i = 0; i < d.vals.size(); i++) {
    const SpotChan &c = d.dt->spots[i];
    if (!spotWanted(c, config.level)) continue;
    char buf[24], slug[40];
    formatSpot(c, d.vals[i], buf, sizeof(buf));
    slugify(c.name, slug, sizeof(slug));
    String topic = base(d) + "/" + slug;
    mqtt.publish(topic.c_str(), buf, true);
    if (c.kind == CH_STATUS) {
      const StatusBlob *tb = blobFor(d.dt, i);
      if (tb) {
        std::string txt;
        if (!statusTextAt(tb->text, (unsigned)d.vals[i], txt)) txt = "unbekannt (" + std::to_string((unsigned)d.vals[i]) + ")";
        mqtt.publish((topic + "_text").c_str(), txt.c_str(), true);
      }
    }
  }
  mqtt.publish((base(d) + "/diag_polls").c_str(), String(d.polls).c_str(), true);
  mqtt.publish((base(d) + "/diag_timeouts").c_str(), String(d.timeouts).c_str(), true);
}

// ---------------------------------------------------------------- Anlage (Summen ueber alle Geraete)
static int findSpot(const DevType *t, const char *name, uint8_t kind) {
  for (size_t i = 0; i < t->spots.size(); i++)
    if (t->spots[i].kind == kind && !strcmp(t->spots[i].name, name)) return (int)i;
  return -1;
}

static void publishPlantDiscovery() {
  if (!config.discovery) return;
  String dev = "\"dev\":{\"ids\":[\"sma_anlage\"],\"name\":\"SMA Anlage\",\"mf\":\"SMA\"}";
  String avty = ",\"avty_t\":\"" + config.mqttPrefix + "/status\"";
  String pre = config.mqttPrefix + "/anlage/";
  String p = "{\"name\":\"Gesamtleistung\",\"uniq_id\":\"sma_anlage_pac\",\"stat_t\":\"" + pre + "pac\"" + avty +
             ",\"unit_of_meas\":\"W\",\"dev_cla\":\"power\",\"stat_cla\":\"measurement\"," + dev + "}";
  mqtt.publish((config.discPrefix + "/sensor/sma_anlage/pac/config").c_str(), p.c_str(), true);
  p = "{\"name\":\"Gesamtertrag\",\"uniq_id\":\"sma_anlage_e_total\",\"stat_t\":\"" + pre + "e_total\"" + avty +
      ",\"unit_of_meas\":\"kWh\",\"dev_cla\":\"energy\",\"stat_cla\":\"total_increasing\",\"sug_dsp_prc\":1," + dev + "}";
  mqtt.publish((config.discPrefix + "/sensor/sma_anlage/e_total/config").c_str(), p.c_str(), true);
}

static void publishPlant() {
  double pac = 0, etot = 0;
  bool havePac = false, haveEtot = false, etotOk = true;
  for (const Device &d : devices) {
    if (!d.dt || !d.dt->ready) {
      etotOk = false;
      continue;
    }
    int ip = findSpot(d.dt, "Pac", CH_ANALOG), ie = findSpot(d.dt, "E-Total", CH_COUNTER);
    bool have = d.vals.size() == d.dt->spots.size();
    if (ip >= 0) {
      havePac = true;
      if (d.online && have) pac += d.vals[ip] * outUnit(d.dt->spots[ip].unit).scale;
    }
    if (ie >= 0) {
      OutUnit u = outUnit(d.dt->spots[ie].unit);
      bool kwh = !strcmp(u.unit, "kWh"), wh = !strcmp(u.unit, "Wh");
      if (have && (kwh || wh)) {
        haveEtot = true;
        etot += d.vals[ie] * u.scale * (wh ? 0.001 : 1);
      } else {
        etotOk = false;  // Geraet ohne Wert: Summe waere zu klein, nicht senden
      }
    }
  }
  String pre = config.mqttPrefix + "/anlage/";
  char buf[24];
  if (havePac) {
    snprintf(buf, sizeof(buf), "%.0f", pac);
    mqtt.publish((pre + "pac").c_str(), buf, true);
  }
  if (haveEtot && etotOk) {
    snprintf(buf, sizeof(buf), "%.3f", etot);
    mqtt.publish((pre + "e_total").c_str(), buf, true);
  }
}

// ---------------------------------------------------------------- Diagnose des Gateways
static String espId();

static void publishDiagDiscovery() {
  if (!config.discovery) return;
  String id = "sma_esp_" + espId();
  String dev = "\"dev\":{\"ids\":[\"" + id + "\"],\"name\":\"SMA-ESP\",\"mf\":\"baetzst\",\"mdl\":\"" BOARD_NAME "\",\"sw\":\"" FW_VERSION "\"}";
  struct E { const char *key, *name, *unit, *cla, *scla; } es[] = {
      {"uptime", "Laufzeit", "s", "duration", "measurement"},
      {"rssi", "WLAN-Signal", "dBm", "signal_strength", "measurement"},
      {"heap", "Freier Speicher", "B", "data_size", "measurement"},
      {"minheap", "Kleinster freier Speicher", "B", "data_size", "measurement"},
      {"frames", "G\xC3\xBCltige Frames", "", "", "total_increasing"},
      {"bad_frames", "Fehlerhafte Frames", "", "", "total_increasing"},
  };
  for (const E &e : es) {
    String p = String("{\"name\":\"") + e.name + "\",\"uniq_id\":\"" + id + "_" + e.key + "\",\"stat_t\":\"" + config.mqttPrefix +
               "/gateway/" + e.key + "\",\"avty_t\":\"" + config.mqttPrefix + "/status\",\"ent_cat\":\"diagnostic\",\"stat_cla\":\"" +
               e.scla + "\"";
    if (e.unit[0]) p += String(",\"unit_of_meas\":\"") + e.unit + "\"";
    if (e.cla[0]) p += String(",\"dev_cla\":\"") + e.cla + "\"";
    p += "," + dev + "}";
    mqtt.publish((config.discPrefix + "/sensor/" + id + "/" + e.key + "/config").c_str(), p.c_str(), true);
  }
}

static void publishDiag() {
  String pre = config.mqttPrefix + "/gateway/";
  mqtt.publish((pre + "uptime").c_str(), String((uint32_t)(millis() / 1000)).c_str(), true);
  if (WiFi.status() == WL_CONNECTED) mqtt.publish((pre + "rssi").c_str(), String(WiFi.RSSI()).c_str(), true);
  mqtt.publish((pre + "heap").c_str(), String(ESP.getFreeHeap()).c_str(), true);
  mqtt.publish((pre + "minheap").c_str(), String(ESP.getMinFreeHeap()).c_str(), true);
  mqtt.publish((pre + "frames").c_str(), String(frames).c_str(), true);
  mqtt.publish((pre + "bad_frames").c_str(), String(badFrames()).c_str(), true);
}

// ---------------------------------------------------------------- Firmware-Stand
static String espId() { return String((uint32_t)(ESP.getEfuseMac() >> 16), HEX); }

static void publishFirmware() {
  String latest = updateChecked() ? updateLatest() : String(FW_VERSION);
  String pre = config.mqttPrefix + "/firmware";
  mqtt.publish((pre + "/installed").c_str(), FW_VERSION, true);
  mqtt.publish((pre + "/latest").c_str(), latest.c_str(), true);
  if (updateChecked()) mqtt.publish((pre + "/status").c_str(), updateAvailable() ? "update verf\xC3\xBC" "gbar" : "aktuell", true);
  String st = "{\"installed_version\":\"" + jsonEsc(FW_VERSION) + "\",\"latest_version\":\"" + jsonEsc(latest) +
              "\",\"release_url\":\"" + jsonEsc(updateReleaseUrl()) + "\"}";
  mqtt.publish((pre + "/state").c_str(), st.c_str(), true);
  if (config.discovery) {
    String id = "sma_esp_" + espId();
    String p = "{\"name\":\"Firmware\",\"uniq_id\":\"" + id + "_fw\",\"stat_t\":\"" + pre + "/state\",\"avty_t\":\"" +
               config.mqttPrefix + "/status\",\"dev_cla\":\"firmware\",\"dev\":{\"ids\":[\"" + id +
               "\"],\"name\":\"SMA-ESP\",\"mf\":\"baetzst\",\"mdl\":\"" BOARD_NAME "\",\"sw\":\"" FW_VERSION "\"}}";
    mqtt.publish((config.discPrefix + "/update/" + id + "/config").c_str(), p.c_str(), true);
  }
}

void mqttLoop() {
  if (!enabled()) return;
  uint32_t now = millis();
  if (config.mqttTls && updateBusy()) {
    // TLS fuer den GitHub-Zugriff braucht den Speicher: MQTT-Verbindung solange schliessen
    if (mqtt.connected()) {
      mqtt.disconnect();
      secNet.stop();
      wasConnected = false;
      lastError = "pausiert (Firmware-Update)";
    }
    nextTry = now + 5000;
    return;
  }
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
  if (updateTakeChanged()) fwPending = true;
  if (fwPending) {
    fwPending = false;
    publishFirmware();
    return;
  }
  if (plantDisc) {
    plantDisc = false;
    publishPlantDiscovery();
    return;
  }
  if (diagDisc) {
    diagDisc = false;
    publishDiagDiscovery();
    return;
  }
  if (plantPending) {
    plantPending = false;
    publishPlant();
    return;
  }
  if ((int32_t)(now - nextDiag) >= 0) {
    nextDiag = now + 60000;
    publishDiag();
    return;
  }
  // je Durchlauf ein Geraet bedienen, damit der Master nicht ausgebremst wird
  for (Device &d : devices) {
    if (d.pubStatus) {
      d.pubStatus = false;
      String t = base(d) + "/status";
      mqtt.publish(t.c_str(), d.online ? "online" : "offline", true);
      plantPending = true;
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
      plantPending = true;
      return;
    }
  }
}
