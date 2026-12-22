// SPDX-License-Identifier: LGPL-2.1-or-later
// SMA-Net-Master: Geraete suchen, Kanallisten holen, Momentanwerte abfragen.
// Ablauf wie am Bus mitgeschnitten (siehe docs/protokoll.md). Es darf nur ein Master am Bus sein.
#include <LittleFS.h>
#include <algorithm>
#include <time.h>
#include "master.h"
#include "smanet.h"
#include "state.h"

std::vector<Device> devices;
static std::vector<DevType *> types;
static std::vector<DevType *> reloadTypes;  // Typen, deren Liste in der Pause verworfen wird

enum State {
  ST_OFF, ST_DISC, ST_COLLECT, ST_ADDR, ST_CINFO, ST_SYN, ST_SYNWAIT, ST_DATA, ST_PARAM, ST_PAUSE
};
static State state = ST_OFF;
static String stateText = "aus";

static const uint8_t CMD_GET_NET_START = 6, CMD_CFG_NETADR = 3, CMD_GET_CINFO = 9, CMD_SYN_ONLINE = 10,
                     CMD_GET_DATA = 11;
static const uint32_t OFFLINE_RETRY_MS = 120UL * 1000;
static const size_t MAX_DEVICES = 16;
static const size_t MAX_CINFO = 40000;

// ---------------------------------------------------------------- Anfrage
struct Req {
  bool active = false, sent = false, noReply = false, anySrc = false;
  uint16_t dst = 0, expectSrc = 0, rxSrc = 0;
  uint32_t serial = 0;  // bei CFG_NETADR: Antwort muss diese Seriennummer enthalten
  uint8_t ctrl = 0, cnt = 0, cmd = 0, pl[8], plLen = 0;
  uint32_t sendAt = 0, deadline = 0, timeoutMs = 5000;
  uint8_t retries = 0, retriesMax = 2;
  std::vector<uint8_t> rx;
  int result = 0;  // 0 laeuft, 1 ok, -1 keine Antwort
} req;

static void reqBegin(uint16_t dst, uint8_t cmd, bool broadcast, const uint8_t *pl, size_t n,
                     uint32_t timeoutMs, uint8_t retries, bool noReply, uint32_t delayMs = 100) {
  req.active = true;
  req.sent = false;
  req.noReply = noReply;
  req.anySrc = false;
  req.dst = broadcast ? 0 : dst;
  req.expectSrc = dst;
  req.ctrl = broadcast ? 0x80 : 0x00;
  req.cnt = 0;
  req.cmd = cmd;
  req.plLen = n > sizeof(req.pl) ? sizeof(req.pl) : n;
  if (req.plLen) memcpy(req.pl, pl, req.plLen);
  req.timeoutMs = timeoutMs;
  req.retries = req.retriesMax = retries;
  req.sendAt = millis() + delayMs;
  req.rx.clear();
  req.result = 0;
}

static void transmit() {
  uint8_t out[64];
  size_t n = smanetBuild(out, 0, req.dst, req.ctrl, req.cnt, req.cmd, req.pl, req.plLen);
  if (config.dePin >= 0) digitalWrite(config.dePin, HIGH);
  Serial1.write(out, n);
  if (config.dePin >= 0) {
    Serial1.flush();
    digitalWrite(config.dePin, LOW);
  }
  req.sent = true;
  req.deadline = millis() + n * 10000UL / config.baud + 20 + req.timeoutMs;
}

static void reqLoop() {
  if (!req.active) return;
  uint32_t now = millis();
  if (!req.sent) {
    // Nach dem Empfang kurz warten, auch wenn der Bus noch belegt aussieht
    if ((int32_t)(now - req.sendAt) >= 0 && now - lastRxMs >= 40) {
      transmit();
      if (req.noReply) {
        req.active = false;
        req.result = 1;
      }
    }
  } else if ((int32_t)(now - req.deadline) >= 0) {
    if (req.retries) {  // gleiche Anfrage noch einmal
      req.retries--;
      req.sent = false;
      req.sendAt = now + 100;
    } else {
      req.active = false;
      req.result = -1;
    }
  }
}

// ---------------------------------------------------------------- Hilfen
static void setState(State s, const String &text) {
  state = s;
  stateText = text;
}

