// =============================================================================
//  nmea.h - minimal NMEA 0183 parser (RMC + GGA + GSV), platform independent
// =============================================================================
#pragma once

#include <stdint.h>

namespace util {

struct GpsFix {
  bool timeValid = false;  // RMC status 'A' with a date
  int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;  // UTC
  bool posValid = false;
  double lat = 0, lon = 0;  // degrees, negative = S / W
  float speedKmh = 0, altitude = 0;
  int satsUsed = 0;    // GGA
  int satsInView = 0;  // GSV
  uint32_t sentences = 0, badChecksums = 0;
};

class NmeaParser {
 public:
  // Feed one byte; returns true when a full valid sentence was processed.
  bool feed(char c);
  const GpsFix& fix() const { return fix_; }
  const char* lastSentence() const { return last_; }

 private:
  bool process();
  char buf_[96] = {};
  char last_[96] = {};
  int len_ = 0;
  GpsFix fix_;
};

}  // namespace util
