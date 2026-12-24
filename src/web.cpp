// SPDX-License-Identifier: LGPL-2.1-or-later
// Weboberflaeche mit Reitern: Status, Einstellungen, Firmware, Log.
// Design wie bei logamatic-mqtt (github.com/baetzst/heat_can).
#include <ArduinoJson.h>
#include <Update.h>
#include <WebServer.h>
#include <WiFi.h>
#include "state.h"
#include "master.h"

static WebServer server(80);
static uint32_t restartAt = 0;
static bool updateAllowed = false;

static const char CSS[] PROGMEM =
  "body{background:#f8f9fa;color:#212529;font:16px/1.5 -apple-system,'Segoe UI',Roboto,Helvetica,Arial,sans-serif;margin:0}"
  ".wrap{max-width:600px;margin:0 auto;padding:0 12px 24px}.wrap.wide{max-width:1000px}"
  "nav{background:#007bff;border-radius:.25rem;margin:16px 0;padding:6px 12px;display:flex;flex-wrap:wrap;align-items:center}"
  "nav h1{color:#fff;font-size:1.25rem;font-weight:700;margin:0 14px 0 0}"
  "nav a{color:rgba(255,255,255,.7);text-decoration:none;padding:.5rem .6rem}"
  "nav a.on,nav a:hover{color:#fff}"
  ".card{background:#fff;border:1px solid rgba(0,0,0,.125);border-radius:.25rem;margin-bottom:16px}"
  ".card h6{margin:0;background:#6c757d;color:#fff;padding:.7rem 1.25rem;font-size:1rem;font-weight:500;border-radius:.2rem .2rem 0 0}"
  ".card .b{padding:1.25rem 1.25rem .25rem}"
  ".row{display:flex;flex-wrap:wrap;align-items:center;margin-bottom:1rem}"
  ".row>label{flex:0 0 33%;padding-right:12px;box-sizing:border-box}"
  ".row .v{flex:1 1 0;min-width:0}"
  "input,select{width:100%;box-sizing:border-box;height:calc(1.5em + .75rem + 2px);padding:.375rem .75rem;font:inherit;"
  "border:1px solid #ced4da;border-radius:.25rem;background:#fff}"
  "input:disabled{background:#e9ecef}input[type=checkbox],input[type=radio]{width:auto;height:auto;margin-right:.5rem}"
  ".btn{display:inline-block;padding:.375rem .75rem;font:inherit;color:#fff;background:#007bff;border:1px solid #007bff;"
  "border-radius:.25rem;cursor:pointer;margin:0 .5rem 1rem 0;text-decoration:none}"
  ".btn.g{background:#6c757d;border-color:#6c757d}.btn.x{background:#dc3545;border-color:#dc3545}"
  ".btn.w{display:block;width:100%;margin-right:0}.btn:disabled{opacity:.6}"
  ".alert{padding:.75rem 1.25rem;border-radius:.25rem;margin-bottom:1rem}"
  ".ok{background:#d4edda;color:#155724}.er{background:#f8d7da;color:#721c24}.wa{background:#fff3cd;color:#856404}"
  ".bar{position:relative;height:calc(1.5em + .75rem + 2px);background:#e9ecef;border:1px solid #ced4da;border-radius:.25rem;overflow:hidden}"
  ".bar i{display:block;height:100%;background:#007bff}"
  ".bar span{position:absolute;left:0;right:0;top:0;line-height:calc(1.5em + .75rem);text-align:center}"
  "pre{background:#111;color:#ddd;padding:.5rem;height:60vh;overflow:auto;font-size:.8rem;margin:0 0 1rem}"
  "small{color:#6c757d}"
  "@media(max-width:576px){.row>label{flex:0 0 100%;margin-bottom:.3rem}.row .v{flex:0 0 100%}}";

// ---------------------------------------------------------------- Bausteine
static String esc(const String &s) {
  String o;
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '&') o += "&amp;";
    else if (c == '<') o += "&lt;";
    else if (c == '>') o += "&gt;";
    else if (c == '"') o += "&quot;";
    else o += c;
  }
  return o;
}

static void navLink(String &p, const char *href, const char *text, const char *current) {
  p += String("<a href=\"") + href + "\"" + (strcmp(href, current) == 0 ? " class=\"on\"" : "") + ">" + text + "</a>";
}

static void head(String &p, const char *tab) {
  p += "<!DOCTYPE html><html lang=\"de\"><head><meta charset=\"utf-8\">"
       "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
       "<title>SMA-ESP</title><link rel=\"stylesheet\" href=\"/s.css?v=" FW_VERSION "\"></head><body>";
  p += strcmp(tab, "/log") == 0 ? "<div class=\"wrap wide\">" : "<div class=\"wrap\">";
  p += "<nav><h1>SMA-ESP</h1>";
  navLink(p, "/", "Status", tab);
  if (config.master) navLink(p, "/devices", "Ger\xC3\xA4te", tab);
  if (config.master) navLink(p, "/offsets", "Offset", tab);
  navLink(p, "/settings", "Einstellungen", tab);
  navLink(p, "/firmware", updateAvailable() ? "Firmware \xE2\x97\x8F" : "Firmware", tab);
  navLink(p, "/log", "Log", tab);
  p += "</nav>";
}

static void sendPage(String &p) {
  p += "</div></body></html>";
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "text/html; charset=utf-8", p);
}

static void cardOpen(String &p, const char *title) {
  p += String("<div class=\"card\"><h6>") + title + "</h6><div class=\"b\">";
}
static void cardClose(String &p) { p += "</div></div>"; }
static void rowOpen(String &p, const char *label) {
  p += String("<div class=\"row\"><label>") + label + "</label><div class=\"v\">";
}
static void rowClose(String &p) { p += "</div></div>"; }

static void rowRO(String &p, const char *label, const String &value, const char *id = "") {
  rowOpen(p, label);
  p += String("<input disabled id=\"") + id + "\" value=\"" + esc(value) + "\">";
  rowClose(p);
}

// Nach einem Neustart warten, bis das Geraet wieder antwortet
static void messagePage(const char *tab, const char *kind, const char *text) {
  String p;
  head(p, tab);
  p += String("<div class=\"alert ") + kind + "\">" + text + "</div>";
  p += "<script>setTimeout(function w(){fetch('/',{cache:'no-store'}).then(function(){location.href='/'})"
       ".catch(function(){setTimeout(w,2000)})},6000)</script>";
  sendPage(p);
}

// ---------------------------------------------------------------- Zugriff
static bool authorized() {
  if (!config.webPass.length() || server.authenticate("admin", config.webPass.c_str())) return true;
  server.requestAuthentication();
  return false;
}

// Aendernde Anfragen nicht von fremden Webseiten annehmen
static bool sameOrigin() {
  String origin = server.header("Origin");
  return !origin.length() || origin == "http://" + server.hostHeader();
}

static bool allowPost() {
  if (!authorized()) return false;
  if (sameOrigin()) return true;
  server.send(403, "text/plain", "fremder Ursprung");
  return false;
}

