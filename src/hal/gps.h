// =============================================================================
//  gps.h - Quectel L76K GNSS receiver (T-Watch 2020 V2 only)
// -----------------------------------------------------------------------------
//  Powered from AXP202 LDO4 (3.3 V), NMEA at 9600 baud on UART1. The radio
//  draws ~25 mA, so it is only switched on for a time sync or a GPS app.
// =============================================================================
#pragma once

#include "core/util/nmea.h"
#include "hal/axp202.h"
#include "hal/board.h"

namespace hal {

class Gps {
 public:
  bool available() const { return board().hasGps; }
  void powerOn(Axp202& pmu);
  void powerOff(Axp202& pmu);
  bool powered() const { return on_; }
  uint32_t onSinceMs() const { return onSince_; }

  // Drains the UART into the parser. Call often while powered.
  void poll();
  const util::GpsFix& fix() const { return parser_.fix(); }
  const char* lastSentence() const { return parser_.lastSentence(); }

 private:
  util::NmeaParser parser_;
  bool on_ = false;
  uint32_t onSince_ = 0;
};

}  // namespace hal