static uint32_t unixNow() {
  time_t t = time(nullptr);
  return t > 1700000000 ? (uint32_t)t : 1765000000UL + millis() / 1000;  // ohne NTP: feste Zeit
}

static uint32_t le32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

static String typeFile(const char *name) {
  char s[16];
  slugify(name, s, sizeof(s));
  return String("/cl_") + s + ".bin";
}

static DevType *findType(const char *name) {
  for (DevType *t : types)
    if (!strcmp(t->name, name)) return t;
  DevType *t = new DevType();
  strlcpy(t->name, name, sizeof(t->name));
  types.push_back(t);
  // gespeicherte Kanalliste laden
  File f = LittleFS.open(typeFile(name), "r");
  if (f) {
    std::vector<uint8_t> data(f.size());
    f.read(data.data(), data.size());
    f.close();
    if (chanlistSpots(data.data(), data.size(), t->spots, &t->statusTexts) && t->spots.size()) {
      t->ready = true;
      logMessage(String("Kanalliste ") + name + " aus dem Speicher: " + t->spots.size() + " Momentwerte", LOG_DEBUG);
    }
  }
  return t;
}

static Device *deviceBySerial(uint32_t serial) {
  for (Device &d : devices)
    if (d.serial == serial) return &d;
  return nullptr;
}

const char *formatSpot(const SpotChan &c, double value, char *buf, size_t cap) {
  OutUnit u = outUnit(c.unit);
  double g = (c.kind == CH_ANALOG || c.kind == CH_COUNTER) ? fabs((double)c.gain) * u.scale : 1;
  snprintf(buf, cap, "%.*f", decimalsFor(g), value * u.scale);
  return u.unit;
}

// ---------------------------------------------------------------- Suche
struct Found {
  uint32_t serial;
  char type[9];
  uint16_t addr;
};
static std::vector<Found> found;
static uint32_t collectStart = 0, lastFound = 0, lastDiscovery = 0, pauseUntil = 0, roundStart = 0;
static size_t addrIdx = 0, pollIdx = 0;
static bool polledInRound = false;  // wurde in dieser Runde mindestens ein Geraet abgefragt?
static bool discoverRequested = false;
static Device *cinfoDev = nullptr;  // Geraet, dessen Kanalliste gerade geladen wird
static std::vector<uint16_t> usedAddr;  // belegte Adressen (gefundene + bekannte Geraete)
static std::vector<uint16_t> wantAddr;  // Zieladresse je gefundenem Geraet

void masterRediscover() { discoverRequested = true; }
static bool forgetRequested = false;
void masterForgetDevices() { forgetRequested = true; }

// Geraeteliste im Flash: eine Zeile je Geraet "<Seriennummer> <Typ> <Adresse>"
static const char *DEVICE_FILE = "/devices.txt";

static void saveDevices() {
  String out;
  for (Device &d : devices) {
    if (!d.serial || !d.type[0] || d.addr == 0xFFFF) continue;
    out += String(d.serial) + " " + d.type + " " + d.addr + "\n";
  }
  File r = LittleFS.open(DEVICE_FILE, "r");
  if (r) {
    String old = r.readString();
    r.close();
    if (old == out) return;  // unveraendert, Flash schonen
  }
  File f = LittleFS.open(DEVICE_FILE, "w");
  if (!f) return;
  f.print(out);
  f.close();
  logMessage("Master: Ger\xC3\xA4teliste gespeichert", LOG_DEBUG);
}

static void loadDevices() {
  File f = LittleFS.open(DEVICE_FILE, "r");
  if (!f) return;
  while (f.available() && devices.size() < MAX_DEVICES) {
    String line = f.readStringUntil('\n');
    unsigned long serial = 0, addr = 0;
    char type[9] = {0};
    if (sscanf(line.c_str(), "%lu %8s %lu", &serial, type, &addr) != 3) continue;
    if (!serial || addr < 1 || addr > 254 || deviceBySerial(serial)) continue;
    devices.emplace_back();
    Device &d = devices.back();
    d.serial = serial;
    d.addr = addr;
    strlcpy(d.type, type, sizeof(d.type));
    d.dt = findType(d.type);
    d.pubDisc = true;
  }
  f.close();
  if (devices.size()) logMessage(String("Master: ") + devices.size() + " bekannte Ger\xC3\xA4te aus dem Speicher geladen");
}
static bool reloadRequested = false;
void masterReloadLists() { reloadRequested = true; }