// ---------------------------------------------------------------- Status
static String resetReason() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON: return "Einschalten";
    case ESP_RST_SW: return "Software-Neustart";
    case ESP_RST_PANIC: return "Absturz (Exception/Panic)";
    case ESP_RST_INT_WDT: return "Absturz (Interrupt-Watchdog)";
    case ESP_RST_TASK_WDT: return "Absturz (Task-Watchdog)";
    case ESP_RST_WDT: return "Absturz (Watchdog)";
    case ESP_RST_BROWNOUT: return "Spannungseinbruch (Brownout)";
    case ESP_RST_DEEPSLEEP: return "Deep Sleep";
    case ESP_RST_EXT: return "Reset-Taste";
    default: return "unbekannt";
  }
}

static String uptime() {
  uint32_t s = millis() / 1000;
  char b[32];
  snprintf(b, sizeof(b), "%lud %luh %lum %lus", (unsigned long)(s / 86400),
           (unsigned long)(s / 3600 % 24), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
  return b;
}

static String jsonString(const String &in) {
  String out = "\"";
  for (size_t i = 0; i < in.length(); i++) {
    char c = in[i];
    if (c == '"' || c == '\\') out += '\\';
    if ((uint8_t)c >= 0x20) out += c;
  }
  return out + "\"";
}

static void handleStatusJson() {
  if (!authorized()) return;
  bool sta = WiFi.status() == WL_CONNECTED;
  int rssi = sta ? WiFi.RSSI() : 0;
  String json = "{\"up\":" + jsonString(uptime());
  json += ",\"heap\":" + jsonString(String(ESP.getFreeHeap()) + " B");
  json += ",\"minheap\":" + jsonString(String(ESP.getMinFreeHeap()) + " B");
  json += ",\"net\":" + jsonString(networkStatus());
  json += ",\"wifi\":" + jsonString(sta ? WiFi.SSID() : String("nicht verbunden"));
  json += ",\"sig\":" + String(sta ? constrain(2 * (rssi + 100), 0, 100) : 0);
  json += ",\"sigt\":" + jsonString(sta ? String(rssi) + " dBm" : String("-"));
  json += ",\"bytes\":" + jsonString(String(rawBytes));
  json += ",\"frames\":" + jsonString(String(frames));
  json += ",\"bad\":" + jsonString(String(badFrames()));
  json += ",\"master\":" + jsonString(masterState());
  json += ",\"mqtt\":" + jsonString(mqttState());
  if (config.master) {
    int on = 0;
    for (const Device &d : devices)
      if (d.online) on++;
    json += ",\"found\":" + jsonString(String((unsigned)devices.size()));
    json += ",\"online\":" + jsonString(String(on));
  }
  json += ",\"used\":" + String((unsigned)(logBuffer.used() * 100 / LOG_SIZE));
  json += ",\"level\":" + String(logLevel);
  json += String(",\"paused\":") + (capturePaused ? "true" : "false");
  json += String(",\"stop\":") + (logBuffer.stopWhenFull ? "true" : "false") + "}";
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", json);
}

static void handleStatusPage() {
  if (!authorized()) return;
  if (networkApActive() && !config.ssid.length()) {  // Ersteinrichtung
    server.sendHeader("Location", "/settings");
    server.send(302, "text/plain", "");
    return;
  }
  String p;
  head(p, "/");
  cardOpen(p, "Ger&auml;t");
  rowRO(p, "Version", FW_VERSION);
  rowRO(p, "Uptime", "", "up");
  rowRO(p, "Freier Speicher", "", "heap");
  rowRO(p, "Kleinster freier Speicher", "", "minheap");
  rowRO(p, "Letzter Neustart", resetReason());
  cardClose(p);
  cardOpen(p, "Netzwerk");
  rowRO(p, "Verbindung", "", "net");
  rowRO(p, "WLAN", "", "wifi");
  rowOpen(p, "Signal");
  p += "<div class=\"bar\"><i id=\"sig_i\" style=\"width:0\"></i><span id=\"sig_t\">-</span></div>";
  rowClose(p);
  cardClose(p);
  cardOpen(p, "RS485-Bus");
  rowRO(p, "Betriebsart", config.master ? "Master" : "Sniffer (nur mith&ouml;ren, sendet nichts)");
  rowRO(p, "Baudrate", String(config.baud) + " 8N1");
  rowRO(p, "Pins", "RX GPIO" + String(config.rxPin) + ", TX " + (config.master && config.txPin >= 0 ? "GPIO" + String(config.txPin) : String("-")) +
                       ", DE " + (config.dePin >= 0 ? "GPIO" + String(config.dePin) : String("-")));
  if (config.master) {
    rowRO(p, "Master", "", "master");
    rowRO(p, "MQTT", "", "mqtt");
    rowRO(p, "Ger&auml;te gefunden", "", "found");
    rowRO(p, "Ger&auml;te online", "", "online");
  }
  rowRO(p, "Empfangene Bytes", "", "bytes");
  rowRO(p, "G&uuml;ltige Frames", "", "frames");
  rowRO(p, "Fehlerhafte Frames", "", "bad");
  cardClose(p);
  p += "<script>function upd(){fetch('/status.json',{cache:'no-store'}).then(function(r){return r.json()})"
       ".then(function(d){for(var k in d){var e=document.getElementById(k);if(e)e.value=d[k]}"
       "document.getElementById('sig_i').style.width=d.sig+'%';document.getElementById('sig_t').textContent=d.sigt})"
       ".catch(function(){}).then(function(){setTimeout(upd,2000)})}upd();</script>";
  sendPage(p);
}

// ---------------------------------------------------------------- Geraete
static void handleDevices() {
  if (!authorized()) return;
  String p;
  head(p, "/devices");
  if (!config.master) {
    p += "<div class=\"alert wa\">Der ESP l&auml;uft als Sniffer und fragt keine Ger&auml;te ab. "
         "Die Betriebsart ist unter Einstellungen umschaltbar.</div>";
    sendPage(p);
    return;
  }
  p += "<div class=\"alert ok\" id=\"st\">&hellip;</div><div id=\"devs\"></div>"
       "<form method=\"post\" action=\"/rediscover\" style=\"display:inline\"><button class=\"btn g\">Ger&auml;te neu suchen</button></form>"
       "<form method=\"post\" action=\"/reloadlists\" style=\"display:inline\" onsubmit=\"return confirm('Kanallisten neu vom Ger&auml;t laden? Das dauert einige Minuten, in der Zeit gibt es keine Werte.')\">"
       "<button class=\"btn g\">Kanallisten neu laden</button></form>"
       "<form method=\"post\" action=\"/forgetdevices\" style=\"display:inline\" onsubmit=\"return confirm('Ger&auml;teliste leeren und neu suchen?')\">"
       "<button class=\"btn g\">Ger&auml;teliste leeren</button></form>";
  p += "<script>function esc(t){return String(t).replace(/[&<>\"]/g,function(c){return{'&':'&amp;','<':'&lt;','>':'&gt;','\"':'&quot;'}[c]})}"
       "function upd(){Promise.all([fetch('/status.json',{cache:'no-store'}).then(function(r){return r.json()}),"
       "fetch('/devices.json',{cache:'no-store'}).then(function(r){return r.json()})]).then(function(a){"
       "document.getElementById('st').textContent=a[0].master+' \u2013 MQTT: '+a[0].mqtt;var h='';"
       "a[1].forEach(function(d){h+='<div class=\"card\"><h6>'+esc(d.type)+' \u2013 Adresse '+d.addr+' \u2013 '+(d.online?'online':'offline')+'</h6><div class=\"b\">';"
       "if(d.age>=0)h+='<p><small>Seriennummer '+d.serial+', letzte Antwort vor '+d.age+' s</small></p>';"
       "h+='<p><a href=\"/params?d='+d.serial+'\">Parameter anzeigen</a></p>';"
       "d.vals.forEach(function(v){h+='<div class=\"row\"><label>'+esc(v.n)+'</label><div class=\"v\">'+esc(v.v)+' '+esc(v.u)+'</div></div>'});"
       "h+='</div></div>'});document.getElementById('devs').innerHTML=h||'<p>Noch keine Ger&auml;te gefunden.</p>'})"
       ".catch(function(){}).then(function(){setTimeout(upd,3000)})}upd();</script>";
  sendPage(p);
}

static void handleOffsets() {
  if (!authorized()) return;
  String p;
  head(p, "/offsets");
  std::vector<std::pair<uint32_t, String>> list;
  masterDevices(list);
  p += "<p><small>Die Werte eines Ger&auml;ts lassen sich &uuml;ber Offsets anpassen, z. B. nach einem Tausch. "
       "Optional kann ein Ger&auml;t unter einer anderen Seriennummer gemeldet werden. "
       "Ohne Haken ist der Offset aus und gel&ouml;scht.</small></p>";
  if (list.empty()) p += "<p>Noch keine Ger&auml;te gefunden.</p>";
  else {
    p += "<form method=\"post\" action=\"/offsets\">";
    for (auto &d : list) {
      uint32_t ps = publishSerial(d.first);
      std::vector<std::pair<String, String>> ch;
      masterOffsetChannels(d.first, ch);
      bool active = ps != d.first;
      for (auto &c : ch) active |= channelOffset(d.first, c.first.c_str()) != 0;
      p += String("<div class=\"card\"><h6><label><input type=\"checkbox\" name=\"a") + d.first + "\" value=\"1\"" +
           (active ? " checked" : "") + " onchange=\"document.getElementById('f" + d.first +
           "').style.display=this.checked?'':'none'\"> " + d.second + " " + String(d.first) + "</label></h6><div class=\"b\">" +
           "<div id=\"f" + d.first + "\"" + (active ? "" : " style=\"display:none\"") + ">";
      rowOpen(p, "Melden als");
      p += String("<input name=\"s") + d.first + "\" inputmode=\"numeric\" placeholder=\"" + d.first + "\" value=\"" +
           (ps != d.first ? String(ps) : String()) + "\">";
      rowClose(p);
      for (size_t i = 0; i < ch.size(); i++) {
        char buf[32] = "";
        double o = channelOffset(d.first, ch[i].first.c_str());
        if (o != 0) {  // bis zu 10 Nachkommastellen, ohne ueberfluessige Nullen
          snprintf(buf, sizeof(buf), "%.10f", o);
          char *e = buf + strlen(buf);
          while (e > buf && e[-1] == '0') *--e = 0;
          if (e > buf && e[-1] == '.') *--e = 0;
        }
        rowOpen(p, esc(ch[i].first).c_str());
        p += String("<input name=\"o") + d.first + "_" + i + "\" inputmode=\"text\" pattern=\"-?[0-9]*[.,]?[0-9]*\" placeholder=\"0\" value=\"" + buf + "\"> " + esc(ch[i].second);
        rowClose(p);
      }
      p += "</div>";
      cardClose(p);
    }
    p += "<button class=\"btn w\">Speichern</button></form>";
  }
  sendPage(p);
}

// Eintraege "key=...;" aus einer Liste uebernehmen, deren Schluessel mit der Seriennummer beginnt
static void keepOtherDevices(const String &old, const std::vector<std::pair<uint32_t, String>> &known, String &out) {
  int i = 0;
  while (i < (int)old.length()) {
    int e = old.indexOf(';', i);
    if (e < 0) e = old.length();
    String item = old.substring(i, e);
    uint32_t s = strtoul(item.c_str(), nullptr, 10);
    bool isKnown = false;
    for (auto &d : known) isKnown |= d.first == s;
    if (!isKnown && item.length()) out += (out.length() ? ";" : "") + item;
    i = e + 1;
  }
}

static void handleOffsetsSave() {
  if (!allowPost()) return;
  std::vector<std::pair<uint32_t, String>> list;
  masterDevices(list);
  String offs, smap;
  // Eintraege fuer derzeit unbekannte Geraete bleiben erhalten
  keepOtherDevices(config.energyOffsets, list, offs);
  keepOtherDevices(config.serialMap, list, smap);
  for (auto &d : list) {
    if (server.arg(String("a") + d.first) != "1") continue;  // Offset aus: Werte entfallen
    std::vector<std::pair<String, String>> ch;
    masterOffsetChannels(d.first, ch);
    for (size_t i = 0; i < ch.size(); i++) {
      String v = server.arg(String("o") + d.first + "_" + i);
      v.replace(',', '.');
      double x = v.toDouble();
      if (x == 0) continue;
      offs += (offs.length() ? ";" : "") + String(d.first) + "/" + ch[i].first + "=" + String(x, 10);
    }
    uint32_t ns = strtoul(server.arg(String("s") + d.first).c_str(), nullptr, 10);
    if (ns && ns != d.first) smap += (smap.length() ? ";" : "") + String(d.first) + "=" + String(ns);
  }
  bool serialChanged = smap != config.serialMap;
  config.energyOffsets = offs;
  config.serialMap = smap;
  saveConfig();
  if (serialChanged) masterRepublish();
  server.sendHeader("Location", "/offsets");
  server.send(303, "text/plain", "");
}

static void handleParams() {
  if (!authorized()) return;
  String p;
  head(p, "/devices");
  p += "<p><a href=\"/devices\">&larr; Ger&auml;te</a></p>"
       "<div class=\"card\"><h6 id=\"t\">Parameter</h6><div class=\"b\"><p><small>Die Parameter werden nur gelesen, "
       "nicht ge&auml;ndert. Gelesen wird in der n&auml;chsten Pause zwischen zwei Abfragerunden.</small></p>"
       "<button class=\"btn g\" id=\"rd\">Parameter lesen</button> <span id=\"s\"></span><div id=\"l\"></div></div></div>";
  p += "<script>var d=new URLSearchParams(location.search).get('d')||'';"
       "function esc(t){return String(t).replace(/[&<>\"]/g,function(c){return{'&':'&amp;','<':'&lt;','>':'&gt;','\"':'&quot;'}[c]})}"
       "function upd(){fetch('/params.json?d='+encodeURIComponent(d),{cache:'no-store'}).then(function(r){return r.json()}).then(function(j){"
       "document.getElementById('t').textContent='Parameter '+(j.type||'');"
       "document.getElementById('s').textContent=j.status||(j.age>=0?'gelesen vor '+j.age+' s':'noch nicht gelesen');var h='';"
       "j.list.forEach(function(v){"
       "h+='<div class=\"row\"><label>'+esc(v.n)+'</label><div class=\"v\">'+(v.t?esc(v.t)+(v.v!==''?' ('+esc(v.v)+')':''):esc(v.v)+(v.u?' '+esc(v.u):''))+"
       "((v.min!==''||v.max!=='')?' <small>('+esc(v.min)+' bis '+esc(v.max)+')</small>':'')+'</div></div>'});"
       "document.getElementById('l').innerHTML=h}).catch(function(){}).then(function(){setTimeout(upd,2000)})}"
       "document.getElementById('rd').onclick=function(){fetch('/params/read?d='+encodeURIComponent(d),{method:'POST'}).then(upd)};upd();</script>";
  sendPage(p);
}

// ---------------------------------------------------------------- Einstellungen
static const char SCAN_JS[] PROGMEM = R"JS(<script>
var sb=document.getElementById('scan'),nets=document.getElementById('nets');
sb.onclick=function(){
  sb.disabled=true;sb.textContent='Suche …';
  var tries=0;
  function done(){sb.disabled=false;sb.textContent='Netze suchen';}
  function ask(start){
    fetch('/scan'+(start?'?start=1':''),{cache:'no-store'}).then(function(r){return r.json()}).then(function(d){
      if(d.state=='running'&&++tries<20){setTimeout(ask,1000);return}
      done();
      nets.innerHTML='';
      var first=document.createElement('option');
      first.value='';
      first.textContent=d.state=='done'?d.nets.length+' Netze gefunden, bitte wählen':'Suche fehlgeschlagen';
      nets.appendChild(first);
      (d.nets||[]).forEach(function(n){
        var o=document.createElement('option');
        o.value=n.ssid;
        o.textContent=n.ssid+' ('+n.rssi+' dBm'+(n.open?', offen':'')+')';
        nets.appendChild(o);
      });
      nets.style.display='block';
    }).catch(done);
  }
  ask(true);
};
nets.onchange=function(){if(nets.value){document.getElementById('ssid').value=nets.value;document.getElementById('wifipass').focus()}};
</script>)JS";

