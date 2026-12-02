// ─────────────────────────────────────────────────────────────────────────────
// ui.cpp — drawing. A line-for-line port of the draw*() functions in
// public/device.html; the coordinates, sizes and colors are the same numbers.
//
// Everything is drawn into `canvas` (an off-screen M5Canvas sprite) and only
// copied to the real screen in uiPresent().
//
// Colors are 24-bit 0xRRGGBB values. They are always passed to M5GFX as
// uint32_t — M5GFX treats a plain `int` as a 16-bit RGB565 color, which would
// come out wrong.
// ─────────────────────────────────────────────────────────────────────────────
#include "ui.h"
#include <M5Dial.h>
#include "fonts_dmsans.h"

static M5Canvas canvas(&M5Dial.Display);

static const int SIZE = 240, CX = SIZE / 2, CY = SIZE / 2;
static const uint32_t COLOR_SCREEN = 0x000000;   // outside the round face
static const uint32_t COLOR_FACE   = 0x0a0a0c;   // fillBg() in device.html
static const uint32_t COLOR_WHITE  = 0xffffff;

// ── Status colors (STATUS_COLORS in device.html) ────────────────────────────
uint32_t statusColor(const String& key) {
  if (key == "ready")     return 0x4ade80;
  if (key == "treatment") return 0x60a5fa;
  if (key == "tpc")       return 0x9461f0;
  if (key == "pending")   return 0xff8fd8;
  if (key == "fa")        return 0xfacc15;
  if (key == "dirty")     return 0xff2020;
  if (key == "awaiting")  return 0xf4f4f5;   // Clean — near-white everywhere
  if (key == "inactive")  return COLOR_INACTIVE;
  if (key == "__back__")  return 0xe5e7eb;   // ← Back row in the menu
  return 0x888888;                           // unknown key → gray
}

// Mixes `fg` over `bg` at `alpha` (0..1). Stands in for canvas globalAlpha
// and the rgba() fills in device.html.
static uint32_t blend(uint32_t fg, uint32_t bg, float alpha) {
  if (alpha >= 1.0f) return fg;
  if (alpha <= 0.0f) return bg;
  auto ch = [&](int shift) -> uint32_t {
    float f = (fg >> shift) & 0xff, b = (bg >> shift) & 0xff;
    return (uint32_t)(b + (f - b) * alpha + 0.5f) & 0xff;
  };
  return (ch(16) << 16) | (ch(8) << 8) | ch(0);
}

// ── Fonts ───────────────────────────────────────────────────────────────────
// DM Sans (same as the simulator), pre-rendered at each size we need by
// tools/make_fonts.py. Each font is loaded once at boot and kept in memory.
struct SmoothFont {
  lgfx::PointerWrapper data;
  lgfx::VLWfont font;
};
static SmoothFont fRegular[7];   // 10..16 px
static SmoothFont fB14, fB15, fB16, fB20, fB40;
// Idle-screen sizes (2x of the simulator, shrunk to fit when needed).
static SmoothFont fR18, fR20, fR22, fR24, fR26;
static SmoothFont fB24, fB28, fB32;
static SmoothFont fOP48, fOP56, fOP64, fOP72, fOP80;   // "OP 0-9" only

static void initFont(SmoothFont& f, const uint8_t* arr, size_t len) {
  f.data.set(arr, len);
  f.font.loadFont(&f.data);
}

// Picks the closest pre-rendered size, like ctx.font = `${px}px DM Sans`.
static const lgfx::IFont* font(int px, bool bold) {
  if (bold) {
    if (px >= 30) return &fB40.font;
    if (px >= 18) return &fB20.font;
    if (px >= 16) return &fB16.font;
    if (px == 15) return &fB15.font;
    return &fB14.font;
  }
  if (px < 10) px = 10;
  if (px > 16) px = 16;
  return &fRegular[px - 10].font;
}