// Kanalliste verwerfen (Datei loeschen), beim naechsten Durchgang wird sie neu geladen
static void invalidateType(DevType *t) {
  LittleFS.remove(typeFile(t->name));
  t->ready = false;
  t->spots.clear();
  t->statusTexts.clear();
  t->retryAt = 0;
  t->mismatch = 0;
  for (Device &d : devices)
    if (d.dt == t) {
      d.vals.clear();
      d.pubValues = false;
    }
}

static bool needChannelLists() {
  uint32_t now = millis();
  for (Device &d : devices)
    if (d.dt && !d.dt->ready && (int32_t)(now - d.dt->retryAt) >= 0) return true;
  return false;
}

static void startDiscovery() {
  found.clear();
  setState(ST_DISC, "Suche nach Ger\xC3\xA4ten");
  logMessage("Master: Ger\xC3\xA4tesuche");
  reqBegin(0, CMD_GET_NET_START, true, nullptr, 0, 0, 0, true, 200);
}

// ---------------------------------------------------------------- Empfang
void masterOnFrame(const uint8_t *f, size_t n) {
  if (state == ST_OFF || n < 11) return;
  uint16_t src = f[4] | (f[5] << 8);
  uint8_t ctrl = f[8], cnt = f[9], cmd = f[10];
  const uint8_t *pl = f + 11;
  size_t plen = n - 11;
  if (src == 0 || ctrl != 0x40) return;  // eigene Frames (Echo des Moduls) und Anfragen ignorieren

  if (state == ST_COLLECT && cmd == CMD_GET_NET_START && plen >= 12) {
    uint32_t serial = le32(pl);
    for (Found &x : found)
      if (x.serial == serial) return;
    Found x;
    x.serial = serial;
    x.addr = src;
    chanText(x.type, pl + 4, 8);
    found.push_back(x);
    lastFound = millis();
    return;
  }

  if (!req.active || !req.sent || req.cmd != cmd) return;
  if (req.anySrc) {
    if (plen < 4 || le32(pl) != req.serial) return;
  } else if (src != req.expectSrc) {
    return;
  }
  req.rxSrc = src;
  req.rx.insert(req.rx.end(), pl, pl + plen);
  if (req.rx.size() > MAX_CINFO) {
    req.active = false;
    req.result = -1;
    return;
  }
  if ((cmd == CMD_GET_CINFO || cmd == CMD_GET_DATA) && cnt != 0) {
    // weitere Teile mit leerer Anfrage und demselben Zaehler abholen
    req.plLen = 0;
    req.cnt = cnt;
    req.sent = false;
    req.sendAt = millis() + 80;
    req.retries = req.retriesMax;
    return;
  }
  req.active = false;
  req.result = 1;
}

// ---------------------------------------------------------------- Ablauf
static void publishStatus(Device &d, bool online) {
  if (d.online != online) {
    d.online = online;
    d.pubStatus = true;
    logMessage(String("Master: ") + d.type + " (Adresse " + d.addr + ") " + (online ? "online" : "offline"), online ? LOG_INFO : LOG_WARN);
  }
}

static bool storeChannelList(DevType *t, const std::vector<uint8_t> &data) {
  std::vector<SpotChan> spots;
  std::vector<StatusBlob> texts;
  if (!chanlistSpots(data.data(), data.size(), spots, &texts) || spots.empty()) return false;
  t->spots = spots;
  t->statusTexts = texts;
  t->ready = true;
  File f = LittleFS.open(typeFile(t->name), "w");
  if (f) {
    f.write(data.data(), data.size());
    f.close();
  }
  return true;
}

// ---------------------------------------------------------------- Parameter lesen
// Auf Wunsch aus der Weboberflaeche, nur Lesen. Der Master fragt sie zwischen zwei Abfragerunden ab.
static uint32_t paramRequest = 0;      // Seriennummer, 0 = keine Anfrage
static uint32_t paramSerial = 0;       // Geraet, das gerade gelesen wird
static String paramStatus = "";        // Ergebnistext fuer die Weboberflaeche
static uint32_t paramStatusSerial = 0;

