// ═════════════════════════════════════════════════════════════════════════════
// OpDial — per-operatory status controller for Opboard (M5Stack Dial v1.1)
//
// Firmware port of public/device.html (the browser simulator at /device/:num).
// That file is the reference for behavior and look; if the two ever disagree,
// the simulator is right and this should be changed to match.
//
// Files in this sketch:
//   opdial.ino        ← you are here: setup(), loop(), input + state machine
//   net.h / net.cpp   Wi-Fi and the two HTTP calls (GET op, POST status)
//   ui.h / ui.cpp     all drawing (one off-screen sprite, pushed per frame)
//   op_data.h         the API payload as a C++ struct
//   fonts_dmsans.h    generated font data (tools/make_fonts.py) — don't edit
//   config.h          YOUR Wi-Fi + server settings (copy config.example.h)
//
// Controls (same as the simulator's buttons):
//   Press           idle → open status menu; in menu → choose highlighted row
//   Tap screen      same as Press, anywhere on the screen (TOUCH_ENABLED in config.h)
//   Turn            idle → open status menu (first click only, doesn't move
//                   the highlight); in menu → move the wheel
//   Hold 5 seconds  open the op-number picker (to move a Dial to another room)
//                   — physical button only; tapping can't trigger the hold
// ═════════════════════════════════════════════════════════════════════════════
#include <M5Dial.h>
#include <Preferences.h>
#include "op_data.h"
#include "net.h"
#include "ui.h"

// ── Timings (ms) — values from device.html ──────────────────────────────────
static const uint32_t POLL_MS           = 2000;   // setInterval(poll, 2000)
static const uint32_t MENU_TIMEOUT_MS   = 10000;  // menuTimer
static const uint32_t TRANSIENT_MS      = 1500;   // "✓ Dirty" / error flash
static const uint32_t SLIDE_MS          = 150;    // animateMenuTo duration
static const uint32_t HOLD_FOR_PICKER   = 5000;   // hold button → op picker
static const uint32_t PICKER_TIMEOUT_MS = 30000;  // picker gives up (if an op is already set)
static const uint32_t BOOT_GRACE_MS     = 10000;  // show "Loading…" (not "Offline") while Wi-Fi first joins

// ── State (mirrors the `let` variables at the top of device.html) ───────────
static Preferences prefs;
static int      opNum = 0;              // 0 = not chosen yet → picker on boot

static OpData   data;                   // last successful GET payload
static bool     hasData   = false;
static bool     offline   = false;      // GET itself is failing; keep retrying
static bool     unknownOp = false;      // GET returned 404

static bool     menuOpen = false;
static std::vector<MenuItem> menuItems; // [← Back, ...statuses]
static long     menuAbsIndex = 0;       // unbounded logical position (no wrap jump)
static float    menuScroll   = 0;       // animated visual position
static bool     sliding = false;
static float    slideFrom = 0;
static uint32_t slideStart = 0;
static uint32_t menuLastInput = 0;
static uint32_t menuClosedAt  = 0;      // last time the menu closed or a status saved

static bool     transientOn = false;    // "✓ Dirty" / "No Provider" / "Error"
static String   transientText;
static uint32_t transientColor = 0;
static bool     transientCheck = false;
static uint32_t transientUntil = 0;

static bool     pickerOn = false;       // op-number picker screen
static int      pickerValue = 1;
static uint32_t pickerLastInput = 0;

static uint32_t lastPoll = 0;
static bool     pollNow = true;
static bool     dirty = true;           // something changed → redraw
static long     encoderLast = 0;

// ── Small helpers ───────────────────────────────────────────────────────────
static long wrapIndex(long i, long n) { return ((i % n) + n) % n; }

// Turns raw encoder counts into whole detent "clicks" (+ = clockwise).
static int readEncoderSteps() {
  long raw = M5Dial.Encoder.read();
  long delta = raw - encoderLast;
  int steps = delta / ENCODER_COUNTS_PER_DETENT;   // truncates toward zero
  encoderLast += (long)steps * ENCODER_COUNTS_PER_DETENT;
  return ENCODER_REVERSE ? -steps : steps;
}

static void showTransient(const String& text, uint32_t color, bool check) {
  transientOn = true;
  transientText = text;
  transientColor = color;
  transientCheck = check;
  transientUntil = millis() + TRANSIENT_MS;
  dirty = true;
}

// On the Dial the whole screen IS the button (the glass sits on the encoder's
// click switch), so pressing it produces both a button click and a touch tap
// for the same physical press. The 600 ms dedup window makes a firm press
// count once instead of opening the menu and immediately selecting a row.
// M5Unified's wasClicked() only fires for a touch that lifts within ~0.5 s
// without sliding, so wipes and a resting finger are already ignored.
static const uint32_t PRESS_DEDUP_MS = 600;
static uint32_t lastButtonClick = 0, lastTouchTap = 0;

