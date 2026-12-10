// =============================================================================
//  WRISTDECK OS - main entry point
// -----------------------------------------------------------------------------
//  Stage 1: first light. Power rails trimmed for battery life, POST-style boot
//  log on screen, then a live status face (uptime in LCD digits + battery).
//  The side button toggles the screen (backlight + panel sleep).
// =============================================================================
#include <Arduino.h>
#include <Preferences.h>
#include <Wire.h>
#include <stdarg.h>
#include <time.h>

#include "core/gfx/canvas.h"
#include "core/gfx/fonts.h"
#include "core/gfx/palette.h"
#include "hal/axp202.h"
#include "hal/board.h"
#include "hal/display.h"
#include "hal/drv2605.h"
#include "hal/ft6336.h"
#include "hal/gps.h"
#include "hal/imu.h"
#include "hal/i2c_dev.h"
#include "hal/log.h"
#include "hal/pcf8563.h"
#include "net/home_assistant.h"
#include "ui/ui.h"

using namespace gfx;

namespace {
hal::Axp202 gPmu;
hal::Display gDisplay;
hal::Pcf8563 gRtc;
hal::Gps gGps;
hal::Drv2605 gHaptic;
hal::Ft6336 gTouch;
hal::Imu gImu;
net::HomeAssistant gHa;
net::HaStatus gHaStatus;  // snapshot backing the Telemetry string pointers
Preferences gPrefs;
int gStepDay = -1;  // day-of-year the step counter belongs to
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
  post("HAPTIC", gHaptic.present() ? "DRV2605 ARMED" : "MISSING", gHaptic.present());
  post("TOUCH", gTouch.present() ? "FT6336 LIVE" : "MISSING", gTouch.present());
  post("IMU", gImu.present() ? "BMA423 PEDO" : "MISSING", gImu.present());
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
// ---- Haptics, notification LED, touch -----------------------------------------
ui::Shell gShell;
ui::Telemetry gTele;
bool gGpsManual = false;   // user switched the radio on from the SAT screen
bool gGpsSynced = false;   // clock already synced during this radio session
uint32_t gLedFlashUntil = 0;
uint32_t gLedBootUntil = 0;
hal::Axp202::ChargeLed gLedMode = hal::Axp202::ChargeLed::Charger;

void setLed(hal::Axp202::ChargeLed m) {
  if (m == gLedMode) return;
  gLedMode = m;
  gPmu.setChargeLed(m);
}

// The CHGLED pin as a status light: charger-driven while charging, fast blink
// when the battery is low, slow heartbeat while the GPS radio is scanning,
// short flashes on UI events.
void updateLed(uint32_t now) {
  using L = hal::Axp202::ChargeLed;
  // Highest priority first. Our own signals win over the charger while active.
  if (now < gLedFlashUntil) return setLed(L::On);                     // UI event
  if (now < gLedBootUntil) return setLed(L::Blink4Hz);                // boot chatter
  if (gShell.ringing()) return setLed((now / 250) & 1 ? L::On : L::Off);  // alarm strobe
  if (gTele.battPct < 15 && !gTele.charging) return setLed(L::Blink4Hz);  // low battery
  if (gHa.busy() && !gTele.haLinked) return setLed(L::Blink4Hz);       // linking Wi-Fi
  if (gGps.powered() && !gTele.gpsLock) return setLed(L::Blink1Hz);     // GPS scanning
  if (gTele.charging) return setLed(L::Charger);                       // charging
  setLed(L::Off);
}

void svcHaptic(const uint8_t* fx, int n) { gHaptic.play(fx, n); }
void svcLed(ui::LedCue) { gLedFlashUntil = millis() + 180; }  // long enough to see
void svcGps(bool on) {
  if (on) {
    gGpsManual = true;
    gGpsSynced = false;
    gGps.powerOn(gPmu);
    gLastGpsAttemptMs = millis();
  } else {
    gGpsManual = false;
    gGps.powerOff(gPmu);
  }
}
void svcCrt(bool on) { gDisplay.setScanlines(on); }
bool svcHaLink(bool on) { return on ? gHa.requestConnect() : gHa.requestDisconnect(); }
bool svcHaToggle() { return gHa.requestToggle(); }
bool svcHaRefresh() { return gHa.requestRefresh(); }
void svcSaveAlarm(const ui::AlarmConfig& a) {
  gPrefs.putUChar("al_h", a.hour);
  gPrefs.putUChar("al_m", a.minute);
  gPrefs.putBool("al_on", a.enabled);
}

void fillTelemetry() {
  ui::Telemetry& t = gTele;
  t.ms = millis();
  hal::Axp202::Status st;
  gPmu.readStatus(st);
  t.charging = st.charging;
  t.usb = st.vbusPresent;
  t.battMv = gPmu.batteryMillivolts();
  t.battMa = st.charging ? gPmu.chargeCurrentMilliamps() : gPmu.dischargeCurrentMilliamps();
  t.battPct = gPmu.fuelGaugePercent();
  if (t.battPct < 0) t.battPct = 0;
  t.dieC = gPmu.dieTemperatureC();
  t.rails = gPmu.railMask();
  t.timeValid = gTimeValid;
  if (gTimeValid) {
    const time_t now = time(nullptr);
    localtime_r(&now, &t.local);
  }
  t.gpsPresent = gGps.available();
  t.gpsOn = gGps.powered();
  const auto& f = gGps.fix();
  t.gpsLock = t.gpsOn && f.posValid;
  t.satsUsed = t.gpsOn ? f.satsUsed : 0;
  t.satsView = t.gpsOn ? f.satsInView : 0;
  t.nmea = t.gpsOn ? f.sentences : 0;
  t.lat = f.lat;
  t.lon = f.lon;
  t.heapK = ESP.getFreeHeap() / 1024;
  t.cpuMhz = getCpuFrequencyMhz();
  t.crt = gDisplay.scanlines();
  // steps: the BMA423 counts forever, reset it when the local day changes
  if (gTimeValid && gImu.present() && t.local.tm_yday != gStepDay) {
    if (gStepDay >= 0) {
      gImu.resetSteps();
      ui::termLog("> NEW DAY. STEP LOG ROTATED");
    }
    gStepDay = t.local.tm_yday;
    gPrefs.putInt("step_day", gStepDay);
  }
  t.stepsToday = gImu.steps();

  gHaStatus = gHa.status();
  t.haConfigured = gHa.configured();
  t.haBusy = gHa.busy();
  t.haLinked = gHaStatus.linked;
  t.haBackground = gHaStatus.background;
  t.haSsid = gHaStatus.ssid;
  t.haPhase = static_cast<uint8_t>(gHaStatus.phase);
  t.haLight = static_cast<uint8_t>(gHaStatus.light);
  t.haRssi = gHaStatus.rssi;
  t.haSeq = gHaStatus.seq;
  t.haLastOkMs = gHaStatus.lastOkMs;
  t.haMsg = gHaStatus.msg;
  t.haLabel = gHa.label();
  t.haEntity = gHa.entity();
  // Claude quota: fresh values are written to NVS, so the last known numbers
  // (and how old they are) survive reboots and trips away from any Wi-Fi.
  // NTP set the system clock during a link: keep it in the RTC too.
  static uint32_t clockSeq = 0;
  if (gHaStatus.clockSeq != clockSeq) {
    clockSeq = gHaStatus.clockSeq;
    if (gRtc.present()) gRtc.fromSystem();
    gTimeValid = true;
    ui::termLog("> NTP SYNC OK");
  }
  static uint32_t savedQuotaSeq = 0;
  if (gHaStatus.quotaSeq != savedQuotaSeq) {
    savedQuotaSeq = gHaStatus.quotaSeq;
    gPrefs.putFloat("q_week", gHaStatus.quotaWeek);
    gPrefs.putFloat("q_5h", gHaStatus.quota5h);
    gPrefs.putUInt("q_wr", gHaStatus.quotaWeekReset);
    gPrefs.putUInt("q_5r", gHaStatus.quota5hReset);
    gPrefs.putUInt("q_upd", gHaStatus.quotaUpdated);
  }
  if (gHaStatus.quotaSeq) {
    t.quotaWeek = gHaStatus.quotaWeek;
    t.quota5h = gHaStatus.quota5h;
    t.quotaWeekReset = gHaStatus.quotaWeekReset;
    t.quota5hReset = gHaStatus.quota5hReset;
    t.quotaUpdated = gHaStatus.quotaUpdated;
  } else {
    static bool loaded = false;
    static float week = -1, five = -1;
    static uint32_t wr = 0, fr = 0, upd = 0;
    if (!loaded) {
      loaded = true;
      if (gPrefs.isKey("q_week")) {  // (isKey avoids NOT_FOUND log noise on first boot)
        week = gPrefs.getFloat("q_week", -1);
        five = gPrefs.getFloat("q_5h", -1);
        wr = gPrefs.getUInt("q_wr", 0);
        fr = gPrefs.getUInt("q_5r", 0);
        upd = gPrefs.getUInt("q_upd", 0);
      }
    }
    t.quotaWeek = week;
    t.quota5h = five;
    t.quotaWeekReset = wr;
    t.quota5hReset = fr;
    t.quotaUpdated = upd;
  }
  t.nowEpoch = gTimeValid ? static_cast<uint32_t>(time(nullptr)) : 0;
}

void renderFrame() {
  fillTelemetry();
  gShell.draw(gCanvas, gPalette, gTele);
  present();
}

// ---- screen power: bright -> dim -> off ---------------------------------------
constexpr uint8_t kBlFull = 150;
constexpr uint8_t kBlDim = 14;
constexpr uint32_t kDimAfterMs = 15000;
constexpr uint32_t kOffAfterMs = 30000;
uint32_t gLastActivityMs = 0;
int gBlLevel = 0;  // current backlight duty, ramps towards the target

void touchActivity() { gLastActivityMs = millis(); }
bool screenDimmed() { return gScreenOn && millis() - gLastActivityMs > kDimAfterMs; }

void setScreen(bool on);

void updateBacklight(uint32_t now) {
  if (!gScreenOn) return;
  if (gShell.ringing()) gLastActivityMs = now;  // the alarm keeps it awake
  const uint32_t idle = now - gLastActivityMs;
  if (idle > kOffAfterMs) {
    LOGI("PWR", "idle %lus: screen off", static_cast<unsigned long>(idle / 1000));
    setScreen(false);
    return;
  }
  const int target = idle > kDimAfterMs ? kBlDim : kBlFull;
  if (gBlLevel == target) return;
  // fast to brighten, slow and smooth to dim
  gBlLevel = target > gBlLevel ? (gBlLevel + 25 > target ? target : gBlLevel + 25)
                               : (gBlLevel - 3 < target ? target : gBlLevel - 3);
  gDisplay.backlight().set(static_cast<uint8_t>(gBlLevel));
}

void setScreen(bool on) {
  if (on == gScreenOn) return;
  gScreenOn = on;
  if (on) {
    gLastActivityMs = millis();
    gDisplay.wake();
    gTouch.activeMode();
    renderFrame();
    gBlLevel = kBlFull;
    gDisplay.backlight().set(kBlFull);
    gHaptic.play(ui::hal_fx::kSoft);
  } else {
    gBlLevel = 0;
    gTouch.monitorMode();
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

  if (hal::board().hasDrv2605) gHaptic.begin(Wire, gPmu);
  gTouch.begin(Wire1);
  gImu.begin();
  gPrefs.begin("wristdeck", false);
  gStepDay = gPrefs.getInt("step_day", -1);
  static const uint8_t kBootBuzz[] = {ui::hal_fx::kRamp, ui::hal_fx::kDouble};
  gHaptic.play(kBootBuzz, 2);
  gPmu.setChargeLed(hal::Axp202::ChargeLed::Blink4Hz);  // boot: LED chatter
  LOGI("LED", "CHGLED reg 0x32 = 0x%02X", gPmu.dev().read8(0x32));

  if (!gDisplay.begin(hal::board())) LOGE("TFT", "display init failed");
  gDisplay.setScanlines(true);
  gDisplay.backlight().set(150);
  bootScreen(sensorMap, touchMap);
  LOGI("TFT", "frame push %lu us", static_cast<unsigned long>(gDisplay.lastPresentMicros()));

  ui::Services svc;
  svc.haptic = svcHaptic;
  svc.led = svcLed;
  svc.setGps = svcGps;
  svc.setCrt = svcCrt;
  svc.saveAlarm = svcSaveAlarm;
  svc.haLink = svcHaLink;
  svc.haToggle = svcHaToggle;
  svc.haRefresh = svcHaRefresh;
  gHa.begin();
  gShell.begin(svc);
  ui::AlarmConfig al;
  al.hour = gPrefs.getUChar("al_h", 7);
  al.minute = gPrefs.getUChar("al_m", 30);
  al.enabled = gPrefs.getBool("al_on", false);
  gShell.setAlarm(al);
  gLedMode = hal::Axp202::ChargeLed::Blink4Hz;
  gLedBootUntil = millis() + 1500;
  gLastActivityMs = millis();
  gBlLevel = kBlFull;
  gHaptic.play(ui::hal_fx::kTransition);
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
    if (irq & hal::Axp202::Irq::PekShort) {
      if (gShell.ringing()) {
        gShell.stopAlarm(false);
      } else if (screenDimmed()) {
        touchActivity();  // a press on a dimmed screen just wakes it up
      } else {
        setScreen(!gScreenOn);
      }
    }
    if (irq & (hal::Axp202::Irq::VbusInserted | hal::Axp202::Irq::VbusRemoved)) {
      LOGI("PWR", "usb %s", (irq & hal::Axp202::Irq::VbusInserted) ? "plugged" : "unplugged");
    }
  }
  // ---- GPS time sync --------------------------------------------------------
  if (gGps.powered()) {
    gGps.poll();
    const auto& f = gGps.fix();
    if (f.timeValid && !gGpsSynced) {
      gGpsSynced = true;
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
      ui::termLog("> GPS SYNC OK %02d:%02d UTC", f.hour, f.minute);
      static const uint8_t kSyncFx[] = {ui::hal_fx::kTriple, ui::hal_fx::kRamp};
      gHaptic.play(kSyncFx, 2);
      if (!gGpsManual) gGps.powerOff(gPmu);
    } else if (!gGpsManual && !gGpsSynced && millis() - gGps.onSinceMs() > kGpsSyncTimeoutMs) {
      ui::termLog("> GPS NO FIX, RADIO OFF");
      gGps.powerOff(gPmu);
    }
  } else if (gGps.available() && millis() - gLastGpsAttemptMs > kGpsResyncMs) {
    gLastGpsAttemptMs = millis();
    gGpsSynced = false;
    gGps.powerOn(gPmu);
  }

  // ---- touch -> shell --------------------------------------------------------
  if (gScreenOn) {
    const hal::TouchEvent ev = gTouch.poll(millis());
    if (ev.gesture != hal::Gesture::None) {
      ui::InputKind k = ui::InputKind::Tap;
      switch (ev.gesture) {
        case hal::Gesture::LongPress: k = ui::InputKind::LongPress; break;
        case hal::Gesture::SwipeLeft: k = ui::InputKind::SwipeLeft; break;
        case hal::Gesture::SwipeRight: k = ui::InputKind::SwipeRight; break;
        case hal::Gesture::SwipeUp: k = ui::InputKind::SwipeUp; break;
        case hal::Gesture::SwipeDown: k = ui::InputKind::SwipeDown; break;
        default: break;
      }
      LOGI("TOUCH", "gesture %d at %d,%d (d %d,%d)", static_cast<int>(ev.gesture), ev.x, ev.y, ev.dx, ev.dy);
      const bool wasDim = screenDimmed();
      touchActivity();
      if (wasDim) {
        gHaptic.play(ui::hal_fx::kSoft);  // first touch only wakes the screen
      } else {
        gShell.input({k, ev.x, ev.y}, gTele);
      }
    }
  }
  // ---- alarm: checked every second even with the screen off -------------------
  static uint32_t lastAlarmCheck = 0;
  if (millis() - lastAlarmCheck >= 1000) {
    lastAlarmCheck = millis();
    if (!gScreenOn) fillTelemetry();
    if (gShell.alarmTick(gTele)) {
      LOGI("ALARM", "ringing");
      setScreen(true);
    }
  }
  updateLed(millis());
  updateBacklight(millis());

  static uint32_t last = 0;
  if (gScreenOn && millis() - last >= gShell.frameMs()) {
    last = millis();
    renderFrame();
  }
  gHaptic.standby();
  delay(gScreenOn ? 5 : 50);
}
