// =============================================================================
//  imu.h - Bosch BMA423 accelerometer: hardware step counter
// -----------------------------------------------------------------------------
//  The BMA423 counts steps in its own feature engine, even while the ESP32
//  sleeps, for ~20 uA. We only read the counter now and then.
// =============================================================================
#pragma once

#include <stdint.h>

namespace hal {

class Imu {
 public:
  bool begin();
  bool present() const { return ok_; }
  uint32_t steps();
  void resetSteps();

 private:
  bool ok_ = false;
};

}  // namespace hal