static bool readPress() {
  uint32_t now = millis();
  bool button = M5Dial.BtnA.wasClicked();
  bool tap = false;
#if TOUCH_ENABLED
  tap = M5Dial.Touch.getDetail().wasClicked();
#endif
  if (button) {
    if (lastTouchTap && now - lastTouchTap < PRESS_DEDUP_MS) button = false;
    lastButtonClick = now;
  }
  if (tap) {
    if (M5Dial.BtnA.isPressed() || (lastButtonClick && now - lastButtonClick < PRESS_DEDUP_MS)) tap = false;
    lastTouchTap = now;
  }
  return button || tap;
}

// ── Polling (poll() in device.html) ─────────────────────────────────────────
static void poll() {
  lastPoll = millis();
  pollNow = false;
  if (!netConnected()) {
    // No Wi-Fi yet. Right after boot that's normal → keep showing "Loading…".
    if (millis() > BOOT_GRACE_MS || hasData) { offline = true; unknownOp = false; }
    dirty = true;
    return;
  }
  OpData fresh;
  switch (apiGetOp(opNum, fresh)) {
    case GetResult::Ok:
      data = fresh; hasData = true; offline = false; unknownOp = false;
      break;
    case GetResult::NotFound:
      unknownOp = true; offline = false; hasData = false;
      break;
    case GetResult::Failed:
      offline = true; unknownOp = false;   // keep the old data, like the simulator
      break;
  }
  dirty = true;
}

// ── Menu (openMenu / closeMenu / animateMenuTo / selectStatus) ──────────────
static void openMenu() {
  menuItems.clear();
  menuItems.push_back({ "__back__", "← Back" });
  for (const auto& s : data.statuses) {
    menuItems.push_back({ s.key, s.abbr.length() ? s.abbr : s.label });
  }
  long cur = 0;
  for (size_t i = 0; i < menuItems.size(); i++) {
    if (menuItems[i].key == data.status) { cur = i; break; }
  }
  menuAbsIndex = cur;
  menuScroll = cur;          // opens with the current status centered, no slide-in
  sliding = false;
  menuOpen = true;
  menuLastInput = millis();
  dirty = true;
}

static void closeMenu() {
  menuOpen = false;
  sliding = false;
  menuClosedAt = millis();   // starts the turn-to-reopen debounce
  pollNow = true;            // polling was paused; refresh right away
  dirty = true;
}

// The logical index moves instantly; the picture eases there over ~150 ms.
static void slideTo(long target) {
  (void)target;
  slideFrom = menuScroll;
  slideStart = millis();
  sliding = true;
}

static void updateSlide() {
  if (!sliding) return;
  float t = (millis() - slideStart) / (float)SLIDE_MS;
  if (t >= 1) { menuScroll = menuAbsIndex; sliding = false; }
  else {
    float eased = 1 - powf(1 - t, 3);   // ease-out cubic, same curve as the simulator
    menuScroll = slideFrom + (menuAbsIndex - slideFrom) * eased;
  }
  dirty = true;
}

static void selectStatus(const String& key) {
  menuOpen = false;
  sliding = false;
  menuClosedAt = millis();   // starts the turn-to-reopen debounce
  OpData fresh;
  switch (apiSetStatus(opNum, key, fresh)) {
    case PostResult::Ok:
      data = fresh; hasData = true;
      showTransient(statusLabelFor(data, key), statusColor(key), true);
      break;
    case PostResult::NoProvider: showTransient("No Provider", COLOR_ERROR, false); break;
    case PostResult::OpInactive: showTransient("Op Inactive", COLOR_ERROR, false); break;
    case PostResult::Failed:     showTransient("Error",       COLOR_ERROR, false); break;
  }
  lastPoll = millis();
}

// ── Input (turn / press in device.html) ─────────────────────────────────────
// First turn on the idle screen opens the menu (centered on the current
// status, same as a press) rather than being a no-op; the raw step count
// that opened it is discarded, not applied as a highlight move.
static const uint32_t TURN_OPEN_DEBOUNCE_MS = 300;

static void onTurn(int steps) {
  // Ignore turns during the 1.5 s flash — same reason onPress ignores presses.
  if (transientOn) return;
  if (offline || unknownOp || !hasData) return;
  if (!menuOpen) {
    if (!data.enabled || !data.hasProvider) return;  // no menu on overlay screens
    // Debounce: ignore turns for a short window after the menu closes or a
    // status saves, so the knob settling doesn't immediately reopen it.
    if (millis() - menuClosedAt < TURN_OPEN_DEBOUNCE_MS) return;
    openMenu();
    return;
  }
  menuLastInput = millis();
  menuAbsIndex += steps;
  slideTo(menuAbsIndex);
}