void masterReadParams(uint32_t serial) {
  paramRequest = serial;
  paramStatusSerial = serial;
  paramStatus = "wartet auf die n\xC3\xA4" "chste Pause zwischen den Abfragen";
}

static String jsonEsc(const char *s);

// Die Parameterliste wird nur zum Lesen kurz aus dem Flash geholt und nicht im RAM gehalten:
// der TLS-Aufbau fuer Update und MQTT braucht einen grossen zusammenhaengenden Speicherblock.
static bool loadParamList(const char *type, std::vector<SpotChan> &p, std::vector<StatusBlob> &tx) {
  File f = LittleFS.open(typeFile(type), "r");
  if (!f) return false;
  std::vector<uint8_t> data(f.size());
  f.read(data.data(), data.size());
  f.close();
  return chanlistParams(data.data(), data.size(), p, &tx) && p.size();
}

static String paramFile(uint32_t serial) { return String("/p_") + serial + ".json"; }

// Einheit aus der Kanalliste: Latin-1-Zeichen (z. B. 0xB0 fuer Grad) nach UTF-8, "grdC" als Grad Celsius
static String paramUnit(const char *u) {
  if (!strcmp(u, "grdC")) return "\xC2\xB0" "C";
  if (!strcmp(u, "grd")) return "\xC2\xB0";
  String o;
  for (const uint8_t *p = (const uint8_t *)u; *p; p++) {
    if (*p < 0x80) o += (char)*p;
    else {
      o += (char)(0xC0 | (*p >> 6));
      o += (char)(0x80 | (*p & 0x3F));
    }
  }
  return o;
}

// Ganze Zahlen ohne Exponent (Seriennummern, 4294967295), sonst 6 gueltige Stellen
static void fmtNum(char *b, size_t n, double v) {
  if (v == floor(v) && fabs(v) < 1e12) snprintf(b, n, "%.0f", v);
  else snprintf(b, n, "%g", v);
}

static String paramItem(const SpotChan &c, double val, const std::string &arr, const std::vector<StatusBlob> &texts, size_t k) {
  char vb[32] = "", mn[32] = "", mx[32] = "";
  String text;
  if (arr.length()) {
    text = arr.c_str();
  } else if (c.kind == CH_STATUS) {
    std::string s;
    for (const StatusBlob &b : texts)
      if (b.spot == k && statusTextAt(b.text, (unsigned)val, s)) text = s.c_str();
    snprintf(vb, sizeof(vb), "%.0f", val);
  } else {
    fmtNum(vb, sizeof(vb), val);
    if (c.kind == CH_ANALOG) {
      fmtNum(mn, sizeof(mn), (double)c.gain);
      fmtNum(mx, sizeof(mx), (double)c.offset);
    }
  }
  return String("{\"n\":\"") + jsonEsc(c.name) + "\",\"v\":\"" + vb + "\",\"t\":\"" + jsonEsc(text.c_str()) +
         "\",\"u\":\"" + jsonEsc(paramUnit(c.unit).c_str()) + "\",\"min\":\"" + mn + "\",\"max\":\"" + mx + "\"}";
}

static void parseParams(Device &d) {
  const std::vector<uint8_t> &r = req.rx;
  if (r.size() < PARAM_HEADER || le16(r.data()) != 0x040F) {
    paramStatus = "Antwort nicht erkannt";
    return;
  }
  std::vector<SpotChan> params;
  std::vector<StatusBlob> texts;
  if (!loadParamList(d.type, params, texts)) {
    paramStatus = "Keine Parameterliste f\xC3\xBCr dieses Ger\xC3\xA4t";
    return;
  }
  File out = LittleFS.open(paramFile(d.serial), "w");
  if (!out) {
    paramStatus = "Speichern nicht m\xC3\xB6glich";
    return;
  }
  size_t pos = PARAM_HEADER;
  bool ok = true;
  for (size_t i = 0; i < params.size() && ok; i++) {
    double v = 0;
    std::string arr;
    ok = paramValue(params[i], r.data(), r.size(), pos, v, &arr);
    if (ok) {
      if (i) out.print(',');
      out.print(paramItem(params[i], v, arr, texts, i));
    }
  }
  out.close();
  if (!ok || pos != r.size()) {
    LittleFS.remove(paramFile(d.serial));
    paramStatus = String("Antwort passt nicht zur Kanalliste (") + r.size() + " Byte, erwartet " + (ok ? pos : 0) + ")";
    logMessage(String("Master: Parameter von ") + d.type + ": " + paramStatus, LOG_WARN);
    return;
  }
  d.paramAt = millis();
  paramStatus = "";
  logMessage(String("Master: ") + params.size() + " Parameter von " + d.type + " gelesen");
}

