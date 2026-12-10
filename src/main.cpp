// =============================================================================
//  WRISTDECK OS - main entry point
// -----------------------------------------------------------------------------
//  Stage 1: first light. Power rails trimmed for battery life, POST-style boot
//  log on screen, then a live status face (uptime in LCD digits + battery).
//  The side button toggles the screen (backlight + panel sleep).
// =============================================================================
#include <Arduino.h>
#include <Wire.h>
#include <stdarg.h>
#include <time.h>

#include "core/gfx/canvas.h"
#include "core/gfx/fonts.h"
#include "core/gfx/palette.h"
#include "hal/axp202.h"
#include "hal/board.h"
#include "hal/display.h"
#include "hal/gps.h"
#include "hal/i2c_dev.h"
#include "hal/log.h"
#include "hal/pcf8563.h"

using namespace gfx;

namespace {
hal::Axp202 gPmu;
hal::Display gDisplay;
hal::Pcf8563 gRtc;
hal::Gps gGps;
bool gTimeValid = false;          // system clock holds a real date
uint32_t gLastGpsAttemptMs = 0;   // when the GPS was last switched on for a sync
constexpr uint32_t kGpsSyncTimeoutMs = 15UL * 60 * 1000;  // give up after 15 min without a fix
constexpr uint32_t kGpsResyncMs = 6UL * 3600 * 1000;      // re-check the clock every 6 h
// Europe/Madrid. TODO: make it a setting.
constexpr const char* kTimezone = "CET-1CEST,M3.5.0,M10.5.0/3";
Canvas gCanvas;
Palette gPalette;
bool gScreenOn = true;
volatile bool gPmuIrq = false;

void IRAM_ATTR onPmuIrq() { gPmuIrq = true; }

void setupPower() {
  using R = hal::Axp202::Rail;
  gPmu.enableAdcs(hal::axp_adc1::BattVoltage | hal::axp_adc1::BattCurrent | hal::axp_adc1::VbusVoltage |
                      hal::axp_adc1::VbusCurrent,
                  hal::axp_adc2::DieTemp);
  gPmu.setChargeCurrent(300);
  gPmu.setPekTiming(hal::Axp202::PowerOnHold::s1, hal::Axp202::LongPress::s1_5, hal::Axp202::PowerOffHold::s6);
  gPmu.setLdo2Millivolts(3300);
  gPmu.setRail(R::LDO2, true);  // backlight
  if (hal::board().rev == hal::BoardRev::V2) {
    gPmu.setVbusLimit(hal::Axp202::VbusLimit::None);
    gPmu.setRail(R::LDO4, false);  // GPS off until an app asks for it
    // LDO3 feeds display + touch. After a full power-off the AXP forgets the
    // voltage, so set it explicitly and power-cycle the panel like the
    // reference library does.
    gPmu.setRail(R::LDO3, false);
    gPmu.setLdo3SwitchMode(false);
    gPmu.setLdo3Millivolts(3300);
    delay(10);
    gPmu.setRail(R::LDO3, true);
    delay(20);
  }
  gPmu.setRail(R::DCDC2, false);  // unused on every revision
  gPmu.disableAllIrqs();
  gPmu.clearIrq();
  gPmu.enableIrq(hal::Axp202::Irq::PekShort | hal::Axp202::Irq::PekLong | hal::Axp202::Irq::VbusInserted |
                 hal::Axp202::Irq::VbusRemoved);
  pinMode(hal::pins::kPmuInt, INPUT);  // input-only pad, pulled up on the board
  attachInterrupt(hal::pins::kPmuInt, onPmuIrq, FALLING);
}

void present() { gDisplay.present(gCanvas, gPalette); }

// ---- Boot screen: a fake BIOS that reports real hardware --------------------
void bootScreen(const char* sensorMap, const char* touchMap) {
  gCanvas.clear(col::BLACK);
  drawTextChroma(gCanvas, kFontSmall, 4, 3, "WRISTDECK", col::WHITE, 2);
  drawText(gCanvas, kFontTiny, 5, 21, "NEON BIOS " WD_VERSION " // " WD_CODENAME, col::STEEL);
  gCanvas.hline(4, 115, 28, col::PURPLE);

  char line[48];
  int y = 32;
  auto post = [&](const char* label, const char* value, bool ok) {
    drawText(gCanvas, kFontTiny, 5, y, label, col::SILVER);
    drawText(gCanvas, kFontTiny, 44, y, value, ok ? col::GREEN : col::RED);
    y += 7;
    present();
    delay(90);
  };
  snprintf(line, sizeof(line), "%u KB", static_cast<unsigned>(ESP.getPsramSize() / 1024));
  post("PSRAM", line, ESP.getPsramSize() > 0);
  post("BOARD", hal::board().name, hal::board().rev != hal::BoardRev::Unknown);
  post("PMU", gPmu.present() ? "AXP202 OK" : "MISSING", gPmu.present());
  post("BUS A", sensorMap, true);
  post("BUS B", touchMap, true);
  snprintf(line, sizeof(line), "%.2fV %d%%", gPmu.batteryMillivolts() / 1000.0f, gPmu.fuelGaugePercent());
  post("BATT", line, true);
  post("RTC", gTimeValid ? "PCF8563 SYNCED" : "PCF8563 NO TIME", gTimeValid);
  post("GNSS", gGps.powered() ? "L76K SCANNING" : "NOT FITTED", true);

  gCanvas.hline(4, 115, y + 1, col::PURPLE);
  drawText(gCanvas, kFontSmall, 5, y + 5, "JACKING IN", col::MAGENTA);
  for (int i = 0; i < 3; ++i) {
    drawText(gCanvas, kFontSmall, 64 + i * 6, y + 5, ".", col::MAGENTA);
    present();
    delay(220);
  }

  // Palette strip: lets a human verify colour order at a glance.
  for (int i = 0; i < 32; ++i) gCanvas.fillRect(4 + (i % 16) * 7, 108 + (i / 16) * 5, 7, 5, i);
  present();
  delay(900);
}

// ---- Colour check: labelled blocks make a red/blue swap obvious --------------
void colorCheck() {
  struct Swatch {
    const char* name;
    uint8_t fill, ink;
  };
  static const Swatch kSwatches[] = {
      {"RED", col::RED, col::WHITE},     {"GREEN", col::GREEN, col::BLACK},    {"BLUE", col::BLUE, col::WHITE},
      {"YELLOW", col::YELLOW, col::BLACK}, {"CYAN", col::CYAN, col::BLACK}, {"MAGENTA", col::MAGENTA, col::BLACK},
  };
  gCanvas.clear(col::BLACK);
  drawTextAligned(gCanvas, kFontTiny, 60, 2, "COLOR CHECK", col::SILVER, Align::Center);
  for (int i = 0; i < 6; ++i) {
    const int x = 2 + (i % 3) * 39, y = 10 + (i / 3) * 44;
    gCanvas.fillRect(x, y, 38, 42, kSwatches[i].fill);
    drawTextAligned(gCanvas, kFontTiny, x + 19, y + 18, kSwatches[i].name, kSwatches[i].ink, Align::Center);
  }
  gCanvas.fillRect(2, 100, 116, 18, col::WHITE);
  drawTextAligned(gCanvas, kFontTiny, 60, 107, "WHITE", col::BLACK, Align::Center);
  present();
  delay(2500);
}

// ---- Clean power-off: explains how to come back before cutting the rails ----
[[noreturn]] void powerOff() {
  LOGI("PWR", "power off requested (button long press)");
  if (gDisplay.asleep()) gDisplay.wake();
  gDisplay.backlight().set(150);
  gCanvas.clear(col::BLACK);
  drawTextChroma(gCanvas, kFontSmall, 60 - textWidth(kFontSmall, "POWER OFF", 2) / 2, 34, "POWER OFF", col::WHITE, 2);
  drawTextAligned(gCanvas, kFontTiny, 60, 64, "TO BOOT AGAIN:", col::STEEL, Align::Center);
  drawTextAligned(gCanvas, kFontTiny, 60, 72, "HOLD THE BUTTON 1 SEC", col::CYAN, Align::Center);
  drawTextAligned(gCanvas, kFontTiny, 60, 80, "OR PLUG IN USB", col::CYAN, Align::Center);
  present();
  delay(2000);
  for (int m = 255; m >= 0; m -= 17) {  // palette fade to black
    gPalette.setMaster(static_cast<uint8_t>(m));
    present();
  }
  gDisplay.backlight().set(0);
  gDisplay.sleep();
  Serial.flush();
  gPmu.clearIrq();
  gPmu.powerOff();
  for (;;) delay(1000);
}

// ---- Status face -------------------------------------------------------------
// ---- TERMINAL face: green phosphor, deliberately overloaded ------------------
uint32_t gRng = 0x13371337;
uint32_t rnd() {
  gRng ^= gRng << 13;
  gRng ^= gRng >> 17;
  gRng ^= gRng << 5;
  return gRng;
}

constexpr int kLogLines = 7;
char gLog[kLogLines][32];
int gLogHead = 0;
float gCurHist[40];
int gCurHead = 0;

void logPush(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(gLog[gLogHead], sizeof(gLog[0]), fmt, ap);
  va_end(ap);
  gLogHead = (gLogHead + 1) % kLogLines;
}

void tickTelemetry(uint32_t s, float mv, float ma, bool charging) {
  gCurHist[gCurHead] = ma;
  gCurHead = (gCurHead + 1) % 40;
  static const char* const kNoise[] = {"ICE PROBE.......OK", "DAEMON BYTE: AWAKE", "TRACE ROUTE 7 HOPS",
                                       "UPLINK  ---  NONE", "SECTOR 0x7F CLEAN", "NEURAL BUS SYNC",
                                       "ENTROPY POOL 98%", "WATCHDOG FED", "GHOST PROC IDLE",
                                       "FIREWALL: HOLDING", "SAT SCAN DEFERRED", "CACHE FLUSH OK"};
  switch (s % 4) {
    case 0: logPush("> PMU %.2fV %s%.0fMA", mv / 1000.0f, charging ? "+" : "-", ma); break;
    case 1: logPush("> HEAP %uK CPU %uMHZ", unsigned(ESP.getFreeHeap() / 1024), unsigned(getCpuFrequencyMhz())); break;
    case 2:
      if (gGps.powered()) {
        const auto& f = gGps.fix();
        logPush("> GPS %s SAT %d/%d NMEA %lu", f.timeValid ? "LOCK" : "SCAN", f.satsUsed, f.satsInView,
                static_cast<unsigned long>(f.sentences));
      } else {
        logPush("> DIE %.1fC RAIL 0x%02X", gPmu.dieTemperatureC(), gPmu.railMask() & 0xFF);
      }
      break;
    default: logPush("> %s", kNoise[rnd() % 12]); break;
  }
}

void drawFace() {
  const uint32_t ms = millis();
  const uint32_t s = ms / 1000;
  hal::Axp202::Status st;
  gPmu.readStatus(st);
  const float mv = gPmu.batteryMillivolts();
  const float ma = st.charging ? gPmu.chargeCurrentMilliamps() : gPmu.dischargeCurrentMilliamps();
  int pct = gPmu.fuelGaugePercent();
  if (pct < 0) pct = 0;
  static uint32_t lastTick = ~0u;
  if (s != lastTick) {
    lastTick = s;
    tickTelemetry(s, mv, ma, st.charging);
  }

  const uint8_t HI = col::GREEN, MID = col::MATRIX, LO = col::MOSS, ACC = col::AMBER;
  char b[40];
  gCanvas.clear(col::BLACK);

  // header bar (inverse video)
  gCanvas.fillRect(0, 0, 120, 7, MID);
  drawText(gCanvas, kFontTiny, 1, 1, "WRISTDECK://TTY0", col::BLACK);
  snprintf(b, sizeof(b), "%s%d%%", st.charging ? "\x85" : "", pct);
  drawTextAligned(gCanvas, kFontTiny, 119, 1, b, col::BLACK, Align::Right);

  // left hex dump column, scrolling
  for (int r = 0; r < 18; ++r) {
    const uint32_t v = (s * 2654435761u) ^ ((r + s) * 40503u);
    snprintf(b, sizeof(b), "%02X", unsigned((v >> (r % 24)) & 0xFF));
    drawText(gCanvas, kFontTiny, 1, 9 + r * 6, b, (r + s) % 5 == 0 ? HI : LO);
  }
  gCanvas.vline(10, 8, 119, LO);

  // big clock with ghost segments
  struct tm lt = {};
  if (gTimeValid) {
    const time_t now = time(nullptr);
    localtime_r(&now, &lt);
    snprintf(b, sizeof(b), "%02d:%02d", lt.tm_hour, lt.tm_min);
  } else {
    snprintf(b, sizeof(b), "%02lu:%02lu", (unsigned long)((s / 60) % 100), (unsigned long)(s % 60));
  }
  drawText(gCanvas, kFontSeg, 14, 10, "88:88", col::MOSS);
  drawText(gCanvas, kFontSeg, 14, 10, b, HI);
  if (gTimeValid) {
    static const char* const kDays[] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
    static const char* const kMonths[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                          "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
    snprintf(b, sizeof(b), "%s %02d %s", kDays[lt.tm_wday], lt.tm_mday, kMonths[lt.tm_mon]);
    drawText(gCanvas, kFontTiny, 14, 35, b, MID);
    snprintf(b, sizeof(b), ":%02d", lt.tm_sec);
    drawText(gCanvas, kFontTiny, 60, 35, b, ACC);
  } else {
    drawText(gCanvas, kFontTiny, 14, 35, gGps.powered() ? "NO SYNC: GPS SCAN" : "NO SYNC: UPTIME", col::RED);
  }

  // right status column
  const int rx = 86;
  gCanvas.rect(rx, 9, 33, 34, LO);
  snprintf(b, sizeof(b), "%.2fV", mv / 1000.0f);
  drawText(gCanvas, kFontTiny, rx + 2, 11, b, HI);
  snprintf(b, sizeof(b), "%.0fMA", ma);
  drawText(gCanvas, kFontTiny, rx + 2, 17, b, st.charging ? ACC : HI);
  drawText(gCanvas, kFontTiny, rx + 2, 23, st.vbusPresent ? "USB:ON" : "USB:--", MID);
  drawText(gCanvas, kFontTiny, rx + 2, 29, gGps.powered() ? ((ms / 500) & 1 ? "GPS:\x85" : "GPS: ") : "GPS:--",
           gGps.powered() ? ACC : MID);
  // battery bar, 10 cells
  for (int i = 0; i < 10; ++i)
    gCanvas.fillRect(rx + 2 + i * 3, 36, 2, 5, i * 10 < pct ? (pct > 20 ? HI : col::RED) : LO);

  // current sparkline
  gCanvas.rect(14, 42, 105, 16, LO);
  drawText(gCanvas, kFontTiny, 16, 44, "I", MID);
  float peak = 1;
  for (float v : gCurHist) peak = v > peak ? v : peak;
  for (int i = 0; i < 40; ++i) {
    const float v = gCurHist[(gCurHead + i) % 40];
    const int h = int(v / peak * 12.0f);
    gCanvas.vline(22 + i * 2, 56 - h, 56, i == 39 ? ACC : MID);
  }
  for (int x = 15; x < 118; x += 4) gCanvas.pset(x, 50, LO);

  // scrolling log with blinking cursor
  for (int i = 0; i < kLogLines; ++i) {
    const char* line = gLog[(gLogHead + i) % kLogLines];
    drawText(gCanvas, kFontTiny, 14, 61 + i * 6, line, i == kLogLines - 1 ? HI : MID);
  }
  const int cy = 61 + kLogLines * 6;
  drawText(gCanvas, kFontTiny, 14, cy, "ROOT@DECK:~$", HI);
  if ((ms / 400) & 1) gCanvas.fillRect(14 + textWidth(kFontTiny, "ROOT@DECK:~$") + 2, cy, 3, 5, HI);

  // footer: fake load meters
  for (int i = 0; i < 6; ++i) {
    const int w = 2 + int(rnd() % 14);
    gCanvas.fillRect(14 + i * 17, 115, w, 3, i % 2 ? MID : LO);
  }
  // random glitch line
  if (rnd() % 7 == 0) {
    const int gy = 8 + int(rnd() % 110);
    uint8_t* row = gCanvas.row(gy);
    memmove(row + 3, row, 117);
  }
  present();
}

void setScreen(bool on) {
  if (on == gScreenOn) return;
  gScreenOn = on;
  if (on) {
    gDisplay.wake();
    drawFace();
    gDisplay.backlight().set(150);
  } else {
    gDisplay.backlight().set(0);
    gDisplay.sleep();
  }
  LOGI("PWR", "screen %s", on ? "on" : "off");
}
}  // namespace

void setup() {
  Serial.begin(115200);
  delay(50);
  Serial.println();
  LOGI("BOOT", "WRISTDECK OS " WD_VERSION " '" WD_CODENAME "'");
  setCpuFrequencyMhz(80);  // plenty for the UI, saves a lot of battery

  Wire.begin(hal::pins::kSensorSda, hal::pins::kSensorScl, 400000);
  Wire1.begin(hal::pins::kTouchSda, hal::pins::kTouchScl, 400000);
  if (!gPmu.begin(Wire)) LOGE("PMU", "AXP202 not found");
  hal::detectBoard(gPmu);
  setupPower();
  LOGI("BOARD", "%s, rails 0x%02X, LDO24 0x%02X, LDO3 0x%02X, PEK 0x%02X", hal::board().name, gPmu.railMask(),
       gPmu.dev().read8(0x28), gPmu.dev().read8(0x29), gPmu.dev().read8(0x36));

  setenv("TZ", kTimezone, 1);
  tzset();
  if (gRtc.begin(Wire)) {
    gTimeValid = gRtc.toSystem();
    const time_t now = time(nullptr);
    LOGI("RTC", "PCF8563 %s: %s", gTimeValid ? "valid" : "LOST POWER", ctime(&now));
  } else {
    LOGE("RTC", "PCF8563 not found");
  }
  if (gGps.available()) {
    gGps.powerOn(gPmu);
    gLastGpsAttemptMs = millis();
  }

  char sensorMap[48], touchMap[48];
  hal::i2cScan(Wire, sensorMap, sizeof(sensorMap));
  hal::i2cScan(Wire1, touchMap, sizeof(touchMap));

  if (!gDisplay.begin(hal::board())) LOGE("TFT", "display init failed");
  gDisplay.setScanlines(true);
  gDisplay.backlight().set(150);
  bootScreen(sensorMap, touchMap);
  LOGI("TFT", "frame push %lu us", static_cast<unsigned long>(gDisplay.lastPresentMicros()));
  colorCheck();
}

void loop() {
  // The AXP holds its IRQ line low while any enabled status bit is set. Also
  // checking the level (not only the edge) means a missed edge can never wedge
  // the button.
  if (gPmuIrq || digitalRead(hal::pins::kPmuInt) == LOW) {
    gPmuIrq = false;
    const uint64_t irq = gPmu.readIrq();
    gPmu.clearIrq(irq ? irq : ~0ull);
    if (irq & hal::Axp202::Irq::PekLong) powerOff();
    if (irq & hal::Axp202::Irq::PekShort) setScreen(!gScreenOn);
    if (irq & (hal::Axp202::Irq::VbusInserted | hal::Axp202::Irq::VbusRemoved)) {
      LOGI("PWR", "usb %s", (irq & hal::Axp202::Irq::VbusInserted) ? "plugged" : "unplugged");
    }
  }
  // ---- GPS time sync --------------------------------------------------------
  if (gGps.powered()) {
    gGps.poll();
    const auto& f = gGps.fix();
    if (f.timeValid) {
      struct tm t = {};
      t.tm_year = f.year - 1900;
      t.tm_mon = f.month - 1;
      t.tm_mday = f.day;
      t.tm_hour = f.hour;
      t.tm_min = f.minute;
      t.tm_sec = f.second;
      // libc mktime() would apply TZ: use the UTC-only path via the RTC instead.
      gRtc.write(t);
      gTimeValid = gRtc.toSystem();
      LOGI("GPS", "time sync %04d-%02d-%02d %02d:%02d:%02d UTC, %d sats, %.5f %.5f", f.year, f.month, f.day,
           f.hour, f.minute, f.second, f.satsUsed, f.lat, f.lon);
      logPush("> GPS SYNC OK %02d:%02d UTC", f.hour, f.minute);
      gGps.powerOff(gPmu);
    } else if (millis() - gGps.onSinceMs() > kGpsSyncTimeoutMs) {
      logPush("> GPS: NO FIX, RADIO OFF");
      gGps.powerOff(gPmu);
    }
  } else if (gGps.available() && millis() - gLastGpsAttemptMs > kGpsResyncMs) {
    gLastGpsAttemptMs = millis();
    gGps.powerOn(gPmu);
  }

  static uint32_t last = 0;
  if (gScreenOn && millis() - last >= 200) {
    last = millis();
    drawFace();
  }
  delay(20);
}
