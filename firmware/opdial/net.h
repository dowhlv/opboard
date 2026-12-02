// ─────────────────────────────────────────────────────────────────────────────
// net.h — Wi-Fi connection management and the two Opboard API calls.
// Equivalent of poll() / selectStatus()'s fetch() calls in device.html.
// ─────────────────────────────────────────────────────────────────────────────
#pragma once
#include "op_data.h"

// Start Wi-Fi (call once in setup()).
void netBegin(int opNum);

// Call every loop(): notices a dropped connection and reconnects.
void netMaintain();

// True when associated with the access point and holding an IP address.
bool netConnected();

// e.g. "10.55.38.57", or "" when not connected. Shown on the op-picker screen.
String netIp();

// Starts NTP sync against TZ_STRING/NTP_SERVER (net.cpp). Call once in
// setup(), after netBegin() — syncing is async and keeps retrying on its own
// once Wi-Fi is up; this just has to be called once.
void timeBegin();

// True once NTP has actually synced. False forever if it never has (no
// internet route to the NTP server, etc.) — callers must fail safe on false.
bool timeSynced();

// Local minute-of-day (0..1439) from the synced NTP clock. Only meaningful
// when timeSynced() is true.
int nowMinuteOfDay();

// GET /api/op/:num
enum class GetResult { Ok, NotFound, Failed };
GetResult apiGetOp(int opNum, OpData& out);

// POST /api/op/:num/status  { "status": key }
enum class PostResult { Ok, NoProvider, OpInactive, Failed };
PostResult apiSetStatus(int opNum, const String& key, OpData& out);
