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
//
// Display power: FULL -> (idle) -> DIM during the day; FULL -> (idle) -> off
// (SLEEP) during the configured sleepStart..sleepEnd window. Any input wakes
// to FULL and acts normally — EXCEPT the first input after SLEEP, which only
// wakes the screen (see updateDisplayPower() / the wokeFromSleep check below).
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

// ── Display power (dim/sleep) ───────────────────────────────────────────────
enum class DisplayPower { Full, Dim, Sleep };
static DisplayPower displayPower = DisplayPower::Full;
static uint32_t lastActivityAt = 0;     // last turn/press/touch, or a wakeOnStatusChange
static bool     lastStatusKnown = false; // guards the very first poll from a false "changed"
static String   lastStatusSeen;

// Fallback wall clock when NTP hasn't synced: the last serverMinuteOfDay the
// Pi sent (America/Los_Angeles), extrapolated forward by elapsed millis().
static int      lastServerMinuteOfDay = -1;
static uint32_t lastServerMinuteAt    = 0;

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

// ── Display power (dim/sleep) ───────────────────────────────────────────────
// "HH:MM" -> minutes since midnight; fallback on anything malformed.
static int parseHHMM(const String& s, int fallback) {
  int colon = s.indexOf(':');
  if (colon < 1) return fallback;
  int h = s.substring(0, colon).toInt();
  int m = s.substring(colon + 1).toInt();
  if (h < 0 || h > 23 || m < 0 || m > 59) return fallback;
  return h * 60 + m;
}

static bool inSleepWindow(const DeviceDisplaySettings& cfg, int nowMin) {
  int start = parseHHMM(cfg.sleepStart, 19 * 60);
  int end   = parseHHMM(cfg.sleepEnd,   7 * 60 + 30);
  if (start == end) return false;                       // degenerate config — never sleep
  if (start > end) return nowMin >= start || nowMin < end; // wraps midnight
  return nowMin >= start && nowMin < end;
}

// Any usable wall-clock source at all? False -> never sleep (fail-safe).
static bool haveTimeOfDay() {
  return timeSynced() || lastServerMinuteOfDay >= 0;
}
// NTP if we have it; otherwise the last server timestamp, advanced by
// elapsed time since it arrived. Only call when haveTimeOfDay() is true.
static int currentMinuteOfDay() {
  if (timeSynced()) return nowMinuteOfDay();
  uint32_t elapsedMin = (millis() - lastServerMinuteAt) / 60000;
  return ((lastServerMinuteOfDay + (int)elapsedMin) % 1440 + 1440) % 1440;
}

static void applyDisplayPower() {
  uint8_t level;
  switch (displayPower) {
    case DisplayPower::Full:  level = BACKLIGHT_BRIGHTNESS; break;
    case DisplayPower::Dim:   level = (uint8_t)((uint32_t)BACKLIGHT_BRIGHTNESS * data.deviceDisplay.dimBrightnessPct / 100); break;
    default:                  level = 0; break;   // Sleep
  }
  uiSetBrightness(level);
}
static void setDisplayPower(DisplayPower p) {
  if (displayPower == p) return;
  displayPower = p;
  applyDisplayPower();
}
// Any input (turn, press, touch), or a wakeOnStatusChange — goes FULL and
// resets the idle clock. Called from loop() for physical input and from
// poll() when the server-side status changes under wakeOnStatusChange.
static void wake() {
  lastActivityAt = millis();
  setDisplayPower(DisplayPower::Full);
}

// Captures the server's wall-clock hint from any successful GET/POST, for
// the NTP-not-synced fallback.
static void recordServerTime(const OpData& d) {
  if (d.serverMinuteOfDay < 0) return;
  lastServerMinuteOfDay = d.serverMinuteOfDay;
  lastServerMinuteAt = millis();
}

// Re-evaluates FULL/DIM/SLEEP once per loop. Suspended while the op picker
// is open (openPicker() forces FULL and nothing here runs until it closes).
static void updateDisplayPower() {
  uint32_t idleMs = millis() - lastActivityAt;
  bool sleepEligible = haveTimeOfDay() && inSleepWindow(data.deviceDisplay, currentMinuteOfDay());

  if (sleepEligible) {
    // Night: FULL -> SLEEP directly after wakeDurationSeconds; no DIM here.
    if (idleMs >= (uint32_t)data.deviceDisplay.wakeDurationSeconds * 1000) {
      setDisplayPower(DisplayPower::Sleep);
    } else if (displayPower == DisplayPower::Dim) {
      // The window just started while daytime idling had already dimmed it —
      // night has no DIM state, so go back to FULL until the threshold above.
      setDisplayPower(DisplayPower::Full);
    }
  } else {
    // Day: FULL -> DIM after idleDimSeconds; SLEEP never happens here.
    if (displayPower == DisplayPower::Sleep) {
      // sleepEnd just passed with nobody touching it — don't stay dark
      // through the day; wake on its own and restart the daytime idle timer.
      wake();
    } else if (displayPower == DisplayPower::Full
               && idleMs >= (uint32_t)data.deviceDisplay.idleDimSeconds * 1000) {
      setDisplayPower(DisplayPower::Dim);
    }
  }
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
    case GetResult::Ok: {
      bool statusChanged = hasData && lastStatusKnown && fresh.status != lastStatusSeen;
      data = fresh; hasData = true; offline = false; unknownOp = false;
      lastStatusSeen = fresh.status; lastStatusKnown = true;
      recordServerTime(fresh);
      if (statusChanged && data.deviceDisplay.wakeOnStatusChange) wake();
      break;
    }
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
      // We set this status ourselves — not a wakeOnStatusChange event, and
      // the dial is already active, so just keep the tracking in sync.
      lastStatusSeen = fresh.status; lastStatusKnown = true;
      recordServerTime(fresh);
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
  wake();   // the picker must always be visible, regardless of dim/sleep state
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
  timeBegin();                     // async NTP sync; keeps retrying on its own

  lastActivityAt = millis();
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
    // Any input wakes to FULL. If it arrived while SLEEP, that's ALL it
    // does this iteration — it must not also open the menu, move the
    // highlight, or select anything (held/turn/press below are skipped).
    bool anyInput = (steps != 0) || clicked;
    bool wokeFromSleep = anyInput && (displayPower == DisplayPower::Sleep);
    if (anyInput) wake();

    if (wokeFromSleep) {
      // consumed — wake() above already handled it
    } else if (held) {
      openPicker();
    } else {
      if (steps) onTurn(steps);
      if (clicked) onPress();
    }

    if (menuOpen && millis() - menuLastInput > MENU_TIMEOUT_MS) closeMenu();
    if (transientOn && (long)(millis() - transientUntil) >= 0) { transientOn = false; dirty = true; }
    updateSlide();
    updateDisplayPower();

    // Poll every 2 s, paused while the menu is open.
    if (!menuOpen && (pollNow || millis() - lastPoll >= POLL_MS)) poll();
  }

  if (dirty) { dirty = false; render(); }
  if (!sliding) delay(5);          // idle: give the CPU a rest; animating: run flat out
}
