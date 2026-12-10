// =============================================================================
//  pcf8563.h - NXP PCF8563 real-time clock (I2C 0x51)
// -----------------------------------------------------------------------------
//  Keeps time while the ESP32 sleeps or the AXP202 is off (it runs from the
//  backup supply). We store UTC in it; the timezone is applied by libc (TZ).
// =============================================================================
#pragma once

#include <time.h>

#include "hal/i2c_dev.h"

namespace hal {

class Pcf8563 {
 public:
  static constexpr uint8_t kAddress = 0x51;

  bool begin(TwoWire& bus);
  bool present() const { return ok_; }

  // UTC broken-down time. Returns false on bus error.
  bool read(struct tm& utc, bool& valid);
  bool write(const struct tm& utc);

  // Copies RTC -> ESP32 system clock. Returns false if the RTC lost power.
  bool toSystem();
  // Copies ESP32 system clock -> RTC.
  bool fromSystem();

 private:
  I2cDev dev_;
  bool ok_ = false;
};

}  // namespace hal
