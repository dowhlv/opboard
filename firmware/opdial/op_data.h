// ─────────────────────────────────────────────────────────────────────────────
// op_data.h — the data the Dial gets from GET /api/op/:num, in C++ form.
// Shared by net.cpp (fills it in) and ui.cpp / opdial.ino (read it).
// ─────────────────────────────────────────────────────────────────────────────
#pragma once
#include <Arduino.h>
#include <vector>

// Pulls in config.h with a friendly error if it hasn't been created yet.
#if __has_include("config.h")
  #include "config.h"
#else
  #error "config.h not found. Copy config.example.h to config.h in this folder and fill in your Wi-Fi details."
#endif

// Default for settings added after config.h was created — an existing
// config.h from before TOUCH_ENABLED existed still compiles, with touch on.
#ifndef TOUCH_ENABLED
  #define TOUCH_ENABLED 1
#endif

// One entry of the server's "statuses" array: { key, label, abbr }.
struct StatusDef {
  String key;
  String label;
  String abbr;
};

// The server's "deviceDisplay" object. Default member values here ARE the
// "older server" fallback — if a GET/POST response has no deviceDisplay at
// all, parseOpJson() never touches these and they stay at these defaults.
struct DeviceDisplaySettings {
  String sleepStart = "19:00";   // local America/Los_Angeles, every day
  String sleepEnd   = "07:30";
  int    idleDimSeconds      = 60;
  int    dimBrightnessPct    = 30;
  int    wakeDurationSeconds = 60;
  bool   wakeOnStatusChange  = true;
};

// Mirrors the JSON payload of GET /api/op/:num (and the POST response).
struct OpData {
  int    op = 0;
  bool   enabled = false;
  bool   hasProvider = false;     // false when "provider" is null
  String provider;
  String status;                  // current status key, e.g. "dirty"
  std::vector<String> apptTypes;
  std::vector<StatusDef> statuses; // in server order; 'inactive' never included
  DeviceDisplaySettings deviceDisplay;
  int    serverMinuteOfDay = -1;  // -1 = not sent (older server); else 0..1439, America/Los_Angeles
};

// Same as statusLabel() in device.html: abbr, else label, else the raw key.
inline String statusLabelFor(const OpData& d, const String& key) {
  for (const auto& s : d.statuses) {
    if (s.key == key) return s.abbr.length() ? s.abbr : s.label;
  }
  return key;
}