static void handleScan() {
  if (!authorized()) return;
  if (server.hasArg("start")) {
    WiFi.scanDelete();
    WiFi.scanNetworks(true);
    server.send(200, "application/json", "{\"state\":\"running\"}");
    return;
  }
  int n = WiFi.scanComplete();
  if (n < 0) {
    server.send(200, "application/json",
                n == WIFI_SCAN_RUNNING ? "{\"state\":\"running\"}" : "{\"state\":\"failed\"}");
    return;
  }
  // Ergebnisse sind nach Signalstaerke sortiert, je Name nur den ersten zeigen
  String json = "{\"state\":\"done\",\"nets\":[";
  bool first = true;
  for (int i = 0; i < n; i++) {
    String ssid = WiFi.SSID(i);
    bool seen = !ssid.length();
    for (int j = 0; j < i && !seen; j++) seen = WiFi.SSID(j) == ssid;
    if (seen) continue;
    if (!first) json += ',';
    first = false;
    json += "{\"ssid\":" + jsonString(ssid) + ",\"rssi\":" + String(WiFi.RSSI(i)) +
            ",\"open\":" + (WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "true" : "false") + "}";
  }
  server.send(200, "application/json", json + "]}");
}

static void handleSettings() {
  if (!authorized()) return;
  String p;
  head(p, "/settings");
  p += "<form method=\"post\" action=\"/save\">";
  cardOpen(p, "WLAN");
  rowOpen(p, "SSID");
  p += "<input name=\"ssid\" id=\"ssid\" maxlength=\"32\" value=\"" + esc(config.ssid) + "\">";
  rowClose(p);
  rowOpen(p, "");
  p += "<button type=\"button\" class=\"btn g\" id=\"scan\" style=\"margin:0\">Netze suchen</button>";
  rowClose(p);
  rowOpen(p, "");
  p += "<select id=\"nets\" style=\"display:none\"></select>";
  rowClose(p);
  rowOpen(p, "Passwort");
  p += String("<input name=\"wifipass\" id=\"wifipass\" type=\"password\" maxlength=\"64\" autocomplete=\"new-password\"") +
       (config.wifiPass.length() ? " placeholder=\"(unver&auml;ndert)\">" : ">");
  rowClose(p);
  cardClose(p);
  cardOpen(p, "RS485-Bus");
  rowOpen(p, "Baudrate");
  p += "<select name=\"baud\">";
  {
    static const uint32_t rates[] = {1200, 2400, 4800, 9600, 19200};
    bool known = false;
    for (uint32_t r : rates) {
      known |= r == config.baud;
      p += String("<option value=\"") + r + "\"" + (r == config.baud ? " selected" : "") + ">" + r + (r == 1200 ? " (Standard)" : "") + "</option>";
    }
    if (!known) p += String("<option value=\"") + config.baud + "\" selected>" + config.baud + "</option>";
  }
  p += "</select>";
  rowClose(p);
  p += "<p><small>Alle Ger&auml;te am Bus m&uuml;ssen dieselbe Rate haben. Die alten Sunny Boys laufen mit 1200 Baud.</small></p>";
  rowOpen(p, "RX-Pin (GPIO)");
  p += "<input name=\"rx\" type=\"number\" min=\"0\" max=\"39\" value=\"" + String(config.rxPin) + "\">";
  rowClose(p);
  if (config.master) {
    rowOpen(p, "TX-Pin (GPIO)");
    p += "<input name=\"tx\" type=\"number\" min=\"-1\" max=\"39\" value=\"" + String(config.txPin) + "\">";
    rowClose(p);
  }
  if (config.master) {
  rowOpen(p, "DE/RE-Pin (GPIO)");
  p += "<input name=\"de\" type=\"number\" min=\"-1\" max=\"39\" value=\"" + String(config.dePin) + "\">";
  rowClose(p);
  p += "<p><small>-1 = nicht benutzt. Der DE/RE-Pin ist nur n&ouml;tig, wenn das RS485-Modul die Senderichtung nicht selbst umschaltet.</small></p>";
  rowOpen(p, "Abfrage alle");
  p += "<input name=\"interval\" type=\"number\" min=\"0\" max=\"3600\" value=\"" + String(config.interval) + "\">";
  rowClose(p);
  p += "<p><small>Sekunden zwischen dem Beginn zweier Abfragerunden. <b>0 = kontinuierlich</b>: Die n&auml;chste Runde beginnt sofort nach der letzten. Eine Runde dauert bei 1200 Baud etwa 3 s je Ger&auml;t, kleinere Werte als die Rundendauer wirken wie 0.</small></p>";
  rowOpen(p, "Ger&auml;tesuche alle");
  p += "<input name=\"discmin\" type=\"number\" min=\"0\" max=\"1440\" value=\"" + String(config.discMin) + "\">";
  rowClose(p);
  p += "<p><small>Minuten zwischen zwei automatischen Suchen nach neuen Ger&auml;ten (0 = nur auf Knopfdruck unter Ger&auml;te). Neue Ger&auml;te am Bus werden so von selbst gefunden.</small></p>";
  rowOpen(p, "Kan&auml;le");
  p += "<select name=\"level\">";
  static const char *levels[] = {"Nur Benutzerebene (Standard)", "Benutzer und Installateur", "Alle Momentwerte"};
  for (int i = 0; i < 3; i++)
    p += String("<option value=\"") + i + "\"" + (config.level == i ? " selected" : "") + ">" + levels[i] + "</option>";
  p += "</select>";
  rowClose(p);
  p += "<p><small>Welche Werte gesendet werden. Die Werte der h&ouml;heren Ebenen (z.&nbsp;B. Temperaturen, Phasenstr&ouml;me) "
       "erscheinen in Home Assistant als Diagnose.</small></p>";
  }
  cardClose(p);
  if (config.master) {
  cardOpen(p, "MQTT");
  rowOpen(p, "Server");
  p += "<input name=\"mqhost\" maxlength=\"64\" placeholder=\"leer = kein MQTT\" value=\"" + esc(config.mqttHost) + "\">";
  rowClose(p);
  rowOpen(p, "Port");
  p += "<input name=\"mqport\" type=\"number\" min=\"1\" max=\"65535\" value=\"" + String(config.mqttPort) + "\">";
  rowClose(p);
  rowOpen(p, "");
  p += String("<label><input type=\"checkbox\" name=\"mqtls\" value=\"1\"") + (config.mqttTls ? " checked" : "") +
       ">Verschl&uuml;sselt (TLS, meist Port 8883)</label>";
  rowClose(p);
  rowOpen(p, "CA-Zertifikat");
  p += "<textarea name=\"mqca\" rows=\"4\" style=\"width:100%\" maxlength=\"4000\" spellcheck=\"false\" placeholder=\"PEM, leer = Server nicht pr&uuml;fen\">" + esc(config.mqttCa) + "</textarea>";
  rowClose(p);
  rowOpen(p, "Benutzer");
  p += "<input name=\"mquser\" maxlength=\"64\" autocomplete=\"off\" value=\"" + esc(config.mqttUser) + "\">";
  rowClose(p);
  rowOpen(p, "Passwort");
  p += String("<input name=\"mqpass\" type=\"password\" maxlength=\"64\" autocomplete=\"new-password\"") +
       (config.mqttPass.length() ? " placeholder=\"(unver&auml;ndert)\">" : ">");
  rowClose(p);
  rowOpen(p, "Pr&auml;fix");
  p += "<input name=\"mqpre\" maxlength=\"32\" value=\"" + esc(config.mqttPrefix) + "\">";
  rowClose(p);
  rowOpen(p, "");
  p += String("<label><input type=\"checkbox\" name=\"hadisc\" value=\"1\"") + (config.discovery ? " checked" : "") +
       ">Home-Assistant-Discovery senden</label>";
  rowClose(p);
  rowOpen(p, "Discovery-Pr&auml;fix");
  p += "<input name=\"mqdisc\" maxlength=\"32\" value=\"" + esc(config.discPrefix) + "\">";
  rowClose(p);
  p += "<p><small>Themen: <code>Pr&auml;fix/Seriennummer/Kanal</code>, Verf&uuml;gbarkeit unter <code>Pr&auml;fix/Seriennummer/status</code>.</small></p>";
  cardClose(p);
  }
  cardOpen(p, "Sicherheit");
  rowOpen(p, "Web-Passwort");
  p += String("<input name=\"webpass\" type=\"password\" maxlength=\"64\" autocomplete=\"new-password\" placeholder=\"") +
       (config.webPass.length() ? "(unver&auml;ndert)\">" : "kein Login\">");
  rowClose(p);
  rowOpen(p, "");
  p += "<label><input type=\"checkbox\" name=\"nowebpass\" value=\"1\">Web-Passwort entfernen</label>";
  rowClose(p);
  p += "<p><small>Optional, Benutzername <b>admin</b>.</small></p>";
  cardClose(p);
  p += "<button class=\"btn w\">Speichern &amp; Neustart</button></form>";
  cardOpen(p, "Wartung");
  p += "<p><a class=\"btn g\" href=\"/config.json\">Einstellungen herunterladen</a> "
       "<small>Die Datei enth&auml;lt auch die Passw&ouml;rter (WLAN, MQTT, Weboberfl&auml;che). Sicher aufbewahren.</small></p>"
       "<form method=\"post\" action=\"/config/import\"><textarea name=\"json\" rows=\"4\" style=\"width:100%\" "
       "placeholder=\"Inhalt einer gesicherten Datei hier einf&uuml;gen\"></textarea>"
       "<p><button class=\"btn g\">Einstellungen einspielen</button></p></form>";
  p += "<form method=\"post\" action=\"/reboot\" style=\"display:inline\"><button class=\"btn g\">Neu starten</button></form>"
       "<form method=\"post\" action=\"/reset\" style=\"display:inline\" onsubmit=\"return confirm('Alle Einstellungen zur&uuml;cksetzen?')\">"
       "<button class=\"btn x\">Werkseinstellungen</button></form>";
  cardClose(p);
  p += FPSTR(SCAN_JS);
  sendPage(p);
}

