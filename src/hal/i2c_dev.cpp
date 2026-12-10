#include "hal/i2c_dev.h"

namespace hal {

bool i2cProbe(TwoWire& bus, uint8_t addr) {
  bus.beginTransmission(addr);
  return bus.endTransmission() == 0;
}

int i2cScan(TwoWire& bus, char* out, size_t outLen) {
  int found = 0;
  size_t pos = 0;
  if (outLen) out[0] = '\0';
  for (uint8_t addr = 0x08; addr < 0x78; ++addr) {
    if (!i2cProbe(bus, addr)) continue;
    ++found;
    if (out && pos + 6 < outLen) {
      pos += snprintf(out + pos, outLen - pos, "%s0x%02X", found > 1 ? " " : "", addr);
    }
  }
  return found;
}

bool I2cDev::probe() const { return bus_ && i2cProbe(*bus_, addr_); }

bool I2cDev::read(uint8_t reg, uint8_t* dst, size_t len) const {
  if (!bus_) return false;
  bus_->beginTransmission(addr_);
  bus_->write(reg);
  if (bus_->endTransmission(false) != 0) return false;
  const size_t got = bus_->requestFrom(addr_, len, true);
  if (got != len) {
    while (bus_->available()) bus_->read();
    return false;
  }
  for (size_t i = 0; i < len; ++i) dst[i] = static_cast<uint8_t>(bus_->read());
  return true;
}

bool I2cDev::write(uint8_t reg, const uint8_t* src, size_t len) const {
  if (!bus_) return false;
  bus_->beginTransmission(addr_);
  bus_->write(reg);
  if (len) bus_->write(src, len);
  return bus_->endTransmission() == 0;
}

int I2cDev::read8(uint8_t reg) const {
  uint8_t v = 0;
  return read(reg, &v, 1) ? v : -1;
}

bool I2cDev::write8(uint8_t reg, uint8_t value) const { return write(reg, &value, 1); }

bool I2cDev::update8(uint8_t reg, uint8_t mask, uint8_t value) const {
  const int cur = read8(reg);
  if (cur < 0) return false;
  const uint8_t next = static_cast<uint8_t>((cur & ~mask) | (value & mask));
  if (next == cur) return true;
  return write8(reg, next);
}

}  // namespace hal
