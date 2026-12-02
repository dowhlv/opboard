// ─────────────────────────────────────────────────────────────────────────────
// OpDial configuration — TEMPLATE.
//
// Copy this file to config.h (same folder) and fill in your values:
//     firmware/opdial/config.h
// config.h is gitignored so your Wi-Fi password never ends up on GitHub.
//
// The SAME config.h is used for every Dial in the office. Each unit's op
// number is picked on the device itself (first boot, or hold the button 5 s)
// and saved in the Dial's flash — you do not re-flash per room.
// ─────────────────────────────────────────────────────────────────────────────
#pragma once

// Wi-Fi — must be a 2.4 GHz network that can reach the Pi.
// (The ESP32-S3 cannot see 5 GHz networks.)
#define WIFI_SSID      "your-2.4GHz-ssid"
#define WIFI_PASSWORD  "your-wifi-password"

// Opboard server — no trailing slash.
#define SERVER_BASE_URL "http://10.55.38.220:3000"

// Highest op number offered by the on-device op picker (it wraps 1..MAX).
// The server still decides which op numbers are valid (404 → "UNKNOWN OP").
#define OP_PICK_MAX 10

// Backlight 0–255. ~150 is a little dimmer than M5Stack's default and plenty
// bright indoors. Raise it if the screen looks dull.
#define BACKLIGHT_BRIGHTNESS 150

// Rotary encoder tuning. The encoder reports several raw counts per physical
// "click". If one click moves the menu by more or less than one row, change
// COUNTS_PER_DETENT (try 4, then 2). If turning clockwise moves the wrong
// way, set ENCODER_REVERSE to 1.
#define ENCODER_COUNTS_PER_DETENT 2
#define ENCODER_REVERSE 0

// The Dial's whole screen is a touchscreen. 1 = a quick tap anywhere acts
// like a button press; slides, wipes and long/resting touches are ignored.
// 0 = button only.
#define TOUCH_ENABLED 1