static void handleSave() {
  if (!allowPost()) return;
  String ssid = server.arg("ssid");
  // neues WLAN: altes Passwort nicht weiterverwenden
  if (server.arg("wifipass").length() || ssid != config.ssid) config.wifiPass = server.arg("wifipass");
  config.ssid = ssid;
  long baud = server.arg("baud").toInt();
  if (baud >= 300 && baud <= 115200) config.baud = baud;  // aus der Auswahlliste, der Zahlenbereich genuegt als Pruefung
  int rx = server.arg("rx").toInt(), tx = server.arg("tx").length() ? server.arg("tx").toInt() : config.txPin,
      de = server.arg("de").length() ? server.arg("de").toInt() : config.dePin;
  String err = validatePins(rx, tx, de);
  if (!err.length() && config.master && tx < 0) err = "Im Master-Betrieb wird ein TX-Pin gebraucht";
  if (err.length()) {
    String p;
    head(p, "/settings");
    p += "<div class=\"alert er\">Nicht gespeichert: " + esc(err) + ".</div><p><a class=\"btn g\" href=\"/settings\">Zur&uuml;ck</a></p>";
    sendPage(p);
    return;
  }
  config.rxPin = rx;
  config.txPin = tx;
  config.dePin = de;
  long interval = server.arg("interval").toInt();
  if (interval >= 0 && interval <= 3600) config.interval = interval;
  if (server.hasArg("discmin")) {
    long dm = server.arg("discmin").toInt();
    if (dm >= 0 && dm <= 1440) config.discMin = dm;
  }
  config.mqttHost = server.arg("mqhost");
  config.mqttHost.trim();
  long port = server.arg("mqport").toInt();
  if (port >= 1 && port <= 65535) config.mqttPort = port;
  config.mqttTls = server.arg("mqtls") == "1";
  config.mqttCa = server.arg("mqca");
  config.mqttCa.replace("\r", "");
  config.mqttCa.trim();
  config.mqttUser = server.arg("mquser");
  if (server.arg("mqpass").length()) config.mqttPass = server.arg("mqpass");
  if (!config.mqttUser.length()) config.mqttPass = "";
  String pre = server.arg("mqpre");
  pre.trim();
  if (pre.length()) config.mqttPrefix = pre;
  String disc = server.arg("mqdisc");
  disc.trim();
  if (disc.length()) config.discPrefix = disc;
  config.discovery = server.arg("hadisc") == "1";
  long level = server.arg("level").length() ? server.arg("level").toInt() : config.level;
  if (level >= 0 && level <= 2) config.level = level;
  if (server.arg("nowebpass") == "1") config.webPass = "";
  else if (server.arg("webpass").length()) config.webPass = server.arg("webpass");
  saveConfig();
  messagePage("/settings", "ok", "Gespeichert, Neustart &hellip; (Klappt das WLAN nicht, erscheint wieder der Access Point.)");
  restartAt = millis() + 1500;
}