double channelOffset(uint32_t serial, const char *channel) {
  const String &s = config.energyOffsets;
  String key = String(serial) + "/" + channel + "=";
  String legacy = String(serial) + "=";  // fruehere Form: nur E-Total
  bool isEtotal = !strcmp(channel, "E-Total");
  int i = 0;
  while (i < (int)s.length()) {
    int e = s.indexOf(';', i);
    if (e < 0) e = s.length();
    if (s.startsWith(key, i)) return s.substring(i + key.length(), e).toDouble();
    if (isEtotal && s.startsWith(legacy, i)) return s.substring(i + legacy.length(), e).toDouble();
    i = e + 1;
  }
  return 0;
}

uint32_t publishSerial(uint32_t serial) {
  const String &s = config.serialMap;
  String key = String(serial) + "=";
  int i = 0;
  while (i < (int)s.length()) {
    int e = s.indexOf(';', i);
    if (e < 0) e = s.length();
    if (s.startsWith(key, i)) {
      uint32_t v = strtoul(s.c_str() + i + key.length(), nullptr, 10);
      return v ? v : serial;
    }
    i = e + 1;
  }
  return serial;
}

void masterRepublish() {
  for (Device &d : devices) d.pubDisc = d.pubValues = d.pubStatus = true;
}

static bool offsetChannel(const SpotChan &c) {
  // Nur Zaehler, die nach einem Geraetetausch fortgeschrieben werden sollen (keine Ereignis-,
  // Fehler- oder Schreibzaehler, keine Seriennummern, keine absoluten Lebensdauerwerte)
  static const char *const names[] = {"E-Total",     "E-Total DC",   "h-Total",     "h-On",       "Netz-Ein",
                                      "h-Total DC",  "Betr.-Ein DC", "Anz. Einsch. DC", "Mt.TotOpTmh", "Mt.TotTmh",
                                      "Op.GriSwCnt"};
  if (c.kind != CH_COUNTER) return false;
  for (const char *n : names)
    if (!strcmp(c.name, n)) return true;
  return false;
}

void masterOffsetChannels(uint32_t serial, std::vector<std::pair<String, String>> &out) {
  Device *d = deviceBySerial(serial);
  if (!d || !d->dt) return;
  for (const SpotChan &c : d->dt->spots)
    if (offsetChannel(c)) out.emplace_back(String(c.name), paramUnit(c.unit));
}

void masterDevices(std::vector<std::pair<uint32_t, String>> &out) {
  for (const Device &d : devices) out.emplace_back(d.serial, String(d.type));
}

static void parseData(Device &d) {
  const std::vector<uint8_t> &r = req.rx;
  DevType *t = d.dt;
  if (r.size() < SPOT_HEADER || le16(r.data()) != 0x090F) return;
  std::vector<double> vals(t->spots.size());
  size_t pos = SPOT_HEADER;
  bool ok = true;
  for (size_t i = 0; i < t->spots.size() && ok; i++) ok = spotValue(t->spots[i], r.data(), r.size(), pos, vals[i]);
  // Passt die Laenge nicht genau zur Kanalliste, ist die gespeicherte Liste vermutlich falsch
  // (anderer Stand der Geraetesoftware): nach zwei Antworten hintereinander neu laden.
  if (!ok || pos != r.size()) {
    logMessage(String("Master: Antwort von ") + d.type + " passt nicht zur Kanalliste (" + r.size() + " Byte, erwartet " +
               (ok ? pos : 0) + ")", LOG_WARN);
    if (++t->mismatch >= 2) {
      logMessage(String("Master: Kanalliste ") + t->name + " wird verworfen und neu geladen", LOG_WARN);
      reloadTypes.push_back(t);
    }
    return;
  }
  t->mismatch = 0;
  if (config.energyOffsets.length())
    for (size_t i = 0; i < t->spots.size(); i++)
      if (offsetChannel(t->spots[i])) vals[i] += channelOffset(d.serial, t->spots[i].name);
  d.vals.swap(vals);
  d.lastOk = millis();
  d.fails = 0;
  d.polls++;
  d.pubValues = true;
  publishStatus(d, true);
}

