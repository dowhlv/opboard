// ─────────────────────────────────────────────────────────────────────────────
// ui.h — everything that draws. Port of the drawing half of device.html.
//
// Every screen is drawn into a 240×240 off-screen sprite and then pushed to
// the display in one go (uiPresent), so nothing ever flickers.
// ─────────────────────────────────────────────────────────────────────────────
#pragma once
#include "op_data.h"

// Status colors, same values as STATUS_COLORS in device.html (24-bit RGB).
uint32_t statusColor(const String& key);   // unknown keys → gray #888
static const uint32_t COLOR_INACTIVE  = 0x555555;
static const uint32_t COLOR_OFFLINE   = 0xf87171;
static const uint32_t COLOR_UNKNOWN   = 0xf59e0b;
static const uint32_t COLOR_LOADING   = 0x555555;
static const uint32_t COLOR_ERROR     = 0xff2020;
static const uint32_t COLOR_SETUP     = 0x60a5fa;

// One row of the menu wheel. key "__back__" is the ← Back row.
struct MenuItem {
  String key;
  String text;   // what's drawn: "← Back" or the status abbr/label
};

void uiBegin(uint8_t brightness);   // creates the sprite, loads fonts
void uiSetBrightness(uint8_t level); // runtime brightness change (dim/sleep)
void uiPresent();                    // pushes the sprite to the screen

void uiDrawIdle(const OpData& d);
void uiDrawOverlay(const String& text, uint32_t ringColor);   // "Offline", "Inactive", …
void uiDrawTransient(const String& text, uint32_t color, bool withCheck); // "✓ Dirty", "No Provider"
void uiDrawMenu(const std::vector<MenuItem>& items, float scroll, uint32_t ringColor);
void uiDrawOpPicker(int opNum, const String& wifiLine);
