#include "hal/pcf8563.h"

#include <sys/time.h>

#include "hal/log.h"

namespace hal {

namespace {
constexpr uint8_t REG_CTRL1 = 0x00;
constexpr uint8_t REG_SECONDS = 0x02;
constexpr uint8_t REG_CLKOUT = 0x0D;

inline uint8_t bcd2bin(uint8_t v) { return static_cast<uint8_t>((v >> 4) * 10 + (v & 0x0F)); }
inline uint8_t bin2bcd(int v) { return static_cast<uint8_t>(((v / 10) << 4) | (v % 10)); }
}  // namespace

bool Pcf8563::begin(TwoWire& bus) {
  dev_.attach(&bus, kAddress);
  ok_ = dev_.probe();
  if (!ok_) return false;
  dev_.write8(REG_CTRL1, 0x00);   // clock running, normal mode
  dev_.write8(REG_CLKOUT, 0x00);  // CLKOUT off: nobody listens, it only burns current
  return true;
}

bool Pcf8563::read(struct tm& t, bool& valid) {
  uint8_t b[7];
  if (!dev_.read(REG_SECONDS, b, 7)) return false;
  valid = !(b[0] & 0x80);  // VL: voltage dropped, time is garbage
  t = {};
  t.tm_sec = bcd2bin(b[0] & 0x7F);
  t.tm_min = bcd2bin(b[1] & 0x7F);
  t.tm_hour = bcd2bin(b[2] & 0x3F);
  t.tm_mday = bcd2bin(b[3] & 0x3F);
  t.tm_wday = b[4] & 0x07;
  t.tm_mon = bcd2bin(b[5] & 0x1F) - 1;
  t.tm_year = 100 + bcd2bin(b[6]);  // 20xx
  if (t.tm_year < 124 || t.tm_mon < 0 || t.tm_mon > 11 || t.tm_mday < 1) valid = false;
  return true;
}

bool Pcf8563::write(const struct tm& t) {
  const uint8_t b[7] = {bin2bcd(t.tm_sec),          bin2bcd(t.tm_min),        bin2bcd(t.tm_hour),
                        bin2bcd(t.tm_mday),         uint8_t(t.tm_wday & 0x07), bin2bcd(t.tm_mon + 1),
                        bin2bcd(t.tm_year % 100)};  // writing seconds also clears VL
  return dev_.write(REG_SECONDS, b, 7);
}

bool Pcf8563::toSystem() {
  struct tm t;
  bool valid = false;
  if (!read(t, valid) || !valid) return false;
  // mktime() applies TZ; compute UTC epoch by hand instead.
  int y = t.tm_year + 1900, m = t.tm_mon + 1;
  if (m <= 2) {
    y -= 1;
    m += 12;
  }
  const long days = 365L * y + y / 4 - y / 100 + y / 400 + (153 * (m - 3) + 2) / 5 + t.tm_mday - 719469L;
  timeval tv{static_cast<time_t>(days * 86400L + t.tm_hour * 3600L + t.tm_min * 60L + t.tm_sec), 0};
  settimeofday(&tv, nullptr);
  return true;
}

bool Pcf8563::fromSystem() {
  time_t now = time(nullptr);
  struct tm t;
  gmtime_r(&now, &t);
  return write(t);
}

}  // namespace hal
