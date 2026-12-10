// =============================================================================
//  WRISTDECK OS - main entry point
// -----------------------------------------------------------------------------
//  Stage 1: first light. Power rails trimmed for battery life, POST-style boot
//  log on screen, then a live status face (uptime in LCD digits + battery).
//  The side button toggles the screen (backlight + panel sleep).
// =============================================================================
#include <Arduino.h>
#include <Wire.h>

#include "core/gfx/canvas.h"
#include "core/gfx/fonts.h"
#include "core/gfx/palette.h"
#include "hal/axp202.h"
#include "hal/board.h"
#include "hal/display.h"
#include "hal/i2c_dev.h"
#include "hal/log.h"

using namespace gfx;

namespace {
hal::Axp202 gPmu;
hal::Display gDisplay;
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
  gPmu.setPekTiming(hal::Axp202::LongPress::s1_5, hal::Axp202::PowerOffHold::s6);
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
  post("RADIO", "WIFI/BT OFF", true);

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
void drawFace() {
  const uint32_t s = millis() / 1000;
  gCanvas.clear(col::VOID);
  // synthwave floor
  for (int y = 84; y < 120; y += 4 + (y - 84) / 6) gCanvas.hline(0, 119, y, col::PLUM);
  for (int x = -60; x <= 180; x += 20) gCanvas.line(60, 80, x, 119, col::PLUM);
  gCanvas.hline(0, 119, 80, col::MAGENTA);

  char buf[16];
  snprintf(buf, sizeof(buf), "%02lu:%02lu", static_cast<unsigned long>((s / 60) % 100),
           static_cast<unsigned long>(s % 60));
  drawTextAligned(gCanvas, kFontSeg, 60, 30, "88:88", col::DEEP, Align::Center);
  drawTextAligned(gCanvas, kFontSeg, 60, 30, buf, col::CYAN, Align::Center);
  drawTextAligned(gCanvas, kFontTiny, 60, 22, "UPTIME", col::STEEL, Align::Center);

  hal::Axp202::Status st;
  gPmu.readStatus(st);
  int pct = gPmu.fuelGaugePercent();
  if (pct < 0) pct = 0;
  snprintf(buf, sizeof(buf), "%s%d%%", st.charging ? "\x85" : "", pct);
  drawText(gCanvas, kFontSmall, 4, 3, buf, st.charging ? col::YELLOW : col::GREEN);
  gCanvas.rect(86, 3, 28, 8, col::SILVER);
  gCanvas.fillRect(114, 5, 2, 4, col::SILVER);
  gCanvas.fillRect(88, 5, (24 * pct) / 100, 4, pct > 20 ? col::GREEN : col::RED);

  drawTextAligned(gCanvas, kFontTiny, 60, 66, "WRISTDECK OS // FIRST LIGHT", col::MAGENTA, Align::Center);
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
  LOGI("BOARD", "%s, rails 0x%02X, LDO24 0x%02X, LDO3 0x%02X", hal::board().name, gPmu.railMask(),
       gPmu.dev().read8(0x28), gPmu.dev().read8(0x29));

  char sensorMap[48], touchMap[48];
  hal::i2cScan(Wire, sensorMap, sizeof(sensorMap));
  hal::i2cScan(Wire1, touchMap, sizeof(touchMap));

  if (!gDisplay.begin(hal::board())) LOGE("TFT", "display init failed");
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
  static uint32_t last = 0;
  if (gScreenOn && millis() - last >= 1000) {
    last = millis();
    drawFace();
  }
  delay(20);
}