// ── Setup / present ─────────────────────────────────────────────────────────
void uiBegin(uint8_t brightness) {
  initFont(fRegular[0], DMSANS_R10, sizeof(DMSANS_R10));
  initFont(fRegular[1], DMSANS_R11, sizeof(DMSANS_R11));
  initFont(fRegular[2], DMSANS_R12, sizeof(DMSANS_R12));
  initFont(fRegular[3], DMSANS_R13, sizeof(DMSANS_R13));
  initFont(fRegular[4], DMSANS_R14, sizeof(DMSANS_R14));
  initFont(fRegular[5], DMSANS_R15, sizeof(DMSANS_R15));
  initFont(fRegular[6], DMSANS_R16, sizeof(DMSANS_R16));
  initFont(fB14, DMSANS_B14, sizeof(DMSANS_B14));
  initFont(fB15, DMSANS_B15, sizeof(DMSANS_B15));
  initFont(fB16, DMSANS_B16, sizeof(DMSANS_B16));
  initFont(fB20, DMSANS_B20, sizeof(DMSANS_B20));
  initFont(fB40, DMSANS_B40, sizeof(DMSANS_B40));
  initFont(fR18, DMSANS_R18, sizeof(DMSANS_R18));
  initFont(fR20, DMSANS_R20, sizeof(DMSANS_R20));
  initFont(fR22, DMSANS_R22, sizeof(DMSANS_R22));
  initFont(fR24, DMSANS_R24, sizeof(DMSANS_R24));
  initFont(fR26, DMSANS_R26, sizeof(DMSANS_R26));
  initFont(fB24, DMSANS_B24, sizeof(DMSANS_B24));
  initFont(fB28, DMSANS_B28, sizeof(DMSANS_B28));
  initFont(fB32, DMSANS_B32, sizeof(DMSANS_B32));
  initFont(fOP48, DMSANS_OP48, sizeof(DMSANS_OP48));
  initFont(fOP56, DMSANS_OP56, sizeof(DMSANS_OP56));
  initFont(fOP64, DMSANS_OP64, sizeof(DMSANS_OP64));
  initFont(fOP72, DMSANS_OP72, sizeof(DMSANS_OP72));
  initFont(fOP80, DMSANS_OP80, sizeof(DMSANS_OP80));

  M5Dial.Display.setBrightness(brightness);
  M5Dial.Display.fillScreen(COLOR_SCREEN);

  // 240×240 × 16-bit = 115 KB of RAM. Created before Wi-Fi starts so the
  // memory is guaranteed to be available.
  canvas.setColorDepth(16);
  canvas.setPsram(false);
  if (!canvas.createSprite(SIZE, SIZE)) {
    Serial.println("[ui] FATAL: could not allocate the screen sprite");
  }
}

void uiSetBrightness(uint8_t level) { M5Dial.Display.setBrightness(level); }

void uiPresent() { canvas.pushSprite(0, 0); }

// ── Primitives (clearScreen / fillBg / drawRing in device.html) ──────────────
static void beginFrame(uint32_t ringColor) {
  canvas.fillScreen(COLOR_SCREEN);
  // Ring: 6 px wide, centered on radius 114 → spans radius 111..117.
  canvas.fillSmoothCircle(CX, CY, 117, ringColor);
  canvas.fillSmoothCircle(CX, CY, 111, COLOR_FACE);
}

static void text(const String& s, int x, int y, const lgfx::IFont* f,
                 uint32_t color, lgfx::textdatum_t datum = lgfx::textdatum_t::baseline_center) {
  canvas.setFont(f);
  canvas.setTextDatum(datum);
  canvas.setTextColor(color);   // single color = transparent background (anti-aliased onto what's there)
  canvas.drawString(s, x, y);
}

// Number of characters (not bytes) in a UTF-8 string.
static int u8len(const String& s) {
  int n = 0;
  for (size_t i = 0; i < s.length(); i++) if ((s[i] & 0xC0) != 0x80) n++;
  return n;
}
// First `n` characters of a UTF-8 string.
static String u8prefix(const String& s, int n) {
  size_t i = 0;
  int count = 0;
  for (; i < s.length(); i++) {
    if ((s[i] & 0xC0) != 0x80) {
      if (count == n) break;
      count++;
    }
  }
  return s.substring(0, i);
}
// wrapText() in device.html: greedy word wrap to maxWidth px.
// `firstIndent` reserves room at the start of line 1 (used for the ✓ icon).
static std::vector<String> wrapLines(const String& s, int maxWidth, int firstIndent = 0) {
  std::vector<String> lines;
  String line;
  int start = 0;
  while (start <= (int)s.length()) {
    int sp = s.indexOf(' ', start);
    if (sp < 0) sp = s.length();
    String word = s.substring(start, sp);
    String test = line.length() ? line + " " + word : word;
    int indent = lines.empty() ? firstIndent : 0;
    if (canvas.textWidth(test) + indent > maxWidth && line.length()) {
      lines.push_back(line);
      line = word;
    } else {
      line = test;
    }
    start = sp + 1;
  }
  lines.push_back(line);
  return lines;
}

