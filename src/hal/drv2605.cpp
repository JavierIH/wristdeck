#include "hal/drv2605.h"

#include <Arduino.h>

#include "hal/log.h"

namespace hal {

namespace {
constexpr uint8_t REG_STATUS = 0x00;
constexpr uint8_t REG_MODE = 0x01;
constexpr uint8_t REG_RTP = 0x02;
constexpr uint8_t REG_LIBRARY = 0x03;
constexpr uint8_t REG_WAVESEQ1 = 0x04;
constexpr uint8_t REG_GO = 0x0C;
constexpr uint8_t REG_OVERDRIVE = 0x0D;
constexpr uint8_t REG_SUSTAIN_POS = 0x0E;
constexpr uint8_t REG_SUSTAIN_NEG = 0x0F;
constexpr uint8_t REG_BREAK = 0x10;
constexpr uint8_t REG_AUDIOMAX = 0x13;
constexpr uint8_t REG_FEEDBACK = 0x1A;
constexpr uint8_t REG_CONTROL3 = 0x1D;
}  // namespace

bool Drv2605::begin(TwoWire& bus, Axp202& pmu) {
  pmu.setGpio0(Axp202::Gpio0::OutputHigh);  // EN
  delay(2);
  dev_.attach(&bus, kAddress);
  const int st = dev_.read8(REG_STATUS);
  ok_ = st >= 0;
  if (!ok_) return false;
  dev_.write8(REG_MODE, 0x00);  // leave standby, internal trigger
  dev_.write8(REG_RTP, 0x00);
  dev_.write8(REG_OVERDRIVE, 0);
  dev_.write8(REG_SUSTAIN_POS, 0);
  dev_.write8(REG_SUSTAIN_NEG, 0);
  dev_.write8(REG_BREAK, 0);
  dev_.write8(REG_AUDIOMAX, 0x64);
  dev_.clearBits(REG_FEEDBACK, 0x80);  // ERM motor
  dev_.setBits(REG_CONTROL3, 0x20);    // ERM open loop
  dev_.write8(REG_LIBRARY, 1);         // ERM library A
  LOGI("HAPT", "DRV2605 ready (status 0x%02X, device id %d)", st, st >> 5);
  standby();
  return true;
}

void Drv2605::play(const uint8_t* effects, int count) {
  if (!ok_) return;
  dev_.write8(REG_MODE, 0x00);
  standby_ = false;
  lastPlayMs_ = millis();
  if (count > 8) count = 8;
  uint8_t seq[8] = {};
  for (int i = 0; i < count; ++i) seq[i] = effects[i];
  dev_.write(REG_WAVESEQ1, seq, 8);
  dev_.write8(REG_GO, 1);
}

void Drv2605::stop() {
  if (ok_) dev_.write8(REG_GO, 0);
}

void Drv2605::standby() {
  // Only enter standby when idle, otherwise the running effect is cut.
  if (!ok_ || standby_ || millis() - lastPlayMs_ < 400) return;
  const int go = dev_.read8(REG_GO);
  if (go == 0) {
    dev_.write8(REG_MODE, 0x40);
    standby_ = true;
  }
}

}  // namespace hal
