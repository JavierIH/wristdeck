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
constexpr int kScreens = 5;
const char* const kNames[kScreens] = {"TTY0", "BYTE", "SAT", "ORACLE", "ALARM"};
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
  snprintf(b, sizeof(b), "%s%d%%", t.charging ? "\x85" : "", t.battPct);
  const uint8_t bc = t.charging ? col::YELLOW : (t.battPct > 20 ? col::LIME : col::RED);
  drawTextAligned(c, kFontTiny, 118, 1, b, bc, Align::Right);
  if (t.timeValid) {
    snprintf(b, sizeof(b), "%02d:%02d", t.local.tm_hour, t.local.tm_min);
    drawTextAligned(c, kFontTiny, 72, 1, b, col::CYAN, Align::Center);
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

void ttyDraw(Canvas& c, const Telemetry& t) {
  const uint32_t ms = t.ms, s = ms / 1000;
  c.clear(col::BLACK);
  // faint background grid of hex noise
  for (int r = 0; r < 19; ++r) {
    const uint32_t v = hash(r * 977 + s * 13);
    char b[4];
    snprintf(b, sizeof(b), "%02X", static_cast<unsigned>(v & 0xFF));
    drawText(c, kFontTiny, 1, 9 + r * 6, b, (r + s) % 6 == 0 ? col::CYAN : ((r & 1) ? col::DEEP : col::INDIGO));
  }
  for (int y = 9; y < 116; y += 2) c.pset(10, y, neon(y / 4 + static_cast<int>(ms / 80)));
  header(c, "TTY0", t);

  // clock: ghost segments + chromatic neon
  char b[40];
  if (t.timeValid) {
    snprintf(b, sizeof(b), "%02d:%02d", t.local.tm_hour, t.local.tm_min);
  } else {
    snprintf(b, sizeof(b), "%02lu:%02lu", (unsigned long)((s / 60) % 100), (unsigned long)(s % 60));
  }
  drawText(c, kFontSeg, 14, 11, "88:88", col::NIGHT);
  drawText(c, kFontSeg, 13, 11, b, col::MAGENTA);
  drawText(c, kFontSeg, 15, 11, b, col::BLUE);
  drawText(c, kFontSeg, 14, 11, b, col::CYAN);
  if (t.timeValid) {
    static const char* const kDays[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
    static const char* const kMon[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                       "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
    snprintf(b, sizeof(b), "%s %02d %s", kDays[t.local.tm_wday], t.local.tm_mday, kMon[t.local.tm_mon]);
    drawText(c, kFontTiny, 14, 36, b, col::AMBER);
    snprintf(b, sizeof(b), ":%02d", t.local.tm_sec);
    drawText(c, kFontTiny, 62, 36, b, col::HOTPINK);
  } else {
    drawText(c, kFontTiny, 14, 36, t.gpsOn ? "SYNC: SKY SEARCH" : "SYNC: NONE", (ms / 500) & 1 ? col::RED : col::BLOOD);
  }

  // status box
  const int rx = 86;
  neonFrame(c, rx, 10, 33, 33, static_cast<int>(ms / 70));
  snprintf(b, sizeof(b), "%.2fV", t.battMv / 1000.0f);
  drawText(c, kFontTiny, rx + 2, 12, b, col::LIME);
  snprintf(b, sizeof(b), "%c%.0fMA", t.charging ? '+' : '-', t.battMa);
  drawText(c, kFontTiny, rx + 2, 18, b, t.charging ? col::YELLOW : col::ICE);
  drawText(c, kFontTiny, rx + 2, 24, t.usb ? "USB \x85" : "USB -", t.usb ? col::YELLOW : col::STEEL);
  const char* gps = !t.gpsPresent ? "GPS X" : (t.gpsLock ? "GPS \x89" : (t.gpsOn ? "GPS ?" : "GPS -"));
  drawText(c, kFontTiny, rx + 2, 30, gps, t.gpsOn ? ((ms / 400) & 1 ? col::AMBER : col::ORANGE) : col::STEEL);
  bar(c, rx + 2, 37, 10, t.battPct, t.battPct > 20 ? col::GREEN : col::RED, col::ASH);

  // current sparkline
  for (int x = 14; x < 119; ++x) c.pset(x, 44, (x & 1) ? col::PLUM : col::BLACK);
  float peak = 1;
  for (float v : gCurHist) peak = v > peak ? v : peak;
  for (int i = 0; i < 44; ++i) {
    const float v = gCurHist[(gCurHead + i) % 44];
    const int h = static_cast<int>(v / peak * 10.0f);
    c.vline(16 + i * 2, 57 - h, 57, i == 43 ? uint8_t(col::WHITE) : neon(i / 3 + static_cast<int>(ms / 90)));
  }
  drawText(c, kFontTiny, 14, 47, "I", col::HOTPINK);
  c.hline(14, 118, 58, col::PLUM);

  // log
  for (int i = 0; i < kLogLines; ++i) {
    const char* line = gLog[(gLogHead + i) % kLogLines];
    const uint8_t lc = logColor(line);
    drawText(c, kFontTiny, 14, 61 + i * 6, line, i == kLogLines - 1 ? lc : darkerTable()[lc]);
  }
  const int cy = 61 + kLogLines * 6;
  drawText(c, kFontTiny, 14, cy, "ROOT@DECK", col::MAGENTA);
  drawText(c, kFontTiny, 51, cy, ":~$", col::CYAN);
  if ((ms / 400) & 1) c.fillRect(65, cy, 3, 5, col::WHITE);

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

void drawGhost(Canvas& c, int cx, int cy, uint32_t ms, const char* moodName, uint8_t body) {
  // body: dome + skirt with animated waves
  c.fillCircle(cx, cy, 15, body);
  c.fillRect(cx - 15, cy, 31, 14, body);
  const int phase = static_cast<int>(ms / 150) & 3;
  for (int i = 0; i < 6; ++i) {
    const int x = cx - 15 + i * 5 + (phase & 1);
    if ((i + phase / 2) & 1) c.fillRect(x, cy + 14, 4, 3, body);
  }
  // highlights + outline glow
  c.circle(cx, cy, 16, darkerTable()[body]);
  c.fillRect(cx - 10, cy - 10, 3, 2, col::WHITE);
  // eyes
  const bool blink = (ms % 3700) < 140;
  const bool sleeping = !strcmp(moodName, "DREAMING");
  const int ex = gLookX;
  for (int side = -1; side <= 1; side += 2) {
    const int x = cx + side * 6 + ex;
    if (blink || sleeping) {
      c.hline(x - 2, x + 2, cy - 1, col::BLACK);
    } else {
      c.fillRect(x - 2, cy - 5, 5, 6, col::BLACK);
      c.fillRect(x - 1 + (ex > 0), cy - 4, 2, 2, col::WHITE);
    }
  }
  // mouth by mood
  if (!strcmp(moodName, "HAPPY") || !strcmp(moodName, "HYPER")) {
    c.hline(cx - 4, cx + 4, cy + 5, col::BLACK);
    c.hline(cx - 3, cx + 3, cy + 6, col::BLACK);
    c.fillRect(cx - 11, cy + 2, 3, 2, col::HOTPINK);
    c.fillRect(cx + 9, cy + 2, 3, 2, col::HOTPINK);
  } else if (ms < gChompUntil) {
    const bool open = (ms / 90) & 1;
    c.fillRect(cx - 3, cy + 4, 7, open ? 4 : 1, col::BLACK);
  } else if (!strcmp(moodName, "NERVOUS")) {
    for (int x = -4; x <= 4; ++x) c.pset(cx + x, cy + 6 + ((x + static_cast<int>(ms / 60)) & 1), col::BLACK);
    c.fillRect(cx + 12, cy - 8 + static_cast<int>((ms / 120) % 6), 2, 3, col::ICE);  // sweat drop
  } else if (!strcmp(moodName, "HUNGRY")) {
    c.hline(cx - 3, cx + 3, cy + 7, col::BLACK);
    c.pset(cx - 4, cy + 6, col::BLACK);
    c.pset(cx + 4, cy + 6, col::BLACK);
  } else {
    c.fillRect(cx - 1, cy + 5, 3, 2, col::BLACK);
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
  c.ditherRect(gx - 12, 92, 25, 3, col::INDIGO, 8);
  drawGhost(c, gx, gy, ms, m, body);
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
  if (x >= 22 && x <= 62 && y >= 36 && y <= 82) {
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
AlarmConfig gAlarm;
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
    drawTextAligned(c, kFontTiny, 60, 106, b, col::AMBER, Align::Center);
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
  }
  p.rotate(NEON, kNeonLen, 1);  // flowing neon everywhere
  tickLog(t);
  switch (gScreen) {
    case 0: ttyDraw(c, t); break;
    case 1: byteDraw(c, t); break;
    case 2: satDraw(c, t); break;
    case 3: oracleDraw(c, t); break;
    default: alarmDraw(c, t); break;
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