void masterBegin() {
  if (!config.master) {
    stateText = "aus (Sniffer)";
    return;
  }
  LittleFS.begin(true);
  devices.reserve(MAX_DEVICES);
  loadDevices();
  configTime(0, 0, "pool.ntp.org", "time.google.com");
  logMessage("Master: gestartet, nur ein Master darf am Bus sein");
  startDiscovery();
}

static void nextDevicePoll() {
  uint32_t now = millis();
  while (pollIdx < devices.size()) {
    Device &d = devices[pollIdx];
    bool due = d.online || (int32_t)(now - d.nextTry) >= 0;
    if (d.dt && d.dt->ready && due) {
      uint8_t t[4] = {0, 0, 0, 0};
      uint32_t ts = unixNow();
      for (int i = 0; i < 4; i++) t[i] = ts >> (8 * i);
      polledInRound = true;
      setState(ST_SYN, String("Abfrage ") + d.type);
      reqBegin(0, CMD_SYN_ONLINE, true, t, 4, 0, 0, true, 100);
      return;
    }
    pollIdx++;
  }
  // Runde fertig
  setState(ST_PAUSE, "Pause bis zur n\xC3\xA4" "chsten Runde");
  pauseUntil = roundStart + config.interval * 1000UL;
  if ((int32_t)(pauseUntil - now) < 0) pauseUntil = now;
  // Nachts sind alle Geraete offline und nur alle 2 Minuten faellig: keine Leerlaufschleife bei Intervall 0
  if (!polledInRound && (int32_t)(pauseUntil - now) < 1000) pauseUntil = now + 1000;
}

// Adressen planen: Jedes Geraet mit gueltiger, eindeutiger Adresse behaelt sie.
// Nur unadressierte (0xFFFF) oder doppelte bekommen die niedrigste Adresse, die
// weder bei gefundenen noch bei bekannten (evtl. gerade nicht erreichbaren) Geraeten belegt ist.
static void planAddresses() {
  usedAddr.clear();
  wantAddr.assign(found.size(), 0);
  auto taken = [&](uint16_t a) { return std::find(usedAddr.begin(), usedAddr.end(), a) != usedAddr.end(); };
  for (size_t i = 0; i < found.size(); i++) {
    uint16_t a = found[i].addr;
    if (a >= 1 && a <= 254 && !taken(a)) {
      wantAddr[i] = a;
      usedAddr.push_back(a);
    }
  }
  for (Device &d : devices) {  // bekannte Geraete, die jetzt nicht antworten
    bool inFound = false;
    for (Found &f : found)
      if (f.serial == d.serial) inFound = true;
    if (!inFound && d.addr >= 1 && d.addr <= 254 && !taken(d.addr)) usedAddr.push_back(d.addr);
  }
  for (size_t i = 0; i < found.size(); i++) {
    if (wantAddr[i]) continue;
    uint16_t a = 1;
    while (taken(a)) a++;
    wantAddr[i] = a;
    usedAddr.push_back(a);
  }
}