// ---------------------------------------------------------------- Einstellungen sichern/einspielen
static void handleConfigExport() {
  if (!authorized()) return;
  JsonDocument doc;
  doc["firmware"] = FW_VERSION;
  doc["board"] = BOARD_NAME;
  doc["ssid"] = config.ssid;
  doc["wifipass"] = config.wifiPass;
  doc["webpass"] = config.webPass;
  doc["baud"] = config.baud;
  doc["rx"] = config.rxPin;
  doc["tx"] = config.txPin;
  doc["de"] = config.dePin;
  doc["mqhost"] = config.mqttHost;
  doc["mqport"] = config.mqttPort;
  doc["mquser"] = config.mqttUser;
  doc["mqpass"] = config.mqttPass;
  doc["mqpre"] = config.mqttPrefix;
  doc["eoffs"] = config.energyOffsets;
  doc["smap"] = config.serialMap;
  doc["mqtls"] = config.mqttTls;
  doc["mqca"] = config.mqttCa;
  doc["mqdisc"] = config.discPrefix;
  doc["hadisc"] = config.discovery;
  doc["level"] = config.level;
  doc["beta"] = config.betaUpdates;
  doc["interval"] = config.interval;
  doc["discmin"] = config.discMin;
  doc["loglevel"] = logLevel;
  String out;
  serializeJsonPretty(doc, out);
  server.sendHeader("Content-Disposition", "attachment; filename=sma-esp-config.json");
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", out);
}

