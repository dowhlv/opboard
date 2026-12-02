// ─────────────────────────────────────────────────────────────────────────────
// net.cpp — Wi-Fi + HTTP. Nothing in here draws or reads the dial.
//
// Requests are plain blocking HTTP calls with short timeouts. On the office
// LAN a GET takes a few tens of milliseconds, so the UI never notices; when
// the Pi is down a call gives up after ~2 s and the screen shows "Offline".
// ─────────────────────────────────────────────────────────────────────────────
#include "net.h"
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>

static const uint32_t CONNECT_TIMEOUT_MS  = 2000;  // TCP connect to the Pi
static const uint32_t RESPONSE_TIMEOUT_MS = 2500;  // waiting for the reply
static const uint32_t WIFI_RETRY_MS       = 15000; // force a fresh join after this long offline

static uint32_t lastWifiAttempt = 0;

void netBegin(int opNum) {
  // Hostname shows up in the router's client list, e.g. "opdial-3".
  String host = "opdial-" + String(opNum);
  WiFi.setHostname(host.c_str());
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);          // modem sleep adds latency to every request
  WiFi.setAutoReconnect(true);   // ESP-IDF rejoins on its own after most drops
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  lastWifiAttempt = millis();
}

void netMaintain() {
  if (WiFi.status() == WL_CONNECTED) return;
  // Auto-reconnect usually handles it; if we've still been offline for a
  // while (AP rebooted, bad state), tear down and join again from scratch.
  if (millis() - lastWifiAttempt > WIFI_RETRY_MS) {
    Serial.println("[wifi] still disconnected — rejoining");
    WiFi.disconnect();
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
    lastWifiAttempt = millis();
  }
}

bool netConnected() { return WiFi.status() == WL_CONNECTED; }

String netIp() { return netConnected() ? WiFi.localIP().toString() : String(""); }

// ── Time (NTP) ────────────────────────────────────────────────────────────────
// Dim/sleep scheduling needs a real wall clock. ESP32's SNTP client is async
// and keeps retrying on its own once started — configTzTime() just has to be
// called once; it doesn't need Wi-Fi to already be connected.
static const char* NTP_SERVER = "pool.ntp.org";
static const char* TZ_STRING  = "PST8PDT,M3.2.0,M11.1.0";

void timeBegin() {
  configTzTime(TZ_STRING, NTP_SERVER);
}

// time(nullptr) stays small (seconds since 1970, pre-sync default) until
// SNTP actually lands a reply. ~2020-09-13 is comfortably past any firmware
// build date and comfortably before any real synced time, so it's a safe
// one-sided threshold with no risk of a false positive.
bool timeSynced() {
  return time(nullptr) > 1600000000;
}

int nowMinuteOfDay() {
  time_t now = time(nullptr);
  struct tm t;
  localtime_r(&now, &t);
  return t.tm_hour * 60 + t.tm_min;
}

// Fills `out` from the JSON shape returned by both GET and POST.
static bool parseOpJson(const String& body, OpData& out) {
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, body);
  if (err) {
    Serial.printf("[api] bad JSON: %s\n", err.c_str());
    return false;
  }
  OpData d;
  d.op      = doc["op"] | 0;
  d.enabled = doc["enabled"] | false;
  JsonVariant prov = doc["provider"];
  d.hasProvider = !prov.isNull();
  if (d.hasProvider) d.provider = prov.as<String>();
  d.status = doc["status"] | "awaiting";
  for (JsonVariant t : doc["apptTypes"].as<JsonArray>()) {
    d.apptTypes.push_back(t.as<String>());
  }
  for (JsonObject s : doc["statuses"].as<JsonArray>()) {
    StatusDef sd;
    sd.key   = s["key"]   | "";
    sd.label = s["label"] | "";
    sd.abbr  = s["abbr"]  | "";
    if (sd.key.length()) d.statuses.push_back(sd);
  }
  // d.deviceDisplay's member defaults (op_data.h) ARE the older-server
  // fallback — any field missing from the JSON (or the whole object missing)
  // leaves that member at its default via the `|` operator below.
  JsonVariant dd = doc["deviceDisplay"];
  d.deviceDisplay.sleepStart          = dd["sleepStart"]          | d.deviceDisplay.sleepStart;
  d.deviceDisplay.sleepEnd            = dd["sleepEnd"]            | d.deviceDisplay.sleepEnd;
  d.deviceDisplay.idleDimSeconds      = dd["idleDimSeconds"]      | d.deviceDisplay.idleDimSeconds;
  d.deviceDisplay.dimBrightnessPct    = dd["dimBrightnessPct"]    | d.deviceDisplay.dimBrightnessPct;
  d.deviceDisplay.wakeDurationSeconds = dd["wakeDurationSeconds"] | d.deviceDisplay.wakeDurationSeconds;
  d.deviceDisplay.wakeOnStatusChange  = dd["wakeOnStatusChange"]  | d.deviceDisplay.wakeOnStatusChange;
  d.serverMinuteOfDay = doc["serverMinuteOfDay"] | -1;
  out = d;
  return true;
}

static String opUrl(int opNum) {
  return String(SERVER_BASE_URL) + "/api/op/" + String(opNum);
}

GetResult apiGetOp(int opNum, OpData& out) {
  if (!netConnected()) return GetResult::Failed;
  HTTPClient http;
  http.setConnectTimeout(CONNECT_TIMEOUT_MS);
  http.setTimeout(RESPONSE_TIMEOUT_MS);
  http.setReuse(false);
  if (!http.begin(opUrl(opNum))) return GetResult::Failed;

  int code = http.GET();
  GetResult result = GetResult::Failed;
  if (code == 404) {
    result = GetResult::NotFound;
  } else if (code == 200) {
    if (parseOpJson(http.getString(), out)) result = GetResult::Ok;
  } else {
    Serial.printf("[api] GET failed: %d %s\n", code, http.errorToString(code).c_str());
  }
  http.end();
  return result;
}

PostResult apiSetStatus(int opNum, const String& key, OpData& out) {
  if (!netConnected()) return PostResult::Failed;
  HTTPClient http;
  http.setConnectTimeout(CONNECT_TIMEOUT_MS);
  http.setTimeout(RESPONSE_TIMEOUT_MS);
  http.setReuse(false);
  if (!http.begin(opUrl(opNum) + "/status")) return PostResult::Failed;
  http.addHeader("Content-Type", "application/json");

  JsonDocument req;
  req["status"] = key;
  String payload;
  serializeJson(req, payload);

  int code = http.POST(payload);
  String body = (code > 0) ? http.getString() : String("");
  http.end();

  if (code == 200) {
    return parseOpJson(body, out) ? PostResult::Ok : PostResult::Failed;
  }
  if (code == 409) {
    JsonDocument err;
    if (!deserializeJson(err, body)) {
      const char* e = err["error"] | "";
      if (strcmp(e, "no_provider") == 0) return PostResult::NoProvider;
      if (strcmp(e, "op_inactive") == 0) return PostResult::OpInactive;
    }
  }
  Serial.printf("[api] POST failed: %d %s\n", code, body.c_str());
  return PostResult::Failed;
}
