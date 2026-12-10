// SPDX-License-Identifier: LGPL-2.1-or-later
// Weboberflaeche: Live-Log, Download, Konfiguration, Firmware-Update.
#include <Update.h>
#include <WebServer.h>
#include "state.h"

static WebServer server(80);
static uint32_t restartAt = 0;
static bool updateAllowed = false;

static const char PAGE[] PROGMEM = R"HTML(<!doctype html>
<html lang="de"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width">
<title>SMA-Sniffer</title><style>
body{font-family:sans-serif;max-width:70em;margin:1em auto;padding:0 .8em}
pre{background:#111;color:#ddd;height:55vh;overflow:auto;padding:.6em;font-size:12px}
fieldset{margin:1em 0}label{display:block;margin:.4em 0}button,.btn{margin-right:.4em}
</style></head><body>
<h2>SMA-Sniffer <small id="ver"></small></h2>
<p id="status">...</p>
<p>
<button id="pause">Pause</button><button id="full"></button><button id="clear">Log l&ouml;schen</button>
<a href="/download">Log herunterladen</a></p>
<pre id="log"></pre>
<form method="post" action="/config"><fieldset><legend>Konfiguration</legend>
<label>WLAN-Name <input name="ssid" id="ssid" maxlength="32"></label>
<label>WLAN-Passwort <input name="wifipass" type="password" maxlength="64" placeholder="unver&auml;ndert"></label>
<label>Baudrate <input name="baud" id="baud" type="number" min="300" max="115200"></label>
<label>Web-Passwort (Benutzer admin) <input name="webpass" type="password" maxlength="64" placeholder="unver&auml;ndert"></label>
<label><input type="checkbox" name="nowebpass" value="1"> Web-Passwort entfernen</label>
<button>Speichern und neu starten</button></fieldset></form>
<form method="post" action="/update" enctype="multipart/form-data"><fieldset><legend>Firmware-Update</legend>
<input type="file" name="firmware" accept=".bin" required> <button>Hochladen</button></fieldset></form>
<script>
const $=id=>document.getElementById(id);
let pos=0,text='',filled=false;
async function post(url){await fetch(url,{method:'POST'});}
$('pause').onclick=()=>post('/pause');
$('full').onclick=()=>post('/full');
$('clear').onclick=async()=>{await post('/clear');text='';$('log').textContent='';};
async function poll(){
  try{
    const s=await(await fetch('/status')).json();
    $('ver').textContent=s.version;
    $('status').textContent=s.net+' | '+s.bytes+' Bytes, '+s.frames+' gültige Rahmen | Puffer '+s.used+'%'+(s.paused?' | PAUSE':'');
    $('pause').textContent=s.paused?'Fortsetzen':'Pause';
    $('full').textContent=s.stop?'Voll: anhalten':'Voll: Altes überschreiben';
    if(!filled){$('ssid').value=s.ssid;$('baud').value=s.baud;filled=true;}
    const r=await fetch('/log?from='+pos);
    const chunk=await r.text();
    pos=r.headers.get('X-Next')||pos;
    if(chunk){
      const box=$('log'),bottom=box.scrollTop+box.clientHeight>=box.scrollHeight-30;
      text=(text+chunk).slice(-100000);
      box.textContent=text;
      if(bottom)box.scrollTop=box.scrollHeight;
    }
  }catch(e){$('status').textContent='keine Verbindung';}
  setTimeout(poll,1000);
}
poll();
</script></body></html>
)HTML";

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

static String jsonString(const String &in) {
  String out = "\"";
  for (size_t i = 0; i < in.length(); i++) {
    char c = in[i];
    if (c == '"' || c == '\\') out += '\\';
    if ((uint8_t)c >= 0x20) out += c;
  }
  return out + "\"";
}

static void handleStatus() {
  if (!authorized()) return;
  String json = "{\"version\":\"" FW_VERSION "\",\"net\":" + jsonString(networkStatus());
  json += ",\"ssid\":" + jsonString(config.ssid);
  json += ",\"baud\":" + String(config.baud);
  json += ",\"bytes\":" + String(rawBytes) + ",\"frames\":" + String(frames);
  json += ",\"used\":" + String((unsigned)(logBuffer.used() * 100 / 65536));
  json += String(",\"paused\":") + (capturePaused ? "true" : "false");
  json += String(",\"stop\":") + (logBuffer.stopWhenFull ? "true" : "false") + "}";
  server.send(200, "application/json", json);
}

static void handleLog() {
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

static void handleConfig() {
  if (!allowPost()) return;
  String ssid = server.arg("ssid");
  // neues WLAN: altes Passwort nicht weiterverwenden
  if (server.arg("wifipass").length() || ssid != config.ssid) config.wifiPass = server.arg("wifipass");
  config.ssid = ssid;
  long baud = server.arg("baud").toInt();
  if (baud >= 300 && baud <= 115200) config.baud = baud;
  if (server.arg("nowebpass") == "1") config.webPass = "";
  else if (server.arg("webpass").length()) config.webPass = server.arg("webpass");
  saveConfig();
  server.send(200, "text/plain; charset=utf-8", "Gespeichert, Neustart ...");
  restartAt = millis() + 1000;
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
  server.send(ok ? 200 : 500, "text/plain; charset=utf-8",
              ok ? "Update ok, Neustart ..." : "Update fehlgeschlagen");
  if (ok) restartAt = millis() + 1000;
}

void webBegin() {
  static const char *headers[] = {"Origin"};
  server.collectHeaders(headers, 1);
  server.on("/", HTTP_GET, [] {
    if (authorized()) server.send_P(200, "text/html; charset=utf-8", PAGE);
  });
  server.on("/status", HTTP_GET, handleStatus);
  server.on("/log", HTTP_GET, handleLog);
  server.on("/download", HTTP_GET, handleDownload);
  server.on("/config", HTTP_POST, handleConfig);
  server.on("/pause", HTTP_POST, [] {
    if (!allowPost()) return;
    capturePaused = !capturePaused;
    server.send(204);
  });
  server.on("/full", HTTP_POST, [] {
    if (!allowPost()) return;
    logBuffer.stopWhenFull = !logBuffer.stopWhenFull;
    server.send(204);
  });
  server.on("/clear", HTTP_POST, [] {
    if (!allowPost()) return;
    logBuffer.clear();
    server.send(204);
  });
  server.on("/update", HTTP_POST, handleUpdateDone, handleUpload);
  server.begin();
}

void webLoop() {
  server.handleClient();
  if (restartAt && (int32_t)(millis() - restartAt) >= 0) ESP.restart();
}