void masterLoop() {
  if (state == ST_OFF) return;
  reqLoop();
  uint32_t now = millis();
  switch (state) {
    case ST_DISC:
      if (!req.active) {
        collectStart = lastFound = now;
        setState(ST_COLLECT, "Suche nach Ger\xC3\xA4ten");
      }
      break;
    case ST_COLLECT:
      if ((now - lastFound > 5000 && now - collectStart > 6000) || now - collectStart > 15000) {
        lastDiscovery = now;
        std::sort(found.begin(), found.end(), [](const Found &a, const Found &b) { return a.serial < b.serial; });
        logMessage(String("Master: ") + found.size() + " Ger\xC3\xA4te gefunden");
        if (found.empty() && !devices.empty()) {
          setState(ST_CINFO, "Kanallisten pr\xC3\xBC" "fen");  // bekannte Ger\xC3\xA4te weiter abfragen
        } else if (found.empty()) {
          setState(ST_PAUSE, "keine Ger\xC3\xA4te gefunden, neuer Versuch in 60 s");
          pauseUntil = now + 60000;
          discoverRequested = true;
        } else {
          addrIdx = 0;
          planAddresses();
          setState(ST_ADDR, "Adressen vergeben");
        }
      }
      break;
    case ST_ADDR:
      if (req.active) break;
      if (req.result != 0 && addrIdx > 0) {
        // Ergebnis des vorigen CFG_NETADR
        Found &f = found[addrIdx - 1];
        Device *d = deviceBySerial(f.serial);
        if (d) {
          d->addr = req.result == 1 ? req.rxSrc : f.addr;
        }
        req.result = 0;
      }
      if (addrIdx < found.size()) {
        Found &f = found[addrIdx++];
        uint16_t want = wantAddr[addrIdx - 1];
        Device *d = deviceBySerial(f.serial);
        if (!d) {
          if (devices.size() >= MAX_DEVICES) break;
          devices.emplace_back();
          d = &devices.back();
          d->serial = f.serial;
          strlcpy(d->type, f.type, sizeof(d->type));
          d->pubDisc = true;
        }
        d->addr = f.addr;
        uint8_t pl[6];
        for (int i = 0; i < 4; i++) pl[i] = f.serial >> (8 * i);
        pl[4] = want & 0xFF;
        pl[5] = want >> 8;
        reqBegin(0, CMD_CFG_NETADR, true, pl, 6, 2000, 2, false, 200);
        req.anySrc = true;
        req.serial = f.serial;
        logMessage(String("Master: ") + f.type + " gefunden bei Adresse " + f.addr + ", setze " + want, LOG_DEBUG);
      } else {
        saveDevices();
        setState(ST_CINFO, "Kanallisten pr\xC3\xBC" "fen");
      }
      break;
    case ST_CINFO: {
      if (req.active) break;
      if (cinfoDev) {  // Ergebnis der letzten Anfrage auswerten
        Device *dd = cinfoDev;
        cinfoDev = nullptr;
        if (req.result == 1 && storeChannelList(dd->dt, req.rx)) {
          logMessage(String("Master: Kanalliste ") + dd->type + " geladen: " + dd->dt->spots.size() + " Momentwerte");
          for (Device &x : devices)
            if (x.dt == dd->dt) x.pubDisc = true;
        } else {
          logMessage(String("Master: Kanalliste ") + dd->type + " konnte nicht gelesen werden", LOG_ERROR);
          dd->dt->retryAt = now + 10 * 60000UL;
        }
        req.result = 0;
      }
      Device *todo = nullptr;
      for (Device &d : devices) {
        if (!d.dt) d.dt = findType(d.type);
        if (!todo && !d.dt->ready && (int32_t)(now - d.dt->retryAt) >= 0) todo = &d;
      }
      if (todo) {
        cinfoDev = todo;
        setState(ST_CINFO, String("Kanalliste laden: ") + todo->type);
        logMessage(String("Master: lade Kanalliste ") + todo->type + " (dauert bei 1200 Baud einige Minuten)");
        req.rx.reserve(20000);
        reqBegin(todo->addr, CMD_GET_CINFO, false, nullptr, 0, 6000, 3, false, 100);
      } else {
        roundStart = now;
        polledInRound = false;
        pollIdx = 0;
        nextDevicePoll();
      }
      break;
    }
    case ST_SYN:
      if (!req.active) {
        pauseUntil = now + 1000;  // die Geraete brauchen etwas Zeit, die Werte einzufrieren
        setState(ST_SYNWAIT, stateText);
      }
      break;
    case ST_SYNWAIT:
      if ((int32_t)(now - pauseUntil) >= 0) {
        Device &d = devices[pollIdx];
        const uint8_t pl[3] = {0x0F, 0x09, 0x00};
        setState(ST_DATA, stateText);
        reqBegin(d.addr, CMD_GET_DATA, false, pl, 3, 4000, d.online ? 2 : 0, false, 0);
      }
      break;
    case ST_DATA:
      if (!req.active) {
        Device &d = devices[pollIdx];
        if (req.result == 1) {
          parseData(d);
        } else {
          d.fails++;
          d.timeouts++;
          if (d.online) publishStatus(d, false);
          d.nextTry = now + OFFLINE_RETRY_MS;
        }
        pollIdx++;
        nextDevicePoll();
      }
      break;
    case ST_PARAM:
      if (!req.active) {
        Device *pd = deviceBySerial(paramSerial);
        if (req.result == 1 && pd) {
          parseParams(*pd);
        } else {
          paramStatus = "keine Antwort vom Ger\xC3\xA4t";
        }
        setState(ST_PAUSE, "Pause");
        pauseUntil = now;
      }
      break;
    case ST_PAUSE:
      if ((int32_t)(now - pauseUntil) >= 0) {
        if (reloadRequested) {
          reloadRequested = false;
          for (DevType *t : types) invalidateType(t);
        }
        for (DevType *t : reloadTypes) invalidateType(t);
        reloadTypes.clear();
        if (forgetRequested) {
          forgetRequested = false;
          devices.clear();
          LittleFS.remove(DEVICE_FILE);
          logMessage("Master: Ger\xC3\xA4teliste geleert");
          discoverRequested = true;
        }
        if (needChannelLists()) {
          setState(ST_CINFO, "Kanallisten pr\xC3\xBC" "fen");
          break;
        }
        if (paramRequest) {
          Device *pd = deviceBySerial(paramRequest);
          paramRequest = 0;
          if (!pd || !pd->dt || !pd->dt->ready) {
            paramStatus = "Keine Parameterliste f\xC3\xBCr dieses Ger\xC3\xA4t";
          } else {
            paramSerial = pd->serial;
            const uint8_t pl[3] = {0x0F, 0x04, 0x00};
            setState(ST_PARAM, String("Parameter lesen: ") + pd->type);
            paramStatus = "wird gelesen";
            reqBegin(pd->addr, CMD_GET_DATA, false, pl, 3, 6000, 2, false, 100);
            break;
          }
        }
        if (discoverRequested || (config.discMin && now - lastDiscovery > config.discMin * 60000UL)) {
          discoverRequested = false;
          startDiscovery();
        } else {
          roundStart = now;
          polledInRound = false;
          pollIdx = 0;
          nextDevicePoll();
        }
      }
      break;
    default:
      break;
  }
}