static void onPress() {
  // Ignore presses during the 1.5 s flash so a double-press can't open the
  // menu underneath it (in the simulator the menu would open hidden).
  if (transientOn) return;
  if (offline || unknownOp || !hasData) return;
  if (!menuOpen) {
    if (!data.enabled || !data.hasProvider) return;  // no menu on overlay screens
    openMenu();
    return;
  }
  menuLastInput = millis();
  const MenuItem& item = menuItems[wrapIndex(menuAbsIndex, menuItems.size())];
  if (item.key == "__back__") { closeMenu(); return; }
  selectStatus(item.key);
}

// ── Op-number picker (firmware only) ────────────────────────────────────────
static void openPicker() {
  pickerOn = true;
  pickerValue = (opNum >= 1 && opNum <= OP_PICK_MAX) ? opNum : 1;
  pickerLastInput = millis();
  menuOpen = false;
  sliding = false;
  dirty = true;
}

static void pickerInput(int steps, bool clicked) {
  if (steps) {
    pickerValue = (int)wrapIndex(pickerValue - 1 + steps, OP_PICK_MAX) + 1;
    pickerLastInput = millis();
    dirty = true;
  }
  if (clicked) {
    bool changed = (pickerValue != opNum);
    prefs.putInt("op", pickerValue);
    Serial.printf("[setup] op number saved: %d\n", pickerValue);
    if (changed) {
      // Restart so everything (incl. the Wi-Fi hostname "opdial-N") starts
      // clean for the new op. Takes ~2 seconds.
      delay(100);
      ESP.restart();
    }
    pickerOn = false;
    pollNow = true;
    dirty = true;
  }
  // Walked away from the picker: go back, unless no op was ever chosen.
  if (opNum > 0 && millis() - pickerLastInput > PICKER_TIMEOUT_MS) {
    pickerOn = false;
    dirty = true;
  }
}

// ── Rendering (render() in device.html — same priority order) ───────────────
static void render() {
  if (pickerOn) {
    String wifi = netConnected() ? "Wi-Fi " + netIp() : String("Wi-Fi connecting…");
    uiDrawOpPicker(pickerValue, wifi);
  }
  else if (offline)          uiDrawOverlay("Offline", COLOR_OFFLINE);
  else if (unknownOp)        uiDrawOverlay("UNKNOWN OP", COLOR_UNKNOWN);
  else if (!hasData)         uiDrawOverlay("Loading…", COLOR_LOADING);
  else if (transientOn)      uiDrawTransient(transientText, transientColor, transientCheck);
  else if (!data.enabled)    uiDrawOverlay("Inactive", COLOR_INACTIVE);
  else if (!data.hasProvider) uiDrawOverlay("Awaiting Assignment", statusColor("awaiting"));
  else if (menuOpen)         uiDrawMenu(menuItems, menuScroll, statusColor(data.status));
  else                       uiDrawIdle(data);
  uiPresent();
}

// ═════════════════════════════════════════════════════════════════════════════
void setup() {
  auto cfg = M5.config();          // also starts Serial at 115200
  M5Dial.begin(cfg, true, false);  // encoder on, RFID reader off
  M5Dial.BtnA.setHoldThresh(HOLD_FOR_PICKER);

  uiBegin(BACKLIGHT_BRIGHTNESS);

  prefs.begin("opdial", false);    // small key/value store in flash; survives power-off and re-flashing
  opNum = prefs.getInt("op", 0);
  Serial.printf("\n[boot] OpDial — op %d, server %s\n", opNum, SERVER_BASE_URL);

  encoderLast = M5Dial.Encoder.read();
  netBegin(opNum);

  if (opNum < 1) openPicker();     // brand-new unit: choose its op first
  render();
}

void loop() {
  M5Dial.update();                 // reads the button
  netMaintain();                   // Wi-Fi watchdog

  int  steps   = readEncoderSteps();
  bool clicked = readPress();                // button click OR a deduped touch tap
  bool held    = M5Dial.BtnA.wasHold();      // fires once after 5 s

  if (pickerOn) {
    pickerInput(steps, clicked);
    static uint32_t lastPickerDraw = 0;      // refresh the Wi-Fi line once a second
    if (millis() - lastPickerDraw > 1000) { lastPickerDraw = millis(); dirty = true; }
  } else {
    if (held) openPicker();
    else {
      if (steps) onTurn(steps);
      if (clicked) onPress();
    }

    if (menuOpen && millis() - menuLastInput > MENU_TIMEOUT_MS) closeMenu();
    if (transientOn && (long)(millis() - transientUntil) >= 0) { transientOn = false; dirty = true; }
    updateSlide();

    // Poll every 2 s, paused while the menu is open.
    if (!menuOpen && (pollNow || millis() - lastPoll >= POLL_MS)) poll();
  }

  if (dirty) { dirty = false; render(); }
  if (!sliding) delay(5);          // idle: give the CPU a rest; animating: run flat out
}