// The ✓ glyph isn't in DM Sans (the browser borrows it from another font),
// so it's drawn as two thick strokes. (x, baseline) = bottom-left of the box.
static const int CHECK_W = 18, CHECK_GAP = 6;
static void drawCheck(int x, int baseline, uint32_t color) {
  int y = baseline - 7;
  canvas.drawWideLine(x + 1,  y,      x + 6,  y + 6,  1.6f, color);
  canvas.drawWideLine(x + 6,  y + 6,  x + 17, y - 8,  1.6f, color);
}

// ── Screens ─────────────────────────────────────────────────────────────────

// ── Shrink-to-fit (idle screen) ─────────────────────────────────────────────
// The idle lines are drawn at 2x the simulator's sizes. The screen is round,
// so a line only has the width of the circle at its height. Each line tries
// its sizes from largest to smallest and uses the first that fits; if even
// the smallest (= the simulator's size) doesn't fit, it's cut with "…".
struct SizedFont { int px; SmoothFont* f; };

static const int FACE_R = 111;           // inside edge of the ring
static const int SIDE_MARGIN = 12;       // keep text this far from the ring

static int chordWidth(float y) {         // width of the face at height y
  float d = fabsf(y - CY);
  if (d >= FACE_R) return 0;
  return (int)(2 * sqrtf(FACE_R * FACE_R - d * d));
}
// Room for text of size px sitting on `baseline`: limited by the narrower
// of the circle at the top of the capitals and just below the baseline.
static int roomAt(int baseline, int px) {
  int top = chordWidth(baseline - px * 0.72f);
  int bot = chordWidth(baseline + px * 0.12f);
  return (top < bot ? top : bot) - SIDE_MARGIN;
}

static void drawFitted(const String& s, const SizedFont* sizes, int count,
                       int baseline, uint32_t color) {
  for (int i = 0; i < count; i++) {
    canvas.setFont(&sizes[i].f->font);
    if (canvas.textWidth(s) <= roomAt(baseline, sizes[i].px)) {
      text(s, CX, baseline, &sizes[i].f->font, color);
      return;
    }
  }
  // Smallest size still too wide: drop characters until "text…" fits.
  const SizedFont& last = sizes[count - 1];
  canvas.setFont(&last.f->font);
  int room = roomAt(baseline, last.px);
  String t = s;
  int n = u8len(t);
  while (n > 1 && canvas.textWidth(t + "\u2026") > room) t = u8prefix(s, --n);
  t.trim();
  text(t + "\u2026", CX, baseline, &last.f->font, color);
}

static const SizedFont PROVIDER_SIZES[] = {
  {24, &fR24}, {22, &fR22}, {20, &fR20}, {18, &fR18}, {16, &fRegular[6]}, {14, &fRegular[4]}, {12, &fRegular[2]} };
static const SizedFont OP_SIZES[] = {
  {80, &fOP80}, {72, &fOP72}, {64, &fOP64}, {56, &fOP56}, {48, &fOP48}, {40, &fB40} };
static const SizedFont STATUS_SIZES[] = {
  {32, &fB32}, {28, &fB28}, {24, &fB24}, {20, &fB20}, {16, &fB16} };
static const SizedFont APPT_SIZES[] = {
  {26, &fR26}, {24, &fR24}, {22, &fR22}, {20, &fR20}, {18, &fR18}, {16, &fRegular[6]}, {14, &fRegular[4]}, {13, &fRegular[3]} };
#define COUNT(a) (int)(sizeof(a) / sizeof((a)[0]))

// drawIdle(): provider, "OP n", status, appointment types — 2x the
// simulator's sizes, each line shrinking only if its text doesn't fit.
void uiDrawIdle(const OpData& d) {
  uint32_t c = statusColor(d.status);
  beginFrame(c);
  drawFitted(d.provider,                  PROVIDER_SIZES, COUNT(PROVIDER_SIZES), 60,  0x9ca3af);
  drawFitted("OP " + String(d.op),        OP_SIZES,       COUNT(OP_SIZES),       140, COLOR_WHITE);
  drawFitted(statusLabelFor(d, d.status), STATUS_SIZES,   COUNT(STATUS_SIZES),   176, c);

  String appts;
  for (size_t i = 0; i < d.apptTypes.size(); i++) {
    if (i) appts += " \u00b7 ";
    appts += d.apptTypes[i];
  }
  if (!appts.length()) appts = "\u2014";
  drawFitted(appts,                       APPT_SIZES,     COUNT(APPT_SIZES),     206, 0xcccccc);
}

