// SPDX-License-Identifier: LGPL-2.1-or-later
// Firmware-Update von GitHub: sucht die neueste Version in den Releases und installiert sie auf
// Knopfdruck. Die Pruefung laeuft im Hintergrund (eigener Task), damit Bus und Weboberflaeche
// nicht warten. Die Verbindung ist verschluesselt, das Zertifikat wird geprueft.
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <HTTPUpdate.h>
#include <NetworkClientSecure.h>
#include <WiFi.h>
#include <time.h>
#include <vector>
#include "state.h"
#include "version.h"

// Kleine Antworten: bei wenig RAM bricht ein grosser TLS-Transfer ab (IncompleteInput).
// Mit Testversionen reicht das neueste Release, sonst das neueste stabile.
static const char *RELEASES_URL_BETA = "https://api.github.com/repos/baetzst/SMA-yasdi-ESP/releases?per_page=1";
static const char *RELEASES_URL_STABLE = "https://api.github.com/repos/baetzst/SMA-yasdi-ESP/releases/latest";
static const char *INDEX_URL = "https://raw.githubusercontent.com/baetzst/SMA-yasdi-ESP/updates/latest.json";
static const char *ASSET_NAME = "firmware-" BOARD_NAME ".bin";

enum { IDLE = 0, CHECKING = 1, INSTALLING = 2 };

static SemaphoreHandle_t mtx;
static volatile int state = IDLE;
static volatile int progress = 0;
static bool checked = false, available = false, changed = false;
static String latest, assetUrl, pageUrl, errorText;
static uint32_t nextAuto = 0;
static bool armed = false;

