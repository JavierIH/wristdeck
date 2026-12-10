// =============================================================================
//  WRISTDECK OS - main entry point
// -----------------------------------------------------------------------------
//  Stage 0: hardware bring-up probe. Scans both I2C buses, dumps the PMU and
//  detects the T-Watch revision so the following stages know what they drive.
// =============================================================================
#include <Arduino.h>
#include <Wire.h>

#include "hal/axp202.h"
#include "hal/board.h"
#include "hal/i2c_dev.h"
#include "hal/log.h"

namespace {
hal::Axp202 gPmu;

void dumpPmu() {
  static const uint8_t regs[] = {0x00, 0x01, 0x03, 0x12, 0x28, 0x29, 0x30, 0x31, 0x32, 0x33,
                                 0x36, 0x82, 0x83, 0x84, 0x8A, 0x90, 0xB8, 0xB9};
  char line[160];
  size_t pos = 0;
  for (uint8_t r : regs) {
    pos += snprintf(line + pos, sizeof(line) - pos, "%02X=%02X ", r, gPmu.dev().read8(r) & 0xFF);
  }
  LOGI("PMU", "%s", line);
}

void printPower() {
  hal::Axp202::Status st;
  gPmu.readStatus(st);
  LOGI("PMU", "bat %.0f mV  gauge %d%%  chg %.1f mA  dis %.1f mA  vbus %d(%.0f mV, %.1f mA)  charging %d  die %.1f C",
       gPmu.batteryMillivolts(), gPmu.fuelGaugePercent(), gPmu.chargeCurrentMilliamps(),
       gPmu.dischargeCurrentMilliamps(), st.vbusPresent, gPmu.vbusMillivolts(),
       gPmu.vbusCurrentMilliamps(), st.charging, gPmu.dieTemperatureC());
}
}  // namespace

void setup() {
  Serial.begin(115200);
  delay(100);
  Serial.println();
  LOGI("BOOT", "WRISTDECK OS " WD_VERSION " '" WD_CODENAME "' - hardware probe");

  Wire.begin(hal::pins::kSensorSda, hal::pins::kSensorScl, 400000);
  Wire1.begin(hal::pins::kTouchSda, hal::pins::kTouchScl, 400000);

  char map[128];
  int n = hal::i2cScan(Wire, map, sizeof(map));
  LOGI("I2C", "sensor bus: %d device(s): %s", n, map);
  n = hal::i2cScan(Wire1, map, sizeof(map));
  LOGI("I2C", "touch bus : %d device(s): %s", n, map);

  if (!gPmu.begin(Wire)) {
    LOGE("PMU", "AXP202 not found!");
    return;
  }
  dumpPmu();
  gPmu.enableAdcs(hal::axp_adc1::BattVoltage | hal::axp_adc1::BattCurrent | hal::axp_adc1::VbusVoltage |
                      hal::axp_adc1::VbusCurrent,
                  hal::axp_adc2::DieTemp);

  const hal::BoardRev rev = hal::detectBoard(gPmu);
  LOGI("BOARD", "detected %s", hal::board().name);
  (void)rev;

  n = hal::i2cScan(Wire, map, sizeof(map));
  LOGI("I2C", "sensor bus after detect: %d device(s): %s", n, map);
  n = hal::i2cScan(Wire1, map, sizeof(map));
  LOGI("I2C", "touch bus after detect : %d device(s): %s", n, map);
  dumpPmu();
}

void loop() {
  static uint32_t last = 0;
  if (millis() - last > 2000) {
    last = millis();
    if (gPmu.present()) printPower();
  }
  delay(10);
}