static void handleConfigImport() {
  if (!allowPost()) return;
  JsonDocument doc;
  String err;
  if (deserializeJson(doc, server.arg("json"))) err = "Kein g\xC3\xBC" "ltiges JSON";
  int rx = doc["rx"] | config.rxPin, tx = doc["tx"] | config.txPin, de = doc["de"] | config.dePin;
  if (!err.length()) err = validatePins(rx, tx, de);
  if (err.length()) {
    String p;
    head(p, "/settings");
    p += "<div class=\"alert er\">Nicht eingespielt: " + esc(err) + ".</div><p><a class=\"btn g\" href=\"/settings\">Zur&uuml;ck</a></p>";
    sendPage(p);
    return;
  }
  auto str = [&](const char *k, String &dst) {
    if (doc[k].is<const char *>()) dst = doc[k].as<String>();
  };
  str("ssid", config.ssid);
  str("wifipass", config.wifiPass);
  str("webpass", config.webPass);
  str("mqhost", config.mqttHost);
  str("mquser", config.mqttUser);
  str("mqpass", config.mqttPass);
  String pre = config.mqttPrefix, disc = config.discPrefix;
  str("mqpre", pre);
  str("mqca", config.mqttCa);
  str("eoffs", config.energyOffsets);
  str("smap", config.serialMap);
  if (doc["mqtls"].is<bool>()) config.mqttTls = doc["mqtls"];
  str("mqdisc", disc);
  if (pre.length()) config.mqttPrefix = pre;
  if (disc.length()) config.discPrefix = disc;
  long baud = doc["baud"] | (long)config.baud;
  if (baud >= 300 && baud <= 115200) config.baud = baud;
  config.rxPin = rx;
  config.txPin = tx;
  config.dePin = de;
  long port = doc["mqport"] | (long)config.mqttPort;
  if (port >= 1 && port <= 65535) config.mqttPort = port;
  if (doc["hadisc"].is<bool>()) config.discovery = doc["hadisc"];
  if (doc["beta"].is<bool>()) config.betaUpdates = doc["beta"];
  long v = doc["level"] | (long)config.level;
  if (v >= 0 && v <= 2) config.level = v;
  v = doc["interval"] | (long)config.interval;
  if (v >= 0 && v <= 3600) config.interval = v;
  v = doc["discmin"] | (long)config.discMin;
  if (v >= 0 && v <= 1440) config.discMin = v;
  v = doc["loglevel"] | (long)logLevel;
  if (v >= LOG_ERROR && v <= LOG_TRACE) logLevel = v;
  saveConfig();
  messagePage("/settings", "ok", "Eingespielt, Neustart &hellip;");
  restartAt = millis() + 1500;
}

