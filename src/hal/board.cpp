#include "hal/board.h"

#include <Arduino.h>
#include <Wire.h>

#include "hal/axp202.h"
#include "hal/i2c_dev.h"
#include "hal/log.h"

namespace hal {

namespace {

constexpr uint8_t kDrv2605Addr = 0x5A;
constexpr uint8_t kTouchAddr = 0x38;
constexpr int kV3TouchResetPin = 14;

BoardInfo makeV1() {
  BoardInfo b;
  b.rev = BoardRev::V1;
  b.name = "T-WATCH 2020 V1";
  b.backlight = 12;
  b.motor = 4;
  b.irTx = 13;
  b.i2sBck = 26;
  b.i2sWs = 25;
  b.i2sDout = 33;
  b.hasSpeaker = true;
  return b;
}

BoardInfo makeV2() {
  BoardInfo b;
  b.rev = BoardRev::V2;
  b.name = "T-WATCH 2020 V2";
  b.backlight = 25;
  b.irTx = 2;
  b.gpsRx = 36;
  b.gpsTx = 26;
  b.gpsPps = 34;
  b.gpsWake = 33;
  b.sdCs = 13;
  b.sdMiso = 4;
  b.sdMosi = 15;
  b.sdSclk = 14;
  b.hasGps = true;
  b.hasDrv2605 = true;
  b.hasSdCard = true;
  return b;
}

BoardInfo makeV3() {
  BoardInfo b;
  b.rev = BoardRev::V3;
  b.name = "T-WATCH 2020 V3";
  b.backlight = 15;
  b.touchReset = kV3TouchResetPin;
  b.motor = 4;
  b.irTx = 13;
  b.i2sBck = 26;
  b.i2sWs = 25;
  b.i2sDout = 33;
  b.micData = 2;
  b.micClk = 0;
  b.hasSpeaker = true;
  b.hasMic = true;
  return b;
}

const BoardInfo kUnknown{};
const BoardInfo kV1 = makeV1();
const BoardInfo kV2 = makeV2();
const BoardInfo kV3 = makeV3();

BoardRev gDetected = BoardRev::Unknown;

bool waitForTouch(uint32_t timeoutMs) {
  const uint32_t t0 = millis();
  do {
    if (i2cProbe(Wire1, kTouchAddr)) return true;
    delay(10);
  } while (millis() - t0 < timeoutMs);
  return false;
}

}  // namespace

const char* boardRevName(BoardRev rev) {
  switch (rev) {
    case BoardRev::V1: return "V1";
    case BoardRev::V2: return "V2";
    case BoardRev::V3: return "V3";
    default: return "??";
  }
}

const BoardInfo& boardInfo(BoardRev rev) {
  switch (rev) {
    case BoardRev::V1: return kV1;
    case BoardRev::V2: return kV2;
    case BoardRev::V3: return kV3;
    default: return kUnknown;
  }
}

const BoardInfo& board() { return boardInfo(gDetected); }

BoardRev detectBoard(Axp202& pmu) {
  // --- Step 1: V2 has a DRV2605 whose EN pin is AXP202 GPIO0 -------------------
  const int gpio0Before = pmu.dev().read8(0x90);
  pmu.setGpio0(Axp202::Gpio0::OutputHigh);
  delay(5);
  if (i2cProbe(Wire, kDrv2605Addr)) {
    LOGI("BOARD", "DRV2605 answered on 0x5A -> V2");
    // V2 holds the touch controller in reset through EXTEN: release it.
    pmu.setRail(Axp202::Rail::EXTEN, false);
    delay(8);
    pmu.setRail(Axp202::Rail::EXTEN, true);
    waitForTouch(400);
    gDetected = BoardRev::V2;
    return gDetected;
  }
  if (gpio0Before >= 0) pmu.dev().write8(0x90, static_cast<uint8_t>(gpio0Before));

  // --- Step 2: V3 wires the touch reset to GPIO14 -----------------------------
  pinMode(kV3TouchResetPin, OUTPUT);
  digitalWrite(kV3TouchResetPin, HIGH);
  const bool touchBefore = waitForTouch(400);
  digitalWrite(kV3TouchResetPin, LOW);
  delay(10);
  const bool touchInReset = i2cProbe(Wire1, kTouchAddr);
  digitalWrite(kV3TouchResetPin, HIGH);

  if (touchBefore && !touchInReset) {
    waitForTouch(500);
    LOGI("BOARD", "touch vanished while GPIO14 was low -> V3");
    gDetected = BoardRev::V3;
    return gDetected;
  }

  // GPIO14 is not connected on V1: hand it back as a plain input.
  pinMode(kV3TouchResetPin, INPUT);
  LOGI("BOARD", "no DRV2605, GPIO14 has no effect on touch (seen=%d) -> V1", touchBefore);
  gDetected = BoardRev::V1;
  return gDetected;
}

}  // namespace hal