String masterState() { return stateText; }

static String jsonEsc(const char *s) {
  String o;
  for (; *s; s++) {
    if (*s == '"' || *s == '\\') o += '\\';
    if ((uint8_t)*s >= 0x20) o += *s;
  }
  return o;
}

String paramsJson(uint32_t serial) {
  Device *d = deviceBySerial(serial);
  if (!d) return "{\"status\":\"Ger\xC3\xA4t unbekannt\",\"list\":[]}";
  String j = "{\"type\":\"" + jsonEsc(d->type) + "\",\"status\":\"" + jsonEsc(paramStatusSerial == serial ? paramStatus.c_str() : "") +
             "\",\"age\":" + String(d->paramAt ? (long)((millis() - d->paramAt) / 1000) : -1L) + ",\"list\":[";
  if (d->paramAt) {
    File f = LittleFS.open(paramFile(serial), "r");
    if (f) {
      j.reserve(j.length() + f.size() + 4);
      j += f.readString();
      f.close();
    }
  }
  return j + "]}";
}

String devicesJson() {
  String j = "[";
  for (size_t i = 0; i < devices.size(); i++) {
    Device &d = devices[i];
    if (i) j += ',';
    j += "{\"addr\":" + String(d.addr) + ",\"serial\":" + String(d.serial) + ",\"type\":\"" + jsonEsc(d.type) +
         "\",\"online\":" + (d.online ? "true" : "false") + ",\"age\":" +
         String(d.lastOk ? (long)((millis() - d.lastOk) / 1000) : -1L) + ",\"vals\":[";
    bool first = true;
    if (d.dt && d.vals.size() == d.dt->spots.size()) {
      for (size_t k = 0; k < d.vals.size(); k++) {
        const SpotChan &c = d.dt->spots[k];
        if (!spotWanted(c, config.level)) continue;
        char buf[24];
        const char *unit = formatSpot(c, d.vals[k], buf, sizeof(buf));
        if (!first) j += ',';
        first = false;
        j += String("{\"n\":\"") + jsonEsc(c.name) + "\",\"v\":\"" + buf + "\",\"u\":\"" + jsonEsc(unit) + "\"}";
      }
    }
    j += "]}";
  }
  return j + "]";
}