// ---------------------------------------------------------------- Firmware
static void handleFirmware() {
  if (!authorized()) return;
  String p;
  head(p, "/firmware");
  cardOpen(p, "Update von GitHub");
  rowRO(p, "Installierte Version", FW_VERSION);
  rowRO(p, "Neueste Version", "", "u_latest");
  rowOpen(p, "Board");
  p += String("<input disabled value=\"") + BOARD_NAME + "\">";
  rowClose(p);
  rowOpen(p, "");
  p += String("<label><input type=\"checkbox\" id=\"u_beta\"") + (config.betaUpdates ? " checked" : "") + ">auch Testversionen (beta) anbieten</label>";
  rowClose(p);
  p += "<div id=\"u_msg\"></div>"
       "<div id=\"u_pb\" class=\"bar\" style=\"display:none;margin-bottom:1rem\"><i id=\"u_pi\" style=\"width:0\"></i><span id=\"u_pt\"></span></div>"
       "<button class=\"btn g\" id=\"u_check\">Jetzt pr&uuml;fen</button>"
       "<button class=\"btn\" id=\"u_go\" style=\"display:none\">Installieren</button>";
  cardClose(p);
  p += R"JS(<script>
var U=function(i){return document.getElementById(i)};
function umsg(k,t){U('u_msg').innerHTML='<div class="alert '+k+'">'+t+'</div>'}
function ustate(){
  fetch('/update.json',{cache:'no-store'}).then(function(r){return r.json()}).then(function(d){
    U('u_latest').value=d.latest||'-';
    U('u_go').style.display='none';U('u_check').disabled=d.state!=0;
    U('u_pb').style.display=d.state==2?'block':'none';
    if(d.state==1){umsg('wa','Pr\u00fcfe bei GitHub \u2026')}
    else if(d.state==2){U('u_pi').style.width=d.progress+'%';U('u_pt').textContent=d.progress+'%';umsg('wa','Lade und installiere die neue Firmware, bitte nicht ausschalten \u2026')}
    else if(d.error){umsg('er',d.error)}
    else if(d.checked&&d.available){umsg('wa','Neue Version '+d.latest+' verf\u00fcgbar.'+(d.page?' <a href="'+d.page+'" target="_blank" rel="noopener">Release-Seite</a>':''));U('u_go').style.display='inline-block'}
    else if(d.checked){umsg('ok','Die Firmware ist aktuell.')}
    else{umsg('wa','Noch keine Pr\u00fcfung.')}
    if(d.state!=0)setTimeout(ustate,1000);
  }).catch(function(){
    // beim Installieren startet der ESP neu
    umsg('wa','Neustart \u2026');
    setTimeout(function w(){fetch('/',{cache:'no-store'}).then(function(){location.href='/'}).catch(function(){setTimeout(w,2000)})},6000);
  });
}
function ucheck(){fetch('/update/check',{method:'POST'}).then(function(){setTimeout(ustate,300)})}
U('u_check').onclick=ucheck;
U('u_go').onclick=function(){if(confirm('Firmware jetzt installieren? Das Ger\u00e4t startet danach neu.'))fetch('/update/install',{method:'POST'}).then(function(){setTimeout(ustate,500)})};
U('u_beta').onchange=function(){fetch('/update/beta?on='+(U('u_beta').checked?1:0),{method:'POST'}).then(ucheck)};
ucheck();
</script>)JS";
  cardOpen(p, "Firmware-Datei hochladen");
  rowRO(p, "Build", String(__DATE__) + " " + __TIME__);
  rowOpen(p, "Update-Datei");
  p += "<input type=\"file\" id=\"f\" accept=\".bin\">";
  rowClose(p);
  p += "<div id=\"pb\" class=\"bar\" style=\"display:none;margin-bottom:1rem\"><i id=\"pi\" style=\"width:0\"></i><span id=\"pt\"></span></div>"
       "<div id=\"msg\"></div><button class=\"btn w\" id=\"go\">Hochladen &amp; Flashen</button>";
  cardClose(p);
  p += R"JS(<script>
var $=function(i){return document.getElementById(i)};
function show(k,t){$('msg').innerHTML='<div class="alert '+k+'">'+t+'</div>'}
function fail(t){$('go').disabled=false;show('er',t)}
$('go').onclick=function(){
  if(!$('f').files.length)return;
  var x=new XMLHttpRequest(),d=new FormData();
  d.append('firmware',$('f').files[0]);
  $('go').disabled=true;$('pb').style.display='block';$('msg').innerHTML='';
  x.upload.onprogress=function(e){if(e.lengthComputable){var q=Math.round(e.loaded*100/e.total);$('pi').style.width=q+'%';$('pt').textContent=q+'%'}};
  x.onload=function(){
    if(x.status!=200){fail('Update fehlgeschlagen.');return}
    show('ok','Update erfolgreich, Neustart …');
    setTimeout(function w(){fetch('/',{cache:'no-store'}).then(function(){location.href='/'}).catch(function(){setTimeout(w,2000)})},6000);
  };
  x.onerror=function(){fail('Verbindungsfehler.')};
  x.open('POST','/update');x.send(d);
};
</script>)JS";
  sendPage(p);
}

static void handleUpload() {
  HTTPUpload &upload = server.upload();
  if (upload.status == UPLOAD_FILE_START) {
    updateAllowed = (!config.webPass.length() ||
                     server.authenticate("admin", config.webPass.c_str())) && sameOrigin();
    if (updateAllowed) Update.begin(UPDATE_SIZE_UNKNOWN);
  } else if (!updateAllowed) {
    return;
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    Update.write(upload.buf, upload.currentSize);
  } else if (upload.status == UPLOAD_FILE_END) {
    Update.end(true);
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    Update.abort();
  }
}

static void handleUpdateDone() {
  if (!allowPost()) return;
  bool ok = updateAllowed && !Update.hasError() && Update.isFinished();
  updateAllowed = false;
  server.send(ok ? 200 : 500, "text/plain", ok ? "OK" : "Update fehlgeschlagen");
  if (ok) restartAt = millis() + 1500;
}

// ---------------------------------------------------------------- Log
static const char LOG_JS[] PROGMEM = R"JS(<script>
var $=function(i){return document.getElementById(i)};
var pos=0,text='',all=[],allLen=0,more=false;
function post(u){return fetch(u,{method:'POST'})}
$('pause').onclick=function(){post('/pause')};
$('full0').onclick=function(){post('/full?stop=0')};
$('full1').onclick=function(){post('/full?stop=1')};
$('clear').onclick=function(){post('/clear').then(function(){text='';all=[];allLen=0;$('out').textContent=''})};
$('save').onclick=function(){var b=new Blob(['# SMA-Sniffer, Browser-Mitschnitt\n'].concat(all),{type:'text/plain'});var a=document.createElement('a');a.href=URL.createObjectURL(b);a.download='sma-sniffer-browser.log';a.click();setTimeout(function(){URL.revokeObjectURL(a.href)},5000)};
var lmBusy=0;
$('lvl').onchange=function(){lmBusy=3;post('/loglevel?l='+this.value)};
function poll(){
  fetch('/status.json',{cache:'no-store'}).then(function(r){return r.json()}).then(function(s){
    $('info').textContent=s.bytes+' Bytes, '+s.frames+' gültige Frames, Puffer '+s.used+' %, im Browser '+Math.round(allLen/1024)+' KiB'+(s.paused?', PAUSE':'');
    if(lmBusy)lmBusy--;else $('lvl').value=s.level;
    $('pause').textContent=s.paused?'Fortsetzen':'Pause';
    $('full1').checked=s.stop;$('full0').checked=!s.stop;
    return fetch('/log/data?from='+pos,{cache:'no-store'});
  }).then(function(r){
    var next=r.headers.get('X-Next');
    return r.text().then(function(t){
      if(next)pos=next;
      more=t.length>6000;
      if(!t)return;
      if(allLen<50000000){all.push(t);allLen+=t.length}
      var o=$('out'),end=o.scrollTop+o.clientHeight>=o.scrollHeight-30;
      text=(text+t).slice(-100000);
      o.textContent=text;
      if(end)o.scrollTop=o.scrollHeight;
    });
  }).catch(function(){}).then(function(){setTimeout(poll,more?0:1000)});
}
poll();
</script>)JS";