struct Lock {
  Lock() { xSemaphoreTake(mtx, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(mtx); }
};

static void waitForTime() {
  // ohne richtige Uhrzeit schlaegt die Zertifikatspruefung fehl
  for (int i = 0; i < 30 && time(nullptr) < 1700000000; i++) vTaskDelay(500 / portTICK_PERIOD_MS);
}

// Grund fuer einen gescheiterten Verbindungsaufbau moeglichst genau benennen
static String connectError(NetworkClientSecure &client, int code) {
  String why;
  IPAddress ip;
  char buf[100] = "";
  int tls = client.lastError(buf, sizeof(buf));
  if (time(nullptr) < 1700000000) why = "keine Uhrzeit (NTP nicht erreichbar), Zertifikatspr\xC3\xBC" "fung nicht m\xC3\xB6glich";
  else if (!WiFi.hostByName("api.github.com", ip)) why = "DNS-Aufl\xC3\xB6sung von api.github.com fehlgeschlagen";
  else if (tls == -141) why = "zu wenig Speicher f\xC3\xBCr TLS (" + String(ESP.getMaxAllocHeap()) + " B am St\xC3\xBC" "ck)";
  else if (tls) why = "TLS-Fehler " + String(tls) + (buf[0] ? String(" (") + buf + ")" : String(""));
  else if (ESP.getMaxAllocHeap() < 50000) why = "zu wenig freier Speicher (" + String(ESP.getMaxAllocHeap()) + " B am St\xC3\xBC" "ck)";
  else why = "TCP-Verbindung zu " + ip.toString() + ":443 abgelehnt oder blockiert";
  String msg = "GitHub nicht erreichbar: " + why + " [" + HTTPClient::errorToString(code) + "]";
  logMessage("Update: " + msg, LOG_ERROR);
  return msg;
}

// Rueckfall: Release-Liste der GitHub-API (gross, braucht viel Speicher)
static bool checkViaApi(String &err, String &bestTag, String &bestUrl, String &bestPage) {
  NetworkClientSecure client;
  client.useBuiltinCACertBundle();
  HTTPClient http;
  const char *releasesUrl = config.betaUpdates ? RELEASES_URL_BETA : RELEASES_URL_STABLE;
  http.setConnectTimeout(10000);
  http.setTimeout(10000);
  http.setUserAgent("SMA-ESP/" FW_VERSION);
  http.useHTTP10(true);  // keine Chunked-Antwort: der Strom kann direkt gefiltert gelesen werden
  bool ok = false;
  if (!http.begin(client, releasesUrl)) {
    err = "Verbindung nicht m\xC3\xB6glich";
  } else {
    http.addHeader("Accept", "application/vnd.github+json");
    int code = http.GET();
    if (code <= 0) {  // einmal wiederholen: TLS-Aufbau scheitert gelegentlich kurzzeitig (Speicher)
      http.end();
      client.stop();
      vTaskDelay(3000 / portTICK_PERIOD_MS);
      if (http.begin(client, releasesUrl)) {
        http.addHeader("Accept", "application/vnd.github+json");
        code = http.GET();
      }
    }
    if (code != 200) {
      err = code > 0 ? "GitHub antwortet mit HTTP " + String(code) : connectError(client, code);
    } else {
      JsonDocument filter;
      JsonVariant f = config.betaUpdates ? filter[0].to<JsonObject>() : filter.to<JsonObject>();
      f["tag_name"] = true;
      f["draft"] = true;
      f["prerelease"] = true;
      f["html_url"] = true;
      f["assets"][0]["name"] = true;
      f["assets"][0]["browser_download_url"] = true;
      JsonDocument doc;
      // Antwort selbst einlesen: Laenge und Dauer ins Log, dann aus dem Speicher auswerten
      int expect = http.getSize();
      std::vector<uint8_t> body;
      body.reserve(expect > 0 && expect < 60000 ? expect : 16384);
      WiFiClient *stream = http.getStreamPtr();
      uint32_t t0 = millis(), lastRx = millis();
      uint8_t buf[512];
      while (body.size() < 60000 && (expect < 0 || (int)body.size() < expect) && millis() - t0 < 30000) {
        int n = stream->available();
        if (n > 0) {
          n = stream->read(buf, n > (int)sizeof(buf) ? sizeof(buf) : n);
          if (n > 0) {
            body.insert(body.end(), buf, buf + n);
            lastRx = millis();
          }
        } else if (!stream->connected() || millis() - lastRx > 10000) {
          break;
        } else {
          vTaskDelay(20 / portTICK_PERIOD_MS);
        }
      }
      logMessage("Update: Antwort " + String((unsigned)body.size()) + " von " + String(expect) + " B in " +
                     String(millis() - t0) + " ms, frei " + String(ESP.getFreeHeap()) + " B",
                 LOG_DEBUG);
      DeserializationError je = deserializeJson(doc, body.data(), body.size(), DeserializationOption::Filter(filter));
      if (je) {
        err = String("Antwort von GitHub nicht lesbar (") + je.c_str() + ", " + (unsigned)body.size() + " von " + expect + " B)";
      } else {
        ok = true;
        Version best;
        auto consider = [&](JsonObject r) {
          if (r["draft"].as<bool>()) return;
          if (r["prerelease"].as<bool>() && !config.betaUpdates) return;
          Version v = parseVersion(r["tag_name"] | "");
          if (!v.valid) return;
          String url;
          for (JsonObject a : r["assets"].as<JsonArray>())
            if (String(a["name"] | "") == ASSET_NAME) url = a["browser_download_url"] | "";
          if (!url.length()) return;
          if (!best.valid || compareVersion(v, best) > 0) {
            best = v;
            bestTag = r["tag_name"] | "";
            bestUrl = url;
            bestPage = r["html_url"] | "";
          }
        };
        if (doc.is<JsonArray>()) {
          for (JsonObject r : doc.as<JsonArray>()) consider(r);
        } else {
          consider(doc.as<JsonObject>());
        }
      }
    }
    http.end();
  }
  return ok;
}

// Bevorzugt: kleine Versionsdatei aus dem Branch "updates", von der Release-Pipeline gepflegt:
// {"stable":{"tag":"v0.3.0","page":"..."},"beta":{"tag":"v0.3.0-beta25","page":"..."}}
// Die Download-Adresse ergibt sich aus dem Tag.
static bool checkViaIndex(String &err, String &bestTag, String &bestUrl, String &bestPage) {
  NetworkClientSecure client;
  client.useBuiltinCACertBundle();
  HTTPClient http;
  http.setConnectTimeout(10000);
  http.setTimeout(10000);
  http.setUserAgent("SMA-ESP/" FW_VERSION);
  if (!http.begin(client, INDEX_URL)) return false;
  int code = http.GET();
  if (code != 200) {
    err = code > 0 ? "Versionsdatei: HTTP " + String(code) : "Versionsdatei nicht erreichbar";
    http.end();
    return false;
  }
  String body = http.getString();
  http.end();
  if (body.length() > 2048) return false;
  JsonDocument doc;
  if (deserializeJson(doc, body)) {
    err = "Versionsdatei nicht lesbar";
    return false;
  }
  JsonObject o = doc[config.betaUpdates ? "beta" : "stable"];
  String tag = o["tag"] | "";
  if (!parseVersion(tag.startsWith("v") ? tag.c_str() + 1 : tag.c_str()).valid) {
    err = "Versionsdatei ohne g\xC3\xBCltige Version";
    return false;
  }
  bestTag = tag;
  bestPage = o["page"] | "";
  bestUrl = String("https://github.com/baetzst/SMA-yasdi-ESP/releases/download/") + tag + "/" + ASSET_NAME;
  return true;
}

static void doCheck() {
  waitForTime();
  logMessage("Update: Pr\xC3\xBC" "fung, frei " + String(ESP.getFreeHeap()) + " B, gr\xC3\xB6" "\xC3\x9F" "ter Block " + String(ESP.getMaxAllocHeap()) + " B", LOG_DEBUG);
  String err, bestTag, bestUrl, bestPage;
  bool ok = checkViaIndex(err, bestTag, bestUrl, bestPage);
  if (!ok) {
    logMessage("Update: Versionsdatei nicht verf\xC3\xBCgbar" + (err.length() ? " (" + err + ")" : String()) + ", nutze die GitHub-API", LOG_DEBUG);
    err = "";
    ok = checkViaApi(err, bestTag, bestUrl, bestPage);
  }
  Lock l;
  if (ok) {
    if (bestTag.startsWith("v")) bestTag.remove(0, 1);
    bool was = available;
    String wasLatest = latest;
    latest = bestTag;
    assetUrl = bestUrl;
    pageUrl = bestPage;
    available = bestUrl.length() && compareVersion(parseVersion(bestTag.c_str()), parseVersion(FW_VERSION)) > 0;
    errorText = bestUrl.length() ? "" : "Keine Version f\xC3\xBCr dieses Board gefunden";
    logMessage(String("Update: Pr\xC3\xBC" "fung ok, neueste Version ") + (bestTag.length() ? bestTag : String("-")) +
               (available ? " (Update verf\xC3\xBCgbar)" : ""));
    if (!checked || was != available || wasLatest != latest) changed = true;
    checked = true;
  } else {
    errorText = err;
    logMessage("Update: Pr\xC3\xBC" "fung fehlgeschlagen: " + err, LOG_WARN);
  }
  state = IDLE;
}

static void doInstall() {
  String url;
  {
    Lock l;
    url = assetUrl;
    progress = 0;
  }
  waitForTime();
  NetworkClientSecure client;
  client.useBuiltinCACertBundle();
  httpUpdate.rebootOnUpdate(false);
  httpUpdate.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
  httpUpdate.onProgress([](int cur, int total) { progress = total > 0 ? (int)((int64_t)cur * 100 / total) : 0; });
  logMessage("Update: lade " + url);
  t_httpUpdate_return ret = httpUpdate.update(client, url);
  if (ret == HTTP_UPDATE_OK) {
    logMessage("Update: fertig, Neustart");
    vTaskDelay(1500 / portTICK_PERIOD_MS);
    ESP.restart();
  }
  Lock l;
  errorText = "Update fehlgeschlagen: " + httpUpdate.getLastErrorString();
  state = IDLE;
}

static void task(void *arg) {
  if ((intptr_t)arg == INSTALLING) doInstall();
  else doCheck();
  vTaskDelete(nullptr);
}

static void start(int mode) {
  if (state != IDLE || !networkOnline()) return;
  state = mode;
  if (xTaskCreate(task, "update", 16384, (void *)(intptr_t)mode, 1, nullptr) != pdPASS) state = IDLE;
}

void updateBegin() {
  mtx = xSemaphoreCreateMutex();
  configTime(0, 0, "pool.ntp.org", "time.google.com");
}

void updateLoop() {
  if (!networkOnline()) {
    armed = false;
    return;
  }
  uint32_t now = millis();
  if (!armed) {  // eine Minute nach dem Netzstart zum ersten Mal pruefen, danach einmal am Tag
    armed = true;
    nextAuto = now + 60000;
  }
  if (state == IDLE && (int32_t)(now - nextAuto) >= 0) {
    nextAuto = now + 24UL * 3600 * 1000;
    start(CHECKING);
  }
}

void updateCheckNow() { start(CHECKING); }

void updateInstall() {
  bool ok;
  {
    Lock l;
    ok = available && assetUrl.length();
  }
  if (ok) start(INSTALLING);
}

bool updateBusy() {
  Lock l;
  return state != IDLE;
}
bool updateAvailable() {
  Lock l;
  return available;
}
bool updateChecked() {
  Lock l;
  return checked;
}
String updateLatest() {
  Lock l;
  return latest;
}
String updateReleaseUrl() {
  Lock l;
  return pageUrl;
}
bool updateTakeChanged() {
  Lock l;
  bool c = changed;
  changed = false;
  return c;
}

static String jsonStr(const String &in) {
  String o = "\"";
  for (size_t i = 0; i < in.length(); i++) {
    char c = in[i];
    if (c == '"' || c == '\\') o += '\\';
    if ((uint8_t)c >= 0x20) o += c;
  }
  return o + "\"";
}

String updateJson() {
  Lock l;
  String j = "{\"state\":" + String((int)state) + ",\"progress\":" + String((int)progress);
  j += ",\"installed\":" + jsonStr(FW_VERSION) + ",\"latest\":" + jsonStr(latest);
  j += String(",\"checked\":") + (checked ? "true" : "false") + ",\"available\":" + (available ? "true" : "false");
  j += ",\"error\":" + jsonStr(errorText) + ",\"page\":" + jsonStr(pageUrl);
  j += String(",\"beta\":") + (config.betaUpdates ? "true" : "false") + ",\"board\":" + jsonStr(BOARD_NAME) + "}";
  return j;
}
