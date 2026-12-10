// =============================================================================
//  drv2605.h - TI DRV2605L haptic driver (T-Watch 2020 V2, I2C 0x5A)
// -----------------------------------------------------------------------------
//  Drives the ERM vibration motor with the chip's built-in effect library
//  (123 effects: clicks, buzzes, ramps). Up to 8 effects chain per "go".
//  Its EN pin hangs from AXP202 GPIO0.
// =============================================================================
#pragma once

#include "hal/axp202.h"
#include "hal/i2c_dev.h"

namespace hal {

namespace haptic {
// A few hand-picked entries of the ERM library A
constexpr uint8_t kStrongClick = 1;
constexpr uint8_t kSharpClick = 4;
constexpr uint8_t kDoubleClick = 10;
constexpr uint8_t kTripleClick = 12;
constexpr uint8_t kSoftBump = 7;
constexpr uint8_t kStrongBuzz = 14;
constexpr uint8_t kAlert750 = 15;
constexpr uint8_t kPulsing = 52;
constexpr uint8_t kTransitionClick = 58;
constexpr uint8_t kRampUp = 82;
constexpr uint8_t kRampDown = 70;
constexpr uint8_t kBuzzShort = 47;
}  // namespace haptic

class Drv2605 {
 public:
  static constexpr uint8_t kAddress = 0x5A;
  bool begin(TwoWire& bus, Axp202& pmu);
  bool present() const { return ok_; }

  // Plays a chain of up to 8 library effects (0 terminates early).
  void play(const uint8_t* effects, int count);
  void play(uint8_t effect) { play(&effect, 1); }
  void stop();
  // Standby (~4 uA) between effects; play() wakes it up. Cheap to call often.
  void standby();

 private:
  I2cDev dev_;
  bool ok_ = false;
  bool standby_ = false;
  uint32_t lastPlayMs_ = 0;
};

}  // namespace hal
