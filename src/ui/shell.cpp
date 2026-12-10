// =============================================================================
//  shell.cpp - the four WRISTDECK screens
// -----------------------------------------------------------------------------
//   0 TTY0     neon terminal watch face, tap to PING the grid
//   1 BYTE     the resident daemon: a pixel ghost with moods; tap to pet it
//   2 SAT      GNSS radar with sweep and satellite blips; tap toggles radio
//   3 ORACLE   tap to ask the net a question, it answers in riddles
//
//  Swipe left/right: change screen (glitch transition + haptic tick)
//  Long press:       toggle CRT scanlines
// =============================================================================
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "core/gfx/fonts.h"
#include "ui/ui.h"

using namespace gfx;

namespace ui {

namespace {

// ---- shared state -------------------------------------------------------------
Services gSvc;
int gScreen = 0;
constexpr int kScreens = 7;
const char* const kNames[kScreens] = {"TTY0", "BYTE", "SAT", "ORACLE", "ALARM", "HOME", "QUOTA"};
uint32_t gTransitionStart = 0;
int gTransitionDir = 0;
bool gTransition = false;

uint32_t gRng = 0xC0FFEE11;
uint32_t rnd() {
  gRng ^= gRng << 13;
  gRng ^= gRng >> 17;
  gRng ^= gRng << 5;
  return gRng;
}
uint32_t hash(uint32_t v) {
  v ^= v >> 16;
  v *= 0x7feb352d;
  v ^= v >> 15;
  v *= 0x846ca68b;
  v ^= v >> 16;
  return v;
}

// Palette slots for flowing neon (cycled every frame)
constexpr uint8_t NEON = col::APP;  // 16 entries
constexpr uint8_t kNeonLen = 16;
uint8_t neon(int k) { return static_cast<uint8_t>(NEON + ((k % kNeonLen) + kNeonLen) % kNeonLen); }

void haptic(std::initializer_list<uint8_t> fx) {
  if (gSvc.haptic) gSvc.haptic(fx.begin(), static_cast<int>(fx.size()));
}
void ledFlash() {
  if (gSvc.led) gSvc.led(LedCue::Flash);
}

// ---- system log ---------------------------------------------------------------
constexpr int kLogLines = 7;
char gLog[kLogLines][34];
int gLogHead = 0;
uint32_t gLogCount = 0;  // lines ever logged (the ticker walks them in order)

// Each log line gets a colour from its first character class.
uint8_t logColor(const char* s) {
  if (strstr(s, "ERR") || strstr(s, "NO ") || strstr(s, "LOW")) return col::RED;
  if (strstr(s, "GPS") || strstr(s, "SAT")) return col::AMBER;
  if (strstr(s, "PING") || strstr(s, "ACK")) return col::MAGENTA;
  if (strstr(s, "PMU") || strstr(s, "CHG")) return col::LIME;
  if (strstr(s, "BYTE") || strstr(s, "DAEMON")) return col::VIOLET;
  return col::CYAN;
}

// ---- small widgets --------------------------------------------------------------
void header(Canvas& c, const char* title, const Telemetry& t) {
  c.fillRect(0, 0, 120, 7, col::PLUM);
  for (int x = 0; x < 120; ++x) c.pset(x, 7, neon(x / 3 - static_cast<int>(t.ms / 60)));
  char b[24];
  snprintf(b, sizeof(b), "WD://%s", title);
  drawText(c, kFontTiny, 2, 1, b, col::WHITE);
  const int titleEnd = 2 + textWidth(kFontTiny, b);
  snprintf(b, sizeof(b), "%s%d%%", t.charging ? "\x85" : "", t.battPct);
  const uint8_t bc = t.charging ? col::YELLOW : (t.battPct > 20 ? col::LIME : col::RED);
  drawTextAligned(c, kFontTiny, 118, 1, b, bc, Align::Right);
  const int battStart = 118 - textWidth(kFontTiny, b);
  if (t.timeValid) {  // clock in the gap between title and battery, if it fits
    snprintf(b, sizeof(b), "%02d:%02d", t.local.tm_hour, t.local.tm_min);
    const int w = textWidth(kFontTiny, b);
    const int x = (titleEnd + battStart - w) / 2;
    if (x > titleEnd + 2 && x + w < battStart - 2) drawText(c, kFontTiny, x, 1, b, col::CYAN);
  }
}

void pageDots(Canvas& c) {
  for (int i = 0; i < kScreens; ++i) {
    const int x = 60 - kScreens * 3 + i * 6;
    if (i == gScreen) {
      c.fillRect(x, 117, 4, 2, col::MAGENTA);
    } else {
      c.fillRect(x + 1, 117, 2, 2, col::GRAPHITE);
    }
  }
}

void neonFrame(Canvas& c, int x, int y, int w, int h, int phase) {
  for (int i = 0; i < w; ++i) {
    c.pset(x + i, y, neon(i / 2 + phase));
    c.pset(x + w - 1 - i, y + h - 1, neon(i / 2 + phase));
  }
  for (int i = 0; i < h; ++i) {
    c.pset(x, y + h - 1 - i, neon(i / 2 + phase));
    c.pset(x + w - 1, y + i, neon(i / 2 + phase));
  }
}

void bar(Canvas& c, int x, int y, int cells, int pct, uint8_t on, uint8_t off) {
  for (int i = 0; i < cells; ++i) c.fillRect(x + i * 3, y, 2, 4, i * 100 / cells < pct ? on : off);
}

// =============================================================================
//  0 - TTY0: neon terminal face
// =============================================================================
struct Ripple {
  int x, y;
  uint32_t t0;
  bool live;
};
Ripple gRipples[4];
float gCurHist[44];
int gCurHead = 0;

// Shared with BYTE / QUOTA / ALARM below.
constexpr uint8_t kClay = col::APP + 16, kClayDark = col::APP + 17, kClayLight = col::APP + 18,
                  kClayPale = col::APP + 19, kInk = col::APP + 20;
AlarmConfig gAlarm;
uint8_t logColor(const char* s);

// Segmented ring gauge, clockwise from the top.
void ring(Canvas& c, int cx, int cy, int r, int pct, uint8_t on, uint32_t ms) {
  const int segs = 32, lit = pct <= 0 ? 0 : (pct >= 100 ? segs : pct * segs / 100 + 1);
  for (int k = 0; k < segs; ++k) {
    const float a = -1.5708f + (k + 0.5f) * 6.2832f / segs;
    const bool head = k == lit - 1 && lit < segs && ((ms / 300) & 1);
    const uint8_t cc = k < lit ? (head ? uint8_t(col::WHITE) : on) : uint8_t(col::ASH);
    for (int rr = r - 2; rr <= r; ++rr) c.pset(cx + static_cast<int>(cosf(a) * rr), cy + static_cast<int>(sinf(a) * rr), cc);
  }
}

void gauge(Canvas& c, int cx, int cy, const char* label, int pct, const char* value, uint8_t col_, uint32_t ms) {
  c.fillCircle(cx, cy, 15, col::BLACK);  // keep the hex dust out of the dial
  ring(c, cx, cy, 12, pct, col_, ms);
  c.circle(cx, cy, 14, col::NIGHT);
  drawTextAligned(c, kFontTiny, cx + 1, cy - 2, value, col::WHITE, Align::Center);
  drawTextAligned(c, kFontTiny, cx + 1, cy + 16, label, col_, Align::Center);
}

void chip(Canvas& c, int x, int y, const char* txt, bool on, uint8_t col_) {
  const int w = textWidth(kFontTiny, txt) + 4;
  if (on) {
    c.fillRect(x, y, w, 7, col_);
    drawText(c, kFontTiny, x + 2, y + 1, txt, col::BLACK);
  } else {
    c.rect(x, y, w, 7, col::GRAPHITE);
    drawText(c, kFontTiny, x + 2, y + 1, txt, col::GRAPHITE);
  }
}

// ---- night city skyline ----------------------------------------------------------
constexpr int kCityTop = 82, kCityBase = 108;
struct Tower {
  int x, w, h;
};
Tower gTowers[16];
int gTowerCount = 0;

void buildCity() {
  int x = -2;
  for (gTowerCount = 0; x < 122 && gTowerCount < 16; ++gTowerCount) {
    const uint32_t h = hash(gTowerCount * 7349 + 11);
    const int w = 6 + static_cast<int>(h % 9);
    gTowers[gTowerCount] = {x, w, 6 + static_cast<int>((h >> 8) % 17)};
    x += w + static_cast<int>((h >> 16) % 2);
  }
}

int roofAt(int x) {
  for (int i = 0; i < gTowerCount; ++i)
    if (x >= gTowers[i].x && x < gTowers[i].x + gTowers[i].w) return kCityBase - gTowers[i].h;
  return kCityBase;
}

void miniByte(Canvas& c, int x, int y, uint32_t ms, bool faceRight) {
  // 7x5 body, 1 px legs: BYTE commuting across the rooftops
  c.fillRect(x, y, 7, 4, kClay);
  c.hline(x + 1, x + 5, y - 1, kClay);
  c.pset(x + (faceRight ? 3 : 1), y + 1, kInk);
  c.pset(x + (faceRight ? 5 : 3), y + 1, kInk);
  const int st = (ms / 120) & 1;
  for (int i = 0; i < 4; ++i) c.pset(x + 1 + i + (i > 1), y + 4 + ((i & 1) == st ? 0 : -1) + 1, kClayDark);
}

void drawCity(Canvas& c, const Telemetry& t) {
  const uint32_t ms = t.ms;
  if (!gTowerCount) buildCity();
  // sky: dithered synthwave haze
  for (int i = 0; i < 6; ++i) c.ditherRect(0, kCityTop + i * 4, 120, 4, uint8_t(col::RAMP_MAGENTA + 1 + i / 2), 2 + i * 2);
  // striped sun sinking behind the towers
  const int sx = 84, sy = 100, sr = 15;
  for (int y = -sr; y <= 0; ++y) {
    const int band = (y + sr + static_cast<int>(ms / 200)) % 6;
    if (y > -6 && band < 2) continue;  // retro stripes in the lower half
    const int half = static_cast<int>(sqrtf(static_cast<float>(sr * sr - y * y)));
    c.hline(sx - half, sx + half, sy + y, y < -9 ? uint8_t(col::YELLOW) : y < -4 ? uint8_t(col::AMBER) : uint8_t(col::HOTPINK));
  }
  // towers + windows
  for (int i = 0; i < gTowerCount; ++i) {
    const Tower& tw = gTowers[i];
    const int top = kCityBase - tw.h;
    c.fillRect(tw.x, top, tw.w, tw.h, col::VOID);
    c.hline(tw.x, tw.x + tw.w - 1, top, i & 1 ? uint8_t(col::PLUM) : uint8_t(col::INDIGO));
    for (int wy = top + 2; wy < kCityBase - 1; wy += 3) {
      for (int wx = tw.x + 1; wx < tw.x + tw.w - 1; wx += 2) {
        const uint32_t h = hash(wx * 131 + wy * 977 + static_cast<uint32_t>(ms / 2600) * (1 + (wx & 3)));
        if (h % 5 == 0) c.pset(wx, wy, (h >> 5) % 3 == 0 ? uint8_t(col::CYAN) : uint8_t(col::AMBER));
      }
    }
    if (i == 3 && tw.h > 10) {  // flickering neon sign
      const bool lit = (hash(static_cast<uint32_t>(ms / 90)) % 9) != 0;
      c.vline(tw.x + tw.w - 2, top + 2, top + 8, lit ? uint8_t(col::MAGENTA) : uint8_t(col::PLUM));
    }
    if (i == 6) c.pset(tw.x + tw.w / 2, top - 1 - ((ms / 500) & 1), col::RED);  // antenna beacon
  }
  c.hline(0, 119, kCityBase, col::MAGENTA);
  c.hline(0, 119, kCityBase + 1, col::PLUM);
  // rain
  for (int i = 0; i < 26; ++i) {
    const uint32_t h = hash(i * 4271 + 3);
    const int x = static_cast<int>((h % 140 + ms / 35) % 140) - 10;
    const int y = static_cast<int>(((h >> 8) % 60 + ms / 14) % 60) + kCityTop - 30;
    if (y < kCityTop - 26) continue;
    c.pset(x, y, col::NAVY);
    c.pset(x - 1, y + 1, (h & 1) ? uint8_t(col::TEAL) : uint8_t(col::NAVY));
  }
  // BYTE walks the rooftops, back and forth
  const int span = 132, p = static_cast<int>((ms / 70) % (2 * span));
  const bool right = p < span;
  const int bx = (right ? p : 2 * span - p) - 8;
  int roof = kCityBase;
  for (int k = 0; k < 7; ++k) roof = roofAt(bx + k) < roof ? roofAt(bx + k) : roof;
  miniByte(c, bx, roof - 6, ms, right);
}

void ttyDraw(Canvas& c, const Telemetry& t) {
  const uint32_t ms = t.ms, s = ms / 1000;
  c.clear(col::BLACK);
  // background: drifting hex dust
  for (int i = 0; i < 14; ++i) {
    const uint32_t h = hash(i * 977 + static_cast<uint32_t>(s / 3) * 13);
    char hx[4];
    snprintf(hx, sizeof(hx), "%02X", static_cast<unsigned>(h & 0xFF));
    drawText(c, kFontTiny, static_cast<int>(h % 112), 9 + static_cast<int>((h >> 8) % 70), hx, col::NIGHT);
  }
  header(c, "TTY0", t);

  // ---- clock: chromatic layers + a scan bar sweeping through it ----
  char b[40];
  if (t.timeValid) {
    snprintf(b, sizeof(b), "%02d:%02d", t.local.tm_hour, t.local.tm_min);
  } else {
    snprintf(b, sizeof(b), "%02lu:%02lu", (unsigned long)((s / 60) % 100), (unsigned long)(s % 60));
  }
  const int clkX = 3, clkY = 10;
  drawText(c, kFontSeg, clkX + 1, clkY, "88:88", col::NIGHT);
  drawText(c, kFontSeg, clkX - 1, clkY, b, col::MAGENTA);
  drawText(c, kFontSeg, clkX + 2, clkY + 1, b, col::BLUE);
  drawText(c, kFontSeg, clkX, clkY, b, col::CYAN);
  const int scanY = clkY + static_cast<int>((ms / 45) % 34) - 4;
  for (int x = clkX; x < clkX + 72; ++x) {
    for (int dy = 0; dy < 2; ++dy) {
      const int y = scanY + dy;
      if (y >= clkY && y < clkY + 23 && c.pget(x, y) == col::CYAN) c.pset(x, y, col::WHITE);
    }
  }
  if ((hash(static_cast<uint32_t>(ms / 120)) % 23) == 0) {  // rare glitch slice
    const int gy = clkY + static_cast<int>(rnd() % 22);
    uint8_t* row = c.row(gy);
    memmove(row + 3, row, 117);
  }
  // seconds + date column
  const int rx = 78;
  if (t.timeValid) {
    snprintf(b, sizeof(b), "%02d", t.local.tm_sec);
    drawText(c, kFontSegSmall, rx, clkY, b, col::HOTPINK);
    static const char* const kDays[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
    static const char* const kMon[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                       "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
    drawText(c, kFontTiny, rx + 18, clkY + 1, kDays[t.local.tm_wday], col::AMBER);
    snprintf(b, sizeof(b), "%02d", t.local.tm_mday);
    drawText(c, kFontTiny, rx + 18, clkY + 8, b, col::YELLOW);
    drawText(c, kFontTiny, rx, clkY + 16, kMon[t.local.tm_mon], col::AMBER);
    snprintf(b, sizeof(b), "%04d", t.local.tm_year + 1900);
    drawText(c, kFontTiny, rx + 15, clkY + 16, b, col::STEEL);
  } else {
    drawText(c, kFontTiny, rx, clkY + 2, "NO", (ms / 500) & 1 ? col::RED : col::BLOOD);
    drawText(c, kFontTiny, rx, clkY + 9, "SYNC", (ms / 500) & 1 ? col::RED : col::BLOOD);
    drawText(c, kFontTiny, rx, clkY + 16, t.gpsOn ? "SKY..." : "GPS OFF", col::STEEL);
  }
  // seconds progress rail under the clock
  const int sec = t.timeValid ? t.local.tm_sec : static_cast<int>(s % 60);
  for (int x = 0; x < 116; ++x) c.pset(2 + x, 35, x * 60 / 116 <= sec ? neon(x / 4 - static_cast<int>(ms / 60)) : uint8_t(col::NIGHT));

  // ---- three vitals rings ----
  const int gy = 52;
  snprintf(b, sizeof(b), "%d", t.battPct);
  gauge(c, 19, gy, t.charging ? "CHG" : "BAT", t.battPct, b,
        t.charging ? uint8_t(col::YELLOW) : t.battPct > 20 ? uint8_t(col::LIME) : uint8_t(col::RED), ms);
  const int stepPct = t.stepGoal ? static_cast<int>(t.stepsToday * 100 / t.stepGoal) : 0;
  if (t.stepsToday >= 10000) snprintf(b, sizeof(b), "%luK", (unsigned long)(t.stepsToday / 1000));
  else if (t.stepsToday >= 1000) snprintf(b, sizeof(b), "%lu.%luK", (unsigned long)(t.stepsToday / 1000), (unsigned long)(t.stepsToday % 1000 / 100));
  else snprintf(b, sizeof(b), "%lu", (unsigned long)t.stepsToday);
  gauge(c, 60, gy, "STEP", stepPct, b, col::ORANGE, ms);
  if (t.quotaWeek >= 0) {
    const int left = 100 - static_cast<int>(t.quotaWeek + 0.5f);
    snprintf(b, sizeof(b), "%d", left);
    gauge(c, 101, gy, "CLAUDE", left, b, kClay, ms);
  } else {
    gauge(c, 101, gy, "CLAUDE", 0, "--", kClayDark, ms);
  }

  // ---- status chips ----
  int cx = 2;
  const int cy = 73;
  chip(c, cx, cy, t.gpsLock ? "GPS" : t.gpsOn ? "GPS?" : "GPS", t.gpsOn, t.gpsLock ? uint8_t(col::GREEN) : uint8_t(col::AMBER));
  cx += textWidth(kFontTiny, t.gpsOn && !t.gpsLock ? "GPS?" : "GPS") + 6;
  chip(c, cx, cy, "NET", t.haLinked, col::CYAN);
  cx += textWidth(kFontTiny, "NET") + 6;
  if (gAlarm.enabled) snprintf(b, sizeof(b), "ALM %02d:%02d", gAlarm.hour, gAlarm.minute);
  else snprintf(b, sizeof(b), "ALM");
  chip(c, cx, cy, b, gAlarm.enabled, col::MAGENTA);
  cx += textWidth(kFontTiny, b) + 6;
  chip(c, cx, cy, "USB", t.usb, col::YELLOW);

  drawCity(c, t);

  // ---- log ticker ----
  // Each line scrolls all the way through before the next one starts, so a
  // new message never cuts the current one off mid-way. Lines logged while
  // one is scrolling queue up (oldest first; the ring holds the last 7).
  static char cur[sizeof(gLog[0])] = "";
  static uint32_t curSeq = 0, passStart = 0;
  static int curW = 0;
  if (curSeq == 0 || (ms - passStart) / 30 >= static_cast<uint32_t>(curW + 130)) {
    if (gLogCount > curSeq) {
      uint32_t next = curSeq + 1;
      if (gLogCount - next >= kLogLines) next = gLogCount - kLogLines + 1;  // fell out of the ring
      const int idx = (gLogHead + kLogLines - static_cast<int>(gLogCount - next) - 1) % kLogLines;
      strncpy(cur, gLog[idx], sizeof(cur) - 1);
      curSeq = next;
    }
    curW = textWidth(kFontTiny, cur);
    passStart = ms;
  }
  const char* line = cur;
  const int tx = 120 - static_cast<int>((ms - passStart) / 30);
  c.fillRect(0, 110, 120, 6, col::BLACK);
  drawText(c, kFontTiny, tx, 111, line, logColor(line));

  // ripples from taps
  for (auto& r : gRipples) {
    if (!r.live) continue;
    const uint32_t age = ms - r.t0;
    const int rad = static_cast<int>(age / 12);
    if (rad > 60) {
      r.live = false;
      continue;
    }
    c.circle(r.x, r.y, rad, neon(rad / 2));
    if (rad > 4) c.circle(r.x, r.y, rad - 4, col::PLUM);
    drawTextAligned(c, kFontTiny, r.x, r.y - 2, "+", col::WHITE, Align::Center);
  }
  pageDots(c);
}

void ttyTap(int x, int y, const Telemetry& t) {
  for (auto& r : gRipples) {
    if (!r.live) {
      r = {x, y, t.ms, true};
      break;
    }
  }
  termLog("> PING %d,%d ACK 0x%02X", x, y, static_cast<unsigned>(rnd() & 0xFF));
  haptic({hal_fx::kSharp});
  ledFlash();
}

// =============================================================================
//  1 - BYTE: the resident daemon
// =============================================================================
int gPets = 0;
uint32_t gLastPet = 0;
uint32_t gSpeechStart = 0;
int gSpeech = 0;
int gLookX = 0;
struct Heart {
  float x, y, vy;
  bool live;
};
Heart gHearts[6];

const char* const kHappy[] = {"PRRRRRR...", "MORE PETS PLS", "U R MY ROOT", "<3 <3 <3", "SYNC: 100%"};
const char* const kCurious[] = {"WHAT IS SKY?", "I SMELL WIFI", "NEW PACKETS?", "HELLO OPERATOR",
                                "I LIVE IN RAM", "TAP ME", "COUNTING ELECTRONS"};
const char* const kHyper[] = {"VOLTS! VOLTS!", "SO MUCH JUICE", "OVERCLOCK ME!", "ZAP ZAP ZAP"};
const char* const kNervous[] = {"B-B-BATTERY LOW", "I CAN FEEL THE DARK", "PLUG ME IN. PLEASE.",
                                "MY PIXELS SHIVER", "CHARGER?? ANYONE??"};
const char* const kHungry[] = {"FEED ME STEPS", "WALK. I EAT.", "TUMMY: 0x00", "STEPS = SNACKS",
                               "GO OUTSIDE PLS"};
const char* const kFull[] = {"BURP.BIN", "SO MANY STEPS", "I AM ROUND NOW", "GOAL CRUSHED!"};
const char* const kDream[] = {"zzz  zzz", "DREAMING OF SHEEP.BIN", "zz CACHE zz", "5 MORE MINUTES"};

uint32_t gLastSteps = 0;
uint32_t gChompUntil = 0;
int gAte = 0;

int satiety(const Telemetry& t) {
  const uint32_t g = t.stepGoal ? t.stepGoal : 1;
  const uint32_t p = t.stepsToday * 100 / g;
  return p > 100 ? 100 : static_cast<int>(p);
}

const char* mood(const Telemetry& t, const char* const** lines, int* n) {
  const bool petted = gLastPet && t.ms - gLastPet < 6000;
  const int h = t.timeValid ? t.local.tm_hour : 12;
#define PICK(arr, name)                                \
  do {                                                 \
    *lines = arr;                                      \
    *n = static_cast<int>(sizeof(arr) / sizeof(*arr)); \
    return name;                                       \
  } while (0)
  if (petted) PICK(kHappy, "HAPPY");
  if (t.battPct < 20 && !t.charging) PICK(kNervous, "NERVOUS");
  if (t.charging) PICK(kHyper, "HYPER");
  if (h >= 23 || h < 7) PICK(kDream, "DREAMING");
  if (satiety(t) >= 100) PICK(kFull, "STUFFED");
  if (satiety(t) < 30) PICK(kHungry, "HUNGRY");
  PICK(kCurious, "CURIOUS");
#undef PICK
}

// BYTE is a little terracotta pixel critter (a homage to the Claude Code
// mascot): boxy body, stubby arms, four tiny legs. Palette slots set in draw().

void drawCritter(Canvas& c, int cx, int cy, uint32_t ms, const char* moodName) {
  const bool nervous = !strcmp(moodName, "NERVOUS");
  const bool sleeping = !strcmp(moodName, "DREAMING");
  const bool happy = !strcmp(moodName, "HAPPY") || !strcmp(moodName, "HYPER");
  const bool stuffed = !strcmp(moodName, "STUFFED");
  const uint8_t clay = nervous ? kClayPale : kClay;
  const int w = stuffed ? 16 : 14;  // half width: a round belly after the goal

  // legs: walking shuffle, still while asleep
  const int step = sleeping ? 0 : static_cast<int>(ms / 160) & 1;
  const int legX[4] = {-11, -5, 3, 9};
  for (int i = 0; i < 4; ++i) {
    const int lift = ((i & 1) == step) ? 1 : 0;
    c.fillRect(cx + legX[i], cy + 9, 3, 5 - lift, kClayDark);
  }
  // body with simple pixel shading
  c.fillRect(cx - w, cy - 10, 2 * w + 1, 19, clay);
  c.hline(cx - w + 1, cx + w - 1, cy - 11, clay);  // soft top corners
  c.hline(cx - w + 2, cx + w - 2, cy - 10, kClayLight);
  c.fillRect(cx - w, cy + 7, 2 * w + 1, 2, kClayDark);
  // arms: wave when happy, droop when nervous
  const int wave = happy ? ((ms / 120) & 1 ? -3 : 0) : (nervous ? 2 : 0);
  c.fillRect(cx - w - 4, cy - 2 + wave, 4, 4, clay);
  c.fillRect(cx + w + 1, cy - 2 - wave, 4, 4, clay);

  // eyes
  const bool blink = (ms % 3700) < 140;
  const int ex = gLookX;
  for (int side = -1; side <= 1; side += 2) {
    const int x = cx + side * 6 + ex - 1;
    if (sleeping || blink) {
      c.hline(x, x + 2, cy - 3, kInk);
    } else if (happy) {  // ^ ^
      c.pset(x, cy - 3, kInk);
      c.pset(x + 1, cy - 4, kInk);
      c.pset(x + 2, cy - 3, kInk);
    } else if (nervous) {  // tiny darting pupils
      c.fillRect(x + ((ms / 200) & 1), cy - 4, 2, 2, kInk);
    } else {
      c.fillRect(x, cy - 6, 3, 5, kInk);
      c.pset(x + 1 + (ex > 0), cy - 5, col::WHITE);
    }
  }
  // cheeks + mouth
  if (happy) {
    c.fillRect(cx - 12, cy + 1, 3, 2, col::HOTPINK);
    c.fillRect(cx + 10, cy + 1, 3, 2, col::HOTPINK);
    c.hline(cx - 2, cx + 2, cy + 3, kInk);
  } else if (ms < gChompUntil) {
    const bool open = (ms / 90) & 1;
    c.fillRect(cx - 2, cy + 1, 5, open ? 4 : 1, kInk);
  } else if (nervous) {
    for (int x = -3; x <= 3; ++x) c.pset(cx + x, cy + 3 + ((x + static_cast<int>(ms / 60)) & 1), kInk);
    c.fillRect(cx + w + 2, cy - 10 + static_cast<int>((ms / 120) % 6), 2, 3, col::ICE);  // sweat drop
  } else if (!strcmp(moodName, "HUNGRY")) {
    c.fillRect(cx - 1, cy + 2, 3, 3, kInk);  // little "o"
  } else if (!sleeping) {
    c.hline(cx - 1, cx + 1, cy + 3, kInk);
  }
}

void byteDraw(Canvas& c, const Telemetry& t) {
  const uint32_t ms = t.ms;
  c.clear(col::VOID);
  // starfield of data motes
  for (int i = 0; i < 40; ++i) {
    const uint32_t h = hash(i * 7919);
    const int x = static_cast<int>((h % 120 + ms / (20 + h % 40)) % 120);
    const int y = static_cast<int>(10 + (h >> 8) % 100);
    c.pset(x, y, (h & 3) ? uint8_t(col::INDIGO) : neon(i));
  }
  header(c, "BYTE.DAEMON", t);

  const char* const* lines = nullptr;
  int n = 0;
  const char* m = mood(t, &lines, &n);
  if (t.ms - gSpeechStart > 6000 || gSpeech >= n) {
    gSpeechStart = t.ms;
    gSpeech = static_cast<int>(rnd() % n);
  }
  // eating: steps since the last frame become food
  if (t.stepsToday > gLastSteps) {
    if (gLastSteps) {
      gAte = static_cast<int>(t.stepsToday - gLastSteps);
      gChompUntil = t.ms + 1200;
      termLog("> BYTE ATE %d STEPS", gAte);
      haptic({hal_fx::kSoft});
    }
    gLastSteps = t.stepsToday;
  }
  const uint8_t body = !strcmp(m, "HYPER")      ? col::YELLOW
                       : !strcmp(m, "NERVOUS")  ? col::STEEL
                       : !strcmp(m, "HUNGRY")   ? col::ORANGE
                       : !strcmp(m, "STUFFED")  ? col::LIME
                       : !strcmp(m, "DREAMING") ? col::VIOLET
                       : !strcmp(m, "HAPPY")    ? col::HOTPINK
                                                : col::CYAN;
  const bool dreaming = !strcmp(m, "DREAMING");
  const bool nervous = !strcmp(m, "NERVOUS");
  const int bob = static_cast<int>(sinf(ms / (dreaming ? 1200.0f : 400.0f)) * (dreaming ? 1.5f : 3.0f));
  const int jit = nervous ? static_cast<int>(rnd() % 3) - 1 : 0;
  const int gx = 42 + jit, gy = 58 + bob + (dreaming ? 6 : 0);
  // shadow
  c.ditherRect(gx - 14, 74, 29, 2, col::INDIGO, 8);
  drawCritter(c, gx, gy, ms, m);
  if (dreaming) {  // floating Zzz
    for (int k = 0; k < 3; ++k) {
      const int ph = static_cast<int>((ms / 30 + k * 40) % 120);
      drawText(c, k == 1 ? kFontSmall : kFontTiny, gx + 14 + ph / 8, gy - 14 - ph / 4, "Z",
               ph < 80 ? uint8_t(col::ICE) : uint8_t(col::INDIGO));
    }
  }
  if (ms < gChompUntil) {
    char yum[12];
    snprintf(yum, sizeof(yum), "+%d", gAte);
    drawText(c, kFontTiny, gx + 16, gy + 6 - static_cast<int>((gChompUntil - ms) / 100), yum, col::LIME);
  }

  // speech bubble with typewriter
  const char* say = lines[gSpeech % n];
  const int shown = static_cast<int>((t.ms - gSpeechStart) / 45);
  char b[40];
  snprintf(b, sizeof(b), "%.*s", shown, say);
  const int bw = textWidth(kFontTiny, say) + 6;
  const int bx = 4, by = 14;
  c.fillRect(bx, by, bw > 112 ? 112 : bw, 11, col::WHITE);
  c.fillRect(bx + 1, by + 1, (bw > 112 ? 112 : bw) - 2, 9, col::BLACK);
  c.line(gx - 2, by + 11, gx - 6, by + 18, col::WHITE);
  drawText(c, kFontTiny, bx + 3, by + 3, b, body);

  // stats panel
  const int px = 78;
  neonFrame(c, px, 30, 40, 63, static_cast<int>(ms / 90));
  drawText(c, kFontTiny, px + 3, 33, "MOOD", col::STEEL);
  drawText(c, kFontTiny, px + 3, 39, m, body);
  drawText(c, kFontTiny, px + 3, 47, "ENERGY", col::STEEL);
  bar(c, px + 3, 53, 11, t.battPct, t.battPct > 20 ? col::LIME : col::RED, col::ASH);
  drawText(c, kFontTiny, px + 3, 60, "LVL", col::STEEL);
  snprintf(b, sizeof(b), "%d", 1 + gPets / 5);
  drawText(c, kFontTiny, px + 20, 60, b, col::YELLOW);
  drawText(c, kFontTiny, px + 3, 67, "PETS", col::STEEL);
  snprintf(b, sizeof(b), "%d", gPets);
  drawText(c, kFontTiny, px + 22, 67, b, col::HOTPINK);
  drawText(c, kFontTiny, px + 3, 74, "FOOD", col::STEEL);
  bar(c, px + 3, 80, 11, satiety(t), col::ORANGE, col::ASH);
  snprintf(b, sizeof(b), "%lu ST", static_cast<unsigned long>(t.stepsToday));
  drawText(c, kFontTiny, px + 3, 86, b, col::ICE);

  // hearts
  for (auto& h : gHearts) {
    if (!h.live) continue;
    h.y += h.vy;
    if (h.y < 12) {
      h.live = false;
      continue;
    }
    drawText(c, kFontSmall, static_cast<int>(h.x), static_cast<int>(h.y), "\x86", col::HOTPINK);
  }
  drawTextAligned(c, kFontTiny, 42, 100, dreaming ? "SHH... SLEEPING" : "TAP TO PET", (ms / 700) & 1 ? col::GRAPHITE : col::STEEL, Align::Center);
  pageDots(c);
}

void byteTap(int x, int y, const Telemetry& t) {
  gLookX = x < 36 ? -2 : (x > 48 ? 2 : 0);
  if (x >= 20 && x <= 64 && y >= 40 && y <= 76) {
    ++gPets;
    gLastPet = t.ms;
    gSpeechStart = 0;
    for (auto& h : gHearts) {
      if (!h.live) {
        h = {static_cast<float>(30 + rnd() % 20), 50.0f, -0.8f - (rnd() % 10) / 10.0f, true};
      }
    }
    termLog("> BYTE PETTED x%d", gPets);
    haptic({hal_fx::kPulse, hal_fx::kPulse, hal_fx::kPulse, hal_fx::kSoft});  // purr
    ledFlash();
  } else {
    haptic({hal_fx::kSoft});
  }
}

// =============================================================================
//  2 - SAT: GNSS radar
// =============================================================================
void satDraw(Canvas& c, const Telemetry& t) {
  const uint32_t ms = t.ms;
  c.clear(col::BLACK);
  header(c, "SAT.LINK", t);
  const int cx = 46, cy = 64, R = 40;
  for (int r = 10; r <= R; r += 10) c.circle(cx, cy, r, r == R ? col::TEAL : col::NAVY);
  c.hline(cx - R, cx + R, cy, col::NAVY);
  c.vline(cx, cy - R, cy + R, col::NAVY);
  drawText(c, kFontTiny, cx - 1, cy - R - 6, "N", col::CYAN);

  const bool on = t.gpsOn;
  const float sweep = on ? (ms % 3000) / 3000.0f * 6.2832f : 0;
  if (on) {
    for (int k = 0; k < 10; ++k) {  // afterglow
      const float a = sweep - k * 0.06f;
      c.line(cx, cy, cx + static_cast<int>(cosf(a) * R), cy + static_cast<int>(sinf(a) * R),
             static_cast<uint8_t>(col::RAMP_CYAN + 15 - k));
    }
  }
  // satellites: deterministic pseudo sky positions, real count
  const int view = t.satsView > 24 ? 24 : t.satsView;
  for (int i = 0; i < view; ++i) {
    const uint32_t h = hash(i * 2654435761u + 77);
    const float az = (h % 3600) / 3600.0f * 6.2832f;
    const float el = ((h >> 12) % 90) / 90.0f;
    const int x = cx + static_cast<int>(cosf(az) * R * (1 - el));
    const int y = cy + static_cast<int>(sinf(az) * R * (1 - el));
    float d = sweep - az;
    while (d < 0) d += 6.2832f;
    const bool hot = d < 0.6f;
    const uint8_t sc = i < t.satsUsed ? col::MAGENTA : col::AMBER;
    c.fillRect(x - 1, y - 1, 3, 3, hot ? uint8_t(col::WHITE) : sc);
    if (hot) c.circle(x, y, 3, sc);
  }
  if (!on) drawTextAligned(c, kFontSmall, cx, cy - 3, "OFF", col::GRAPHITE, Align::Center);

  // side panel
  char b[32];
  const int px = 90;
  drawText(c, kFontTiny, px, 12, "L76K", col::STEEL);
  const char* state = !t.gpsPresent ? "N/A" : (t.gpsLock ? "LOCK" : (on ? "SCAN" : "IDLE"));
  drawText(c, kFontTiny, px, 19, state, t.gpsLock ? col::GREEN : (on ? col::AMBER : col::GRAPHITE));
  drawText(c, kFontTiny, px, 28, "USED", col::STEEL);
  snprintf(b, sizeof(b), "%d", t.satsUsed);
  drawText(c, kFontSmall, px, 34, b, col::MAGENTA);
  drawText(c, kFontTiny, px, 45, "VIEW", col::STEEL);
  snprintf(b, sizeof(b), "%d", t.satsView);
  drawText(c, kFontSmall, px, 51, b, col::AMBER);
  drawText(c, kFontTiny, px, 62, "NMEA", col::STEEL);
  snprintf(b, sizeof(b), "%lu", static_cast<unsigned long>(t.nmea));
  drawText(c, kFontTiny, px, 68, b, col::CYAN);

  if (t.gpsLock) {
    snprintf(b, sizeof(b), "%+.4f %+.4f", t.lat, t.lon);
    drawTextAligned(c, kFontTiny, 60, 107, b, col::LIME, Align::Center);
  } else {
    drawTextAligned(c, kFontTiny, 60, 107, on ? "SEEKING SKY... GO OUTSIDE" : "TAP TO WAKE THE RADIO",
                    (ms / 600) & 1 ? col::STEEL : col::GRAPHITE, Align::Center);
  }
  pageDots(c);
}

void satTap(const Telemetry& t) {
  if (!t.gpsPresent || !gSvc.setGps) {
    haptic({hal_fx::kTriple});
    return;
  }
  gSvc.setGps(!t.gpsOn);
  termLog("> GPS RADIO %s", t.gpsOn ? "OFF" : "ON");
  haptic({hal_fx::kDouble});
  ledFlash();
}

// =============================================================================
//  3 - ORACLE
// =============================================================================
const char* const kFortunes[] = {
    "THE PACKET YOU SEEK IS ALREADY IN YOUR CACHE",
    "TRUST THE CHECKSUM, NOT THE SENDER",
    "A STRANGER WILL OFFER YOU A USB STICK. DECLINE",
    "YOUR NEXT COMMIT WILL COMPILE ON THE FIRST TRY",
    "THE NEON NEVER SLEEPS. YOU SHOULD",
    "SOMEWHERE A SATELLITE IS THINKING OF YOU",
    "REBOOT YOUR EXPECTATIONS, NOT YOUR FRIENDS",
    "THE FIREWALL IS A MIRROR",
    "BUY SOLDER. TOMORROW IT RAINS RESISTORS",
    "THE CLOCK IS RIGHT. THE CALENDAR LIES",
    "ALL SIGNALS DECAY. SEND YOURS NOW",
    "YOUR GHOST IS HAPPY. FEED IT ANYWAY",
    "THE ANSWER IS 0x2A. THE QUESTION IS ENCRYPTED",
    "AVOID ROOFTOPS WITH BAD WIFI",
    "AN OLD PROTOCOL WILL SAVE YOU",
    "THE CITY REMEMBERS EVERY STEP YOU TAKE",
};
constexpr int kFortuneCount = sizeof(kFortunes) / sizeof(*kFortunes);
int gFortune = -1;
uint32_t gAskStart = 0;

void oracleDraw(Canvas& c, const Telemetry& t) {
  const uint32_t ms = t.ms;
  c.clear(col::BLACK);
  // concentric sigil with flowing neon
  const int cx = 60, cy = 50;
  for (int r = 4; r < 34; r += 3) c.circle(cx, cy, r, neon(r / 3 - static_cast<int>(ms / 70)));
  for (int k = 0; k < 6; ++k) {
    const float a = k * 1.0472f + ms / 2000.0f;
    c.line(cx, cy, cx + static_cast<int>(cosf(a) * 36), cy + static_cast<int>(sinf(a) * 36), col::PLUM);
  }
  // the eye
  c.fillCircle(cx, cy, 9, col::WHITE);
  const int px = static_cast<int>(sinf(ms / 900.0f) * 3);
  c.fillCircle(cx + px, cy, 4, col::MAGENTA);
  c.fillCircle(cx + px, cy, 2, col::BLACK);
  if ((ms % 4100) < 120) c.fillRect(cx - 10, cy - 9, 21, 18, col::BLACK);  // blink
  header(c, "ORACLE", t);

  if (gFortune < 0) {
    drawTextAligned(c, kFontTiny, 60, 92, "ASK THE NET A QUESTION", col::CYAN, Align::Center);
    drawTextAligned(c, kFontTiny, 60, 100, "THEN TAP THE EYE", (ms / 500) & 1 ? col::MAGENTA : col::PLUM,
                    Align::Center);
  } else {
    // typewriter reveal on two lines, with glitch while typing
    const char* f = kFortunes[gFortune];
    const int shown = static_cast<int>((ms - gAskStart) / 35);
    const int len = static_cast<int>(strlen(f));
    char l1[32] = {}, l2[32] = {};
    int split = len;
    if (len > 26) {
      split = 26;
      while (split > 0 && f[split] != ' ') --split;
    }
    snprintf(l1, sizeof(l1), "%.*s", split < shown ? split : shown, f);
    if (shown > split + 1) snprintf(l2, sizeof(l2), "%.*s", shown - split - 1, f + split + 1);
    drawTextAligned(c, kFontTiny, 60, 90, l1, col::AMBER, Align::Center);
    drawTextAligned(c, kFontTiny, 60, 98, l2, col::AMBER, Align::Center);
    if (shown < len && (rnd() & 1)) {
      const int gy = 86 + static_cast<int>(rnd() % 20);
      uint8_t* row = c.row(gy);
      memmove(row + 2, row, 118);
    }
  }
  pageDots(c);
}

void oracleTap(const Telemetry& t) {
  int next;
  do {
    next = static_cast<int>(rnd() % kFortuneCount);
  } while (next == gFortune);
  gFortune = next;
  gAskStart = t.ms;
  termLog("> ORACLE QUERY #%d", next);
  haptic({hal_fx::kTriple, hal_fx::kRamp});
  ledFlash();
}

// =============================================================================
//  4 - ALARM
// =============================================================================
bool gRinging = false;
uint32_t gRingStart = 0, gLastBuzz = 0;
int gFiredYday = -1;             // day-of-year the alarm already fired
int gSnoozeH = -1, gSnoozeM = -1;
int gRingMinute = 0;             // minute of day the current ring started

void saveAlarm() {
  if (gSvc.saveAlarm) gSvc.saveAlarm(gAlarm);
}

void alarmDraw(Canvas& c, const Telemetry& t) {
  const uint32_t ms = t.ms;
  c.clear(col::BLACK);
  // rising sun bars behind
  for (int i = 0; i < 6; ++i) {
    const int y = 70 + i * 7;
    c.ditherRect(0, y, 120, 4, gAlarm.enabled ? uint8_t(col::RAMP_SUNSET + 2 + i * 2) : uint8_t(col::ASH), 6 + i);
  }
  header(c, "ALARM", t);
  char b[24];
  snprintf(b, sizeof(b), "%02d:%02d", gAlarm.hour, gAlarm.minute);
  drawText(c, kFontSeg, 25, 16, "88:88", col::NIGHT);
  const uint8_t on = gAlarm.enabled ? uint8_t(col::MAGENTA) : uint8_t(col::GRAPHITE);
  drawText(c, kFontSeg, 24, 16, b, gAlarm.enabled ? uint8_t(col::BLUE) : uint8_t(col::BLACK));
  drawText(c, kFontSeg, 25, 16, b, on);
  drawTextAligned(c, kFontTiny, 40, 42, "TAP +1H", col::CYAN, Align::Center);
  drawTextAligned(c, kFontTiny, 82, 42, "TAP +5M", col::CYAN, Align::Center);
  c.hline(60, 60, 14, col::BLACK);
  // switch
  const int sx = 34, sy = 52;
  neonFrame(c, sx, sy, 52, 14, static_cast<int>(ms / 80));
  c.fillRect(gAlarm.enabled ? sx + 27 : sx + 2, sy + 2, 23, 10, gAlarm.enabled ? uint8_t(col::LIME) : uint8_t(col::STEEL));
  drawTextAligned(c, kFontTiny, gAlarm.enabled ? sx + 38 : sx + 13, sy + 5, gAlarm.enabled ? "ARMED" : "OFF", col::BLACK,
                  Align::Center);
  if (gAlarm.enabled && t.timeValid) {
    int mins = (gAlarm.hour * 60 + gAlarm.minute) - (t.local.tm_hour * 60 + t.local.tm_min);
    if (mins <= 0) mins += 24 * 60;
    snprintf(b, sizeof(b), "IN %dH %02dM", mins / 60, mins % 60);
    const int w = textWidth(kFontTiny, b);
    c.fillRect(60 - w / 2 - 3, 104, w + 6, 9, col::BLACK);
    c.rect(60 - w / 2 - 3, 104, w + 6, 9, col::AMBER);
    drawTextAligned(c, kFontTiny, 60, 106, b, col::YELLOW, Align::Center);
  } else if (!t.timeValid) {
    drawTextAligned(c, kFontTiny, 60, 106, "CLOCK NOT SYNCED", (ms / 500) & 1 ? col::RED : col::BLOOD, Align::Center);
  }
  pageDots(c);
}

void alarmTap(int x, int y) {
  if (y < 48) {
    if (x < 60) {
      gAlarm.hour = static_cast<uint8_t>((gAlarm.hour + 1) % 24);
    } else {
      gAlarm.minute = static_cast<uint8_t>((gAlarm.minute + 5) % 60);
    }
    haptic({hal_fx::kSharp});
  } else {
    gAlarm.enabled = !gAlarm.enabled;
    termLog("> ALARM %s %02d:%02d", gAlarm.enabled ? "ARMED" : "OFF", gAlarm.hour, gAlarm.minute);
    haptic({gAlarm.enabled ? hal_fx::kRamp : hal_fx::kSoft});
    ledFlash();
  }
  gSnoozeH = gSnoozeM = -1;
  saveAlarm();
}

void ringDraw(Canvas& c, const Telemetry& t) {
  const uint32_t ms = t.ms;
  const bool flip = (ms / 250) & 1;
  c.clear(flip ? uint8_t(col::PLUM) : uint8_t(col::BLACK));
  for (int r = 0; r < 70; r += 6) c.circle(60, 46, r + static_cast<int>((ms / 20) % 6), neon(r / 6 + static_cast<int>(ms / 50)));
  char b[16];
  snprintf(b, sizeof(b), "%02d:%02d", t.local.tm_hour, t.local.tm_min);
  drawTextAligned(c, kFontSeg, 61, 34, b, col::MAGENTA, Align::Center);
  drawTextAligned(c, kFontSeg, 59, 34, b, col::CYAN, Align::Center);
  drawTextAligned(c, kFontSeg, 60, 34, b, col::WHITE, Align::Center);
  drawTextChroma(c, kFontSmall, 60 - textWidth(kFontSmall, "WAKE UP") / 2, 66, "WAKE UP", col::YELLOW);
  drawTextAligned(c, kFontTiny, 60, 78, "NETRUNNER", flip ? col::CYAN : col::MAGENTA, Align::Center);
  drawTextAligned(c, kFontTiny, 60, 96, "TAP = SNOOZE 5M", col::SILVER, Align::Center);
  drawTextAligned(c, kFontTiny, 60, 104, "BUTTON = STOP", col::SILVER, Align::Center);
  if (rnd() & 1) {
    uint8_t* row = c.row(static_cast<int>(rnd() % 120));
    memmove(row + 4, row, 116);
  }
}

// =============================================================================
//  5 - HOME: Home Assistant light switch
// =============================================================================
constexpr int kBtnX = 60, kBtnY = 54, kBtnR = 24;
constexpr int kPillX = 36, kPillY = 103, kPillW = 48, kPillH = 11;
uint32_t gHaHintUntil = 0;
uint32_t gHaSeenSeq = 0;
uint32_t gHaResultMs = 0;
uint32_t gHaLastRefreshMs = 0;
bool gHaResultOk = false;

void bulb(Canvas& c, int cx, int cy, bool lit, uint32_t ms) {
  const uint8_t glass = lit ? uint8_t(col::YELLOW) : uint8_t(col::GRAPHITE);
  c.fillCircle(cx, cy - 4, 9, glass);
  c.fillRect(cx - 4, cy + 4, 9, 3, glass);
  c.fillRect(cx - 4, cy + 8, 9, 2, col::SILVER);
  c.fillRect(cx - 3, cy + 11, 7, 2, col::SILVER);
  c.fillRect(cx - 1, cy + 13, 3, 1, col::STEEL);
  // filament
  c.line(cx - 3, cy + 2, cx - 1, cy - 4, lit ? uint8_t(col::WHITE) : uint8_t(col::ASH));
  c.line(cx - 1, cy - 4, cx + 1, cy + 0, lit ? uint8_t(col::WHITE) : uint8_t(col::ASH));
  c.line(cx + 1, cy + 0, cx + 3, cy - 4, lit ? uint8_t(col::WHITE) : uint8_t(col::ASH));
  c.line(cx + 3, cy - 4, cx + 3, cy + 2, lit ? uint8_t(col::WHITE) : uint8_t(col::ASH));
  if (lit) {
    c.fillRect(cx - 6, cy - 9, 2, 3, col::WHITE);  // highlight
    for (int k = 0; k < 8; ++k) {                  // rays
      const float a = k * 0.7854f + ms / 1500.0f;
      const int r0 = 13 + static_cast<int>((ms / 90 + k) % 3);
      c.line(cx + static_cast<int>(cosf(a) * r0), cy - 4 + static_cast<int>(sinf(a) * r0),
             cx + static_cast<int>(cosf(a) * (r0 + 4)), cy - 4 + static_cast<int>(sinf(a) * (r0 + 4)), col::AMBER);
    }
  }
}

void homeDraw(Canvas& c, const Telemetry& t) {
  const uint32_t ms = t.ms;
  const bool on = t.haLight == 1;
  c.clear(col::BLACK);
  // background: house "blueprint" lines, warm when the lights are on
  for (int y = 10; y < 116; y += 6) c.hline(0, 119, y, on ? uint8_t(col::RAMP_SUNSET + 1) : uint8_t(col::NIGHT));
  for (int x = 4; x < 120; x += 12) c.vline(x, 10, 115, on ? uint8_t(col::RAMP_SUNSET + 1) : uint8_t(col::NIGHT));
  header(c, "HOME.LINK", t);

  if (!t.haConfigured) {
    drawTextAligned(c, kFontSmall, 60, 34, "NO CONFIG", col::RED, Align::Center);
    drawTextAligned(c, kFontTiny, 60, 52, "COPY include/", col::SILVER, Align::Center);
    drawTextAligned(c, kFontTiny, 60, 60, "secrets.example.h", col::CYAN, Align::Center);
    drawTextAligned(c, kFontTiny, 60, 68, "TO secrets.h", col::SILVER, Align::Center);
    drawTextAligned(c, kFontTiny, 60, 80, "AND REFLASH", (ms / 500) & 1 ? col::MAGENTA : col::PLUM, Align::Center);
    pageDots(c);
    return;
  }

  // the button
  const bool busy = t.haBusy;
  const bool err = t.haPhase == 4;
  const bool flash = gHaResultMs && ms - gHaResultMs < 400;
  c.fillCircle(kBtnX, kBtnY, kBtnR, on ? uint8_t(col::RAMP_SUNSET + 3) : uint8_t(col::DEEP));
  c.circle(kBtnX, kBtnY, kBtnR, on ? uint8_t(col::YELLOW) : uint8_t(col::STEEL));
  if (busy) {  // spinning neon arc while Wi-Fi / HTTP is in flight
    for (int k = 0; k < 24; ++k) {
      const float a = k * 0.2618f + ms / 180.0f;
      const uint8_t cc = k < 10 ? neon(k + static_cast<int>(ms / 40)) : uint8_t(col::PLUM);
      for (int r = kBtnR + 2; r <= kBtnR + 4; ++r)
        c.pset(kBtnX + static_cast<int>(cosf(a) * r), kBtnY + static_cast<int>(sinf(a) * r), cc);
    }
  } else if (flash) {
    c.circle(kBtnX, kBtnY, kBtnR + 3 + static_cast<int>((ms - gHaResultMs) / 60),
             gHaResultOk ? uint8_t(col::LIME) : uint8_t(col::RED));
  } else {
    neonFrame(c, kBtnX - kBtnR - 4, kBtnY - kBtnR - 4, 2 * kBtnR + 9, 2 * kBtnR + 9, static_cast<int>(ms / 80));
  }
  bulb(c, kBtnX, kBtnY - 2, on, ms);

  // labels
  drawTextChroma(c, kFontSmall, 60 - textWidth(kFontSmall, t.haLabel) / 2, 87, t.haLabel, on ? col::YELLOW : col::CYAN);
  const char* stateTxt = t.haLight == 1 ? "LIGHTS: ON" : t.haLight == 2 ? "LIGHTS: OFF"
                       : t.haLight == 3 ? "LIGHTS: UNAVAILABLE" : "LIGHTS: ???";
  const bool hint = gHaHintUntil && ms < gHaHintUntil;
  const char* line = hint ? "TAP LINK FIRST" : (busy || err || !t.haLinked) ? t.haMsg : stateTxt;
  if (!line[0]) line = "OFFLINE";
  const uint8_t lc = busy ? uint8_t(col::AMBER) : err ? ((ms / 300) & 1 ? uint8_t(col::RED) : uint8_t(col::BLOOD))
                   : on ? uint8_t(col::YELLOW) : uint8_t(col::STEEL);
  drawTextAligned(c, kFontTiny, 60, 96, line, hint ? uint8_t(col::MAGENTA) : lc, Align::Center);

  // LINK pill: the user owns the Wi-Fi link
  const bool linking = busy && !t.haLinked && t.haPhase == 1;
  const uint8_t pc = t.haLinked ? uint8_t(col::LIME) : linking ? uint8_t(col::AMBER) : uint8_t(col::CYAN);
  if (t.haLinked) {
    c.fillRect(kPillX, kPillY, kPillW, kPillH, pc);
  } else {
    c.rect(kPillX, kPillY, kPillW, kPillH, pc);
    if (linking) c.fillRect(kPillX + 1, kPillY + 1, static_cast<int>((ms / 40) % (kPillW - 2)), kPillH - 2, col::PLUM);
  }
  drawTextAligned(c, kFontTiny, 60, kPillY + 3, t.haLinked ? "UNLINK" : linking ? "CANCEL" : "LINK",
                  t.haLinked ? uint8_t(col::BLACK) : pc, Align::Center);

  // footer: rssi bars + network + age of the last answer
  char b[24];
  const int bars = !t.haLinked ? 0 : t.haRssi > -55 ? 4 : t.haRssi > -67 ? 3 : t.haRssi > -78 ? 2 : 1;
  for (int i = 0; i < 4; ++i) c.fillRect(3 + i * 3, 113 - i * 2, 2, 2 + i * 2, i < bars ? uint8_t(col::CYAN) : uint8_t(col::ASH));
  if (t.haLinked && t.haLastOkMs) {
    const unsigned long age = (ms - t.haLastOkMs) / 1000;
    if (age < 60) snprintf(b, sizeof(b), "%lus", age);
    else snprintf(b, sizeof(b), "%luM", age / 60);
    drawTextAligned(c, kFontTiny, 117, 110, b, col::GRAPHITE, Align::Right);
  }
  snprintf(b, sizeof(b), "%.20s", t.haLinked ? t.haSsid : "TAP BULB = TOGGLE");
  drawTextAligned(c, kFontTiny, 60, 10, b, t.haLinked ? uint8_t(col::TEAL) : uint8_t(col::GRAPHITE), Align::Center);
  pageDots(c);
}

void homeTap(int x, int y, const Telemetry& t) {
  if (!t.haConfigured) {
    haptic({hal_fx::kTriple});
    return;
  }
  bool queued = false;
  if (y >= kPillY - 4 && x >= kPillX - 6 && x <= kPillX + kPillW + 6) {  // LINK pill
    const bool linking = t.haBusy && !t.haLinked;
    if (linking && gSvc.haLink) {  // acts as cancel while linking
      queued = gSvc.haLink(false);
      if (queued) termLog("> HA LINK CANCEL");
    } else if (t.haLinked && gSvc.haLink) {
      queued = gSvc.haLink(false);
      if (queued) termLog("> HA UNLINK");
    } else if (gSvc.haLink) {
      queued = gSvc.haLink(true);
      if (queued) termLog("> HA LINK REQUEST");
    }
  } else {
    const int dx = x - kBtnX, dy = y - kBtnY;
    if (dx * dx + dy * dy > (kBtnR + 6) * (kBtnR + 6)) return;
    if (!t.haLinked) {
      gHaHintUntil = t.ms + 1500;
      haptic({hal_fx::kTriple});
      return;
    }
    queued = gSvc.haToggle && gSvc.haToggle();
    if (queued) termLog("> HA TOGGLE %s", t.haEntity);
  }
  if (queued) {
    haptic({hal_fx::kStrong});
    ledFlash();
  } else {
    haptic({hal_fx::kSoft});
  }
}

// Called when the HOME screen becomes visible: refresh the state if linked.
void homeEnter(const Telemetry& t) {
  if (!t.haConfigured || !t.haLinked || !gSvc.haRefresh) return;
  if (gHaLastRefreshMs && t.ms - gHaLastRefreshMs < 10000) return;
  if (gSvc.haRefresh()) gHaLastRefreshMs = t.ms;
}

// Feedback when a request completes (any screen).
uint8_t gHaLastLight = 0;

void homeTick(const Telemetry& t) {
  if (t.haSeq == gHaSeenSeq) return;
  if (t.haBackground) {  // quiet 30 s poll: only speak up when something changed
    gHaSeenSeq = t.haSeq;
    if (t.haPhase == 3 && t.haLight != gHaLastLight && gHaLastLight != 0) termLog("> HA REMOTE: %s", t.haMsg);
    if (t.haPhase == 3) gHaLastLight = t.haLight;
    return;
  }
  if (t.haPhase == 3) gHaLastLight = t.haLight;
  const bool fresh = t.haLastOkMs == 0 || t.ms - t.haLastOkMs < 3000 || t.haPhase == 4;
  gHaSeenSeq = t.haSeq;
  gHaResultMs = t.ms;
  gHaResultOk = t.haPhase == 3;
  if (t.haPhase == 0) {  // link dropped (user, idle timer or lost)
    termLog("> HA %s", t.haMsg);
    if (gScreen == 5) haptic({hal_fx::kSoft});
  } else if (gHaResultOk) {
    termLog("> HA ACK: %s", t.haMsg);
    if (gScreen == 5 && fresh) haptic({hal_fx::kDouble});
  } else {
    termLog("> HA ERR: %s", t.haMsg);
    if (gScreen == 5 && fresh) haptic({hal_fx::kBuzz});
  }
}

// =============================================================================
//  6 - QUOTA: Claude weekly usage
// =============================================================================
uint32_t gQuotaLastRefreshMs = 0;

void fmtCountdown(char* b, size_t n, uint32_t resetAt, uint32_t now) {
  if (!resetAt || !now) {
    snprintf(b, n, "RESET: ???");
    return;
  }
  if (resetAt <= now) {
    snprintf(b, n, "RESET: NOW");
    return;
  }
  const uint32_t d = resetAt - now;
  if (d >= 86400) snprintf(b, n, "RESET %luD %02luH", (unsigned long)(d / 86400), (unsigned long)(d % 86400 / 3600));
  else snprintf(b, n, "RESET %luH %02luM", (unsigned long)(d / 3600), (unsigned long)(d % 3600 / 60));
}

void quotaDraw(Canvas& c, const Telemetry& t) {
  const uint32_t ms = t.ms;
  c.clear(col::BLACK);
  // falling token rain
  for (int i = 0; i < 24; ++i) {
    const uint32_t h = hash(i * 131 + 7);
    const int x = static_cast<int>(h % 118);
    const int y = static_cast<int>((h >> 9) % 120 + ms / (30 + h % 50)) % 112 + 8;
    drawText(c, kFontTiny, x, y, (h & 1) ? "1" : "0", (h & 6) ? uint8_t(col::NIGHT) : uint8_t(col::PLUM));
  }
  header(c, "CLAUDE.QUOTA", t);
  if (!t.haConfigured) {
    drawTextAligned(c, kFontTiny, 60, 50, "NEEDS HOME.LINK CONFIG", col::RED, Align::Center);
    pageDots(c);
    return;
  }
  const int cx = 40, cy = 56, R = 26;
  char b[40];
  if (t.quotaWeek < 0) {
    c.circle(cx, cy, R, col::GRAPHITE);
    drawTextAligned(c, kFontSmall, cx, cy - 3, "??", col::GRAPHITE, Align::Center);
  } else {
    const float left = 100.0f - (t.quotaWeek > 100 ? 100 : t.quotaWeek);
    // ring gauge: lit arc = what is left this week, clockwise from the top
    const int segs = 48, lit = static_cast<int>(left / 100.0f * segs + 0.5f);
    const uint8_t warm = left < 15 ? uint8_t(col::RED) : left < 40 ? uint8_t(col::AMBER) : uint8_t(kClay);
    for (int k = 0; k < segs; ++k) {
      const float a = -1.5708f + k * 6.2832f / segs;
      const uint8_t cc = k < lit ? (k == lit - 1 && ((ms / 250) & 1) ? uint8_t(col::WHITE) : warm) : uint8_t(col::ASH);
      for (int r = R - 4; r <= R; ++r) c.pset(cx + static_cast<int>(cosf(a) * r), cy + static_cast<int>(sinf(a) * r), cc);
    }
    neonFrame(c, cx - R - 4, cy - R - 4, 2 * R + 9, 2 * R + 9, static_cast<int>(ms / 90));
    snprintf(b, sizeof(b), "%.0f%%", left);
    drawTextAligned(c, kFontSmall, cx, cy - 6, b, col::WHITE, Align::Center);
    drawTextAligned(c, kFontTiny, cx, cy + 4, "LEFT", col::SILVER, Align::Center);
  }
  // side panel
  const int px = 76;
  drawText(c, kFontTiny, px, 14, "WEEK", col::STEEL);
  snprintf(b, sizeof(b), t.quotaWeek < 0 ? "--" : "%.0f%% USED", t.quotaWeek);
  drawText(c, kFontTiny, px, 21, b, kClayLight);
  drawText(c, kFontTiny, px, 32, "5 HOUR", col::STEEL);
  if (t.quota5h >= 0) {
    bar(c, px, 39, 13, static_cast<int>(100 - t.quota5h), t.quota5h > 85 ? uint8_t(col::RED) : uint8_t(col::CYAN), col::ASH);
    snprintf(b, sizeof(b), "%.0f%% USED", t.quota5h);
    drawText(c, kFontTiny, px, 46, b, col::CYAN);
  } else {
    drawText(c, kFontTiny, px, 39, "--", col::GRAPHITE);
  }
  // countdowns + status
  fmtCountdown(b, sizeof(b), t.quotaWeekReset, t.nowEpoch);
  drawTextAligned(c, kFontTiny, 60, 90, b, col::AMBER, Align::Center);
  if (t.quota5hReset && t.quota5h >= 0) {
    char b2[28];
    fmtCountdown(b2, sizeof(b2), t.quota5hReset, t.nowEpoch);
    snprintf(b, sizeof(b), "5H %s", b2);
    drawTextAligned(c, kFontTiny, 60, 98, b, col::STEEL, Align::Center);
  }
  char age[28] = "";
  if (t.quotaUpdated && t.nowEpoch > t.quotaUpdated) {
    const uint32_t d = t.nowEpoch - t.quotaUpdated;
    if (d < 120) snprintf(age, sizeof(age), "SYNCED JUST NOW");
    else if (d < 7200) snprintf(age, sizeof(age), "SYNCED %luM AGO", (unsigned long)(d / 60));
    else if (d < 172800) snprintf(age, sizeof(age), "SYNCED %luH AGO", (unsigned long)(d / 3600));
    else snprintf(age, sizeof(age), "SYNCED %luD AGO", (unsigned long)(d / 86400));
  }
  const char* foot = t.haBusy ? "SYNCING..." : t.quotaWeek < 0 ? (t.haLinked ? "NO DATA: RUN CLAUDE CODE" : "TAP = LINK + SYNC")
                   : age[0] ? age : t.haLinked ? "TAP = REFRESH" : "TAP = LINK + SYNC";
  drawTextAligned(c, kFontTiny, 60, 108, foot, t.haBusy ? uint8_t(col::AMBER) : uint8_t(col::GRAPHITE), Align::Center);
  pageDots(c);
}

void quotaRefresh(const Telemetry& t, bool force) {
  if (!t.haConfigured) return;
  bool queued = false;
  if (!t.haLinked) {
    // Entering the screen never powers the radio; a tap links (which syncs).
    if (force && !t.haBusy && gSvc.haLink) queued = gSvc.haLink(true);
  } else if (force || !gQuotaLastRefreshMs || t.ms - gQuotaLastRefreshMs > 60000) {
    queued = gSvc.haRefresh && gSvc.haRefresh();
  }
  if (queued) gQuotaLastRefreshMs = t.ms;
  if (force) {
    haptic({queued ? hal_fx::kSharp : hal_fx::kSoft});
    if (queued) ledFlash();
  }
}

// ---- telemetry-driven log -----------------------------------------------------
const char* const kChatter[] = {"ICE PROBE ....... OK", "DAEMON BYTE AWAKE", "TRACE: 7 HOPS",
                                "UPLINK: NONE", "SECTOR 0x7F CLEAN", "NEURAL BUS SYNC",
                                "ENTROPY POOL 98%", "WATCHDOG FED", "GHOST PROC IDLE",
                                "FIREWALL HOLDING", "CORP SCAN EVADED", "CACHE FLUSH OK",
                                "PROXY CHAIN x4", "KEYS ROTATED", "ROOFTOP RELAY UP"};

void tickLog(const Telemetry& t) {
  static uint32_t last = ~0u;
  const uint32_t s = t.ms / 1000;
  if (s == last) return;
  last = s;
  gCurHist[gCurHead] = t.battMa;
  gCurHead = (gCurHead + 1) % 44;
  switch (s % 5) {
    case 0: termLog("> PMU %.2fV %c%.0fMA", t.battMv / 1000.0f, t.charging ? '+' : '-', t.battMa); break;
    case 1: termLog("> HEAP %luK CPU %luMHZ", (unsigned long)t.heapK, (unsigned long)t.cpuMhz); break;
    case 2:
      if (t.gpsOn) {
        termLog("> GPS %s SAT %d/%d", t.gpsLock ? "LOCK" : "SCAN", t.satsUsed, t.satsView);
      } else {
        termLog("> DIE %.1fC RAIL 0x%02X", t.dieC, t.rails & 0xFF);
      }
      break;
    default: termLog("> %s", kChatter[rnd() % (sizeof(kChatter) / sizeof(*kChatter))]); break;
  }
}

}  // namespace

// =============================================================================
void termLog(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(gLog[gLogHead], sizeof(gLog[0]), fmt, ap);
  va_end(ap);
  gLogHead = (gLogHead + 1) % kLogLines;
  ++gLogCount;
}

void Shell::begin(const Services& svc) {
  gSvc = svc;
  for (auto& l : gLog) l[0] = '\0';
  termLog("> WRISTDECK OS ONLINE");
  termLog("> DAEMON BYTE SPAWNED");
  termLog("> SWIPE \x83\x84  HOLD = CRT");
}

void Shell::input(const Input& in, const Telemetry& t) {
  if (gRinging) {  // any touch snoozes
    stopAlarm(true);
    return;
  }
  switch (in.kind) {
    case InputKind::SwipeLeft:
    case InputKind::SwipeRight: {
      const int dir = in.kind == InputKind::SwipeLeft ? 1 : -1;
      gScreen = (gScreen + dir + kScreens) % kScreens;
      gTransition = true;
      gTransitionStart = t.ms;
      gTransitionDir = dir;
      haptic({hal_fx::kTransition});
      termLog("> SWITCH TO %s", kNames[gScreen]);
      if (gScreen == 5) homeEnter(t);
      if (gScreen == 6) quotaRefresh(t, false);
      break;
    }
    case InputKind::LongPress:
      if (gSvc.setCrt) gSvc.setCrt(!t.crt);
      termLog("> CRT MODE %s", t.crt ? "OFF" : "ON");
      haptic({hal_fx::kBuzz});
      break;
    case InputKind::Tap:
      if (gScreen == 0) ttyTap(in.x, in.y, t);
      if (gScreen == 1) byteTap(in.x, in.y, t);
      if (gScreen == 2) satTap(t);
      if (gScreen == 3) oracleTap(t);
      if (gScreen == 4) alarmTap(in.x, in.y);
      if (gScreen == 5) homeTap(in.x, in.y, t);
      if (gScreen == 6) quotaRefresh(t, true);
      break;
    default: haptic({hal_fx::kSoft}); break;
  }
}

void Shell::draw(Canvas& c, Palette& p, const Telemetry& t) {
  static bool palInit = false;
  if (!palInit) {
    palInit = true;
    p.ramp3(NEON, 8, hex(0x00F0FF), hex(0xB04CFF), hex(0xFF2BD6));
    p.ramp3(NEON + 8, 8, hex(0xFF2BD6), hex(0xFFB000), hex(0x00F0FF));
    p.set(kClay, hex(0xD97757));
    p.set(kClayDark, hex(0xA9533A));
    p.set(kClayLight, hex(0xF2A07E));
    p.set(kClayPale, hex(0xC9A99B));
    p.set(kInk, hex(0x1A1210));
  }
  p.rotate(NEON, kNeonLen, 1);  // flowing neon everywhere
  tickLog(t);
  homeTick(t);
  switch (gScreen) {
    case 0: ttyDraw(c, t); break;
    case 1: byteDraw(c, t); break;
    case 2: satDraw(c, t); break;
    case 3: oracleDraw(c, t); break;
    case 4: alarmDraw(c, t); break;
    case 5: homeDraw(c, t); break;
    default: quotaDraw(c, t); break;
  }
  if (gRinging) ringDraw(c, t);
  if (gTransition) {
    const uint32_t age = t.ms - gTransitionStart;
    if (age > 260) {
      gTransition = false;
    } else {
      // glitch wipe: shifted slices + noise bars, fading out
      const int strength = static_cast<int>(260 - age) / 8;
      for (int i = 0; i < 14; ++i) {
        const int y = static_cast<int>(rnd() % 120);
        const int h = 1 + static_cast<int>(rnd() % 6);
        const int sh = gTransitionDir * static_cast<int>(rnd() % (strength + 1));
        for (int yy = y; yy < y + h && yy < 120; ++yy) {
          uint8_t tmp[120];
          memcpy(tmp, c.row(yy), 120);
          for (int x = 0; x < 120; ++x) c.row(yy)[x] = tmp[(x - sh + 240) % 120];
        }
      }
      if (age < 120) c.fillRect(0, static_cast<int>(rnd() % 120), 120, 1, neon(static_cast<int>(rnd())));
    }
  }
}

}  // namespace ui

namespace ui {

void Shell::setAlarm(const AlarmConfig& a) { gAlarm = a; }
bool Shell::ringing() const { return gRinging; }

void Shell::stopAlarm(bool snooze) {
  if (!gRinging) return;
  gRinging = false;
  if (snooze) {
    // snooze target relative to the ring start, 5 minutes later
    const int m = (gRingMinute + 5) % (24 * 60);
    gSnoozeH = m / 60;
    gSnoozeM = m % 60;
    termLog("> SNOOZE UNTIL %02d:%02d", gSnoozeH, gSnoozeM);
  } else {
    gSnoozeH = gSnoozeM = -1;
    termLog("> ALARM STOPPED. GOOD MORNING");
  }
  haptic({hal_fx::kDouble});
}

bool Shell::alarmTick(const Telemetry& t) {
  if (gRinging) {
    if (t.ms - gLastBuzz > 1300) {
      gLastBuzz = t.ms;
      haptic({hal_fx::kBuzz, hal_fx::kBuzz, hal_fx::kStrong, hal_fx::kStrong});
      ledFlash();
    }
    if (t.ms - gRingStart > 5UL * 60 * 1000) stopAlarm(true);  // auto-snooze after 5 min
    return false;
  }
  if (!t.timeValid) return false;
  const int h = t.local.tm_hour, m = t.local.tm_min;
  const bool snoozeHit = gSnoozeH == h && gSnoozeM == m && t.local.tm_sec < 5;
  const bool alarmHit = gAlarm.enabled && gAlarm.hour == h && gAlarm.minute == m && gFiredYday != t.local.tm_yday;
  if (!snoozeHit && !alarmHit) return false;
  if (alarmHit) gFiredYday = t.local.tm_yday;
  if (snoozeHit) gSnoozeH = gSnoozeM = -1;
  gRinging = true;
  gRingMinute = h * 60 + m;
  gRingStart = gLastBuzz = t.ms;
  termLog("> ALARM %02d:%02d RINGING", h, m);
  return true;
}

}  // namespace ui