// drawOverlay(): one centered message, white bold 20 px, wrapped at 170 px.
void uiDrawOverlay(const String& msg, uint32_t ringColor) {
  beginFrame(ringColor);
  canvas.setFont(font(20, true));
  auto lines = wrapLines(msg, 170);
  int lineH = 24;
  int y0 = CY - (int)(lines.size() - 1) * lineH / 2;
  for (size_t i = 0; i < lines.size(); i++) {
    text(lines[i], CX, y0 + i * lineH, font(20, true), COLOR_WHITE);
  }
}

// drawTransient(): "✓ Dirty" after saving, or an error like "No Provider".
// Text and ring are both drawn in `color`; block sits 8 px below center.
void uiDrawTransient(const String& msg, uint32_t color, bool withCheck) {
  beginFrame(color);
  const lgfx::IFont* f = font(20, true);
  canvas.setFont(f);
  int indent = withCheck ? CHECK_W + CHECK_GAP : 0;
  auto lines = wrapLines(msg, 170, indent);
  int lineH = 24;
  int y0 = CY + 8 - (int)(lines.size() - 1) * lineH / 2;
  for (size_t i = 0; i < lines.size(); i++) {
    int y = y0 + i * lineH;
    if (i == 0 && withCheck) {
      int w = canvas.textWidth(lines[0]) + indent;
      int left = CX - w / 2;
      drawCheck(left, y, color);
      text(lines[0], left + indent, y, f, color, lgfx::textdatum_t::baseline_left);
    } else {
      text(lines[i], CX, y, f, color);
    }
  }
}

// menuRowTier(): size/opacity falloff — center 100%, ±1 75%/70%, ±2 60%/35%.
static void rowTier(float absD, float& scale, float& opacity) {
  if (absD <= 0) { scale = 1; opacity = 1; return; }
  if (absD <= 1) { scale = 1 + (0.75f - 1) * absD;  opacity = 1 + (0.70f - 1) * absD; return; }
  if (absD <= 2) { float t = absD - 1;
                   scale = 0.75f + (0.60f - 0.75f) * t; opacity = 0.70f + (0.35f - 0.70f) * t; return; }
  scale = 0.60f; opacity = 0.35f;
}

// drawMenu(): the looping wheel. `scroll` is the animated (fractional) list
// position; the highlight box stays fixed at screen center and the rows slide.
void uiDrawMenu(const std::vector<MenuItem>& items, float scroll, uint32_t ringColor) {
  beginFrame(ringColor);   // ring = CURRENT status, not the browsed item
  const int N = items.size();
  if (N == 0) return;
  const int rowH = 32, boxW = 196, boxH = 32;

  struct Row { int idx; float d; };
  Row rows[7];
  int count = 0;
  int lo = (int)floorf(scroll) - 2, hi = (int)ceilf(scroll) + 2;
  for (int abs = lo; abs <= hi && count < 7; abs++) {
    float d = abs - scroll;
    if (fabsf(d) > 2.001f) continue;
    int idx = ((abs % N) + N) % N;
    rows[count++] = { idx, d };
  }
  int nearest = 0;
  for (int i = 1; i < count; i++) if (fabsf(rows[i].d) < fabsf(rows[nearest].d)) nearest = i;

  // Fixed highlight box: 2 px border + 15% fill in the nearest item's color.
  uint32_t boxCol = statusColor(items[rows[nearest].idx].key);
  int bx = CX - boxW / 2, by = CY - boxH / 2;
  canvas.fillSmoothRoundRect(bx, by, boxW, boxH, 10, boxCol);
  canvas.fillSmoothRoundRect(bx + 2, by + 2, boxW - 4, boxH - 4, 8, blend(boxCol, COLOR_FACE, 0.15f));

  for (int i = 0; i < count; i++) {
    float scale, opacity;
    rowTier(fabsf(rows[i].d), scale, opacity);
    const MenuItem& it = items[rows[i].idx];
    int px = (int)lroundf(16 * scale);
    int y = CY + (int)lroundf(rows[i].d * rowH);
    uint32_t col = blend(statusColor(it.key), COLOR_FACE, opacity);
    text(it.text, CX, y, font(px, i == nearest), col, lgfx::textdatum_t::middle_center);
  }
}

// Op-number picker (firmware only — the simulator gets its op from the URL).
void uiDrawOpPicker(int opNum, const String& wifiLine) {
  beginFrame(COLOR_SETUP);
  text("SET OP NUMBER", CX, 62, font(13, false), 0x9ca3af);
  text(String(opNum), CX, 128, font(40, true), COLOR_WHITE);
  text("Turn to choose", CX, 158, font(12, false), 0x9ca3af);
  text("Press to save", CX, 175, font(12, false), 0x9ca3af);
  text(wifiLine, CX, 200, font(10, false), 0x6b7280);
}