static void handleLogPage() {
  if (!authorized()) return;
  String p;
  head(p, "/log");
  cardOpen(p, "Log");
  p += "<p><b>Loglevel</b> <select id=\"lvl\"><option value=\"0\">Fehler</option><option value=\"1\">Warnung</option>"
       "<option value=\"2\">Info</option><option value=\"3\">Debug (+ Frames)</option><option value=\"4\">Trace (+ Rohdaten)</option></select><br>"
       "<small>Jede Stufe enth&auml;lt die darunter. Frames und Rohdaten belasten das Web-Interface, im Master-Betrieb nur bei Bedarf einschalten.</small></p>"
       "<p><button class=\"btn g\" id=\"pause\">Pause</button>"
       "<button class=\"btn g\" id=\"clear\">Leeren</button><a class=\"btn\" href=\"/log/download\">Herunterladen</a>"
       "<button class=\"btn g\" id=\"save\">Mitschnitt im Browser speichern</button></p>"
       "<p><small>Die Seite schreibt bei offener Seite alles mit und ist nicht auf den Speicher des ESP begrenzt. Seite im Vordergrund lassen.</small></p>"
       "<p><b>Wenn Speicher voll</b><br>"
       "<label><input type=\"radio\" name=\"full\" value=\"0\" id=\"full0\">&Uuml;berschreiben (&auml;lteste Eintr&auml;ge fallen weg)</label><br>"
       "<label><input type=\"radio\" name=\"full\" value=\"1\" id=\"full1\">Anhalten (Anfang bleibt erhalten)</label></p>"
       "<pre id=\"out\"></pre><p><small id=\"info\"></small></p>";
  cardClose(p);
  p += FPSTR(LOG_JS);
  sendPage(p);
}

static void handleLogData() {
  if (!authorized()) return;
  static SnifferLog::Entry e;
  uint32_t pos = strtoul(server.arg("from").c_str(), nullptr, 10);
  String out;
  out.reserve(8192);
  while (out.length() < 7000 && logBuffer.read(pos, e)) formatEntry(e, out);
  server.sendHeader("X-Next", String(pos));
  server.send(200, "text/plain", out);
}

static void handleDownload() {
  if (!authorized()) return;
  static SnifferLog::Entry e;
  uint32_t pos = logBuffer.begin();
  server.sendHeader("Content-Disposition", "attachment; filename=sma-sniffer.log");
  server.setContentLength(CONTENT_LENGTH_UNKNOWN);
  server.send(200, "text/plain", "");
  String out = "# SMA-Sniffer " FW_VERSION ", " + String(config.baud) + " Baud\n";
  while (logBuffer.read(pos, e)) {
    formatEntry(e, out);
    if (out.length() > 2000) {
      server.sendContent(out);
      out = "";
    }
  }
  if (out.length()) server.sendContent(out);
  server.sendContent("");
}

// ----------------------------------------------------------------
static void action(const char *path, void (*run)()) {
  server.on(path, HTTP_POST, [run] {
    if (!allowPost()) return;
    run();
    server.send(204);
  });
}

void webBegin() {
  static const char *headers[] = {"Origin"};
  server.collectHeaders(headers, 1);
  server.on("/", HTTP_GET, handleStatusPage);
  server.on("/s.css", HTTP_GET, [] { server.send_P(200, "text/css", CSS); });
  server.on("/status.json", HTTP_GET, handleStatusJson);
  server.on("/devices", HTTP_GET, handleDevices);
  server.on("/devices.json", HTTP_GET, [] {
    if (!authorized()) return;
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/json", devicesJson());
  });
  server.on("/offsets", HTTP_GET, handleOffsets);
  server.on("/offsets", HTTP_POST, handleOffsetsSave);
  server.on("/params", HTTP_GET, handleParams);
  server.on("/params.json", HTTP_GET, [] {
    if (!authorized()) return;
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/json", paramsJson(strtoul(server.arg("d").c_str(), nullptr, 10)));
  });
  server.on("/params/read", HTTP_POST, [] {
    if (!allowPost()) return;
    masterReadParams(strtoul(server.arg("d").c_str(), nullptr, 10));
    server.send(204);
  });
  server.on("/rediscover", HTTP_POST, [] {
    if (!allowPost()) return;
    masterRediscover();
    server.sendHeader("Location", "/devices");
    server.send(303, "text/plain", "");
  });
  server.on("/forgetdevices", HTTP_POST, [] {
    if (!allowPost()) return;
    masterForgetDevices();
    server.sendHeader("Location", "/devices");
    server.send(303, "text/plain", "");
  });
  server.on("/reloadlists", HTTP_POST, [] {
    if (!allowPost()) return;
    masterReloadLists();
    server.sendHeader("Location", "/devices");
    server.send(303, "text/plain", "");
  });
  server.on("/settings", HTTP_GET, handleSettings);
  server.on("/scan", HTTP_GET, handleScan);
  server.on("/save", HTTP_POST, handleSave);
  server.on("/reboot", HTTP_POST, [] {
    if (!allowPost()) return;
    messagePage("/settings", "ok", "Neustart &hellip;");
    restartAt = millis() + 1500;
  });
  server.on("/reset", HTTP_POST, [] {
    if (!allowPost()) return;
    resetConfig();
    messagePage("/settings", "ok", "Einstellungen gel&ouml;scht, Neustart mit Access Point &hellip;");
    restartAt = millis() + 1500;
  });
  server.on("/firmware", HTTP_GET, handleFirmware);
  server.on("/config.json", HTTP_GET, handleConfigExport);
  server.on("/config/import", HTTP_POST, handleConfigImport);
  server.on("/update.json", HTTP_GET, [] {
    if (!authorized()) return;
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/json", updateJson());
  });
  action("/update/check", [] { updateCheckNow(); });
  action("/update/install", [] { updateInstall(); });
  action("/update/beta", [] {
    config.betaUpdates = server.arg("on") == "1";
    saveConfig();
    updateCheckNow();  // Auswahl gilt sofort, nicht erst bei der naechsten Pruefung
  });
  server.on("/update", HTTP_POST, handleUpdateDone, handleUpload);
  server.on("/log", HTTP_GET, handleLogPage);
  server.on("/log/data", HTTP_GET, handleLogData);
  server.on("/log/download", HTTP_GET, handleDownload);
  action("/loglevel", [] {
    long l = server.arg("l").toInt();
    if (l >= LOG_ERROR && l <= LOG_TRACE) logLevel = l;
    saveConfig();
  });
  action("/pause", [] { capturePaused = !capturePaused; });
  action("/full", [] { logBuffer.stopWhenFull = server.arg("stop") == "1"; });
  action("/clear", [] { logBuffer.clear(); });
  server.onNotFound([] {
    if (networkApActive()) {  // Captive Portal
      server.sendHeader("Location", "http://192.168.4.1/settings");
      server.send(302, "text/plain", "");
    } else {
      server.send(404, "text/plain", "nicht gefunden");
    }
  });
  server.begin();
}

void webLoop() {
  server.handleClient();
  if (restartAt && (int32_t)(millis() - restartAt) >= 0) ESP.restart();
}
