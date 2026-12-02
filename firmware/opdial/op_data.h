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

// Mirrors the JSON payload of GET /api/op/:num (and the POST response).
struct OpData {
  int    op = 0;
  bool   enabled = false;
  bool   hasProvider = false;     // false when "provider" is null
  String provider;
  String status;                  // current status key, e.g. "dirty"
  std::vector<String> apptTypes;
  std::vector<StatusDef> statuses; // in server order; 'inactive' never included
};

// Same as statusLabel() in device.html: abbr, else label, else the raw key.
inline String statusLabelFor(const OpData& d, const String& key) {
  for (const auto& s : d.statuses) {
    if (s.key == key) return s.abbr.length() ? s.abbr : s.label;
  }
  return key;
}
