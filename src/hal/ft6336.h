// =============================================================================
//  ft6336.h - FocalTech FT6336/FT6236 capacitive touch + gesture recogniser
// -----------------------------------------------------------------------------
//  Polled over I2C (Wire1 0x38). Raw coordinates already match the panel
//  orientation (MADCTL MX|MY); they are halved to the 120x120 canvas.
//  The recogniser turns raw contacts into Tap / LongPress / Swipe events.
// =============================================================================
#pragma once

#include "hal/i2c_dev.h"

namespace hal {

enum class Gesture : uint8_t { None, Tap, LongPress, SwipeLeft, SwipeRight, SwipeUp, SwipeDown };

struct TouchEvent {
  Gesture gesture = Gesture::None;
  int x = 0, y = 0;    // canvas coordinates of the start point
  int dx = 0, dy = 0;  // displacement for swipes
};

class Ft6336 {
 public:
  static constexpr uint8_t kAddress = 0x38;
  bool begin(TwoWire& bus);
  bool present() const { return ok_; }

  // Call every frame (~50 Hz). Returns an event when a gesture completes.
  TouchEvent poll(uint32_t nowMs);
  bool touching() const { return down_; }
  int x() const { return curX_; }
  int y() const { return curY_; }

  // Power modes: monitor keeps wake-on-touch at low current, hibernate is
  // deepest (needs a reset to come back).
  void monitorMode();
  void activeMode();

 private:
  I2cDev dev_;
  bool ok_ = false;
  bool down_ = false;
  bool longSent_ = false;
  int startX_ = 0, startY_ = 0, curX_ = 0, curY_ = 0;
  uint32_t downMs_ = 0;
};

}  // namespace hal
