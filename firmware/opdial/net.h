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

// GET /api/op/:num
enum class GetResult { Ok, NotFound, Failed };
GetResult apiGetOp(int opNum, OpData& out);

// POST /api/op/:num/status  { "status": key }
enum class PostResult { Ok, NoProvider, OpInactive, Failed };
PostResult apiSetStatus(int opNum, const String& key, OpData& out);
