// =============================================================================
//  i2c_dev.h - thin, register-oriented wrapper around an Arduino TwoWire bus
// -----------------------------------------------------------------------------
//  Every chip on the T-Watch (PMU, RTC, IMU, touch, haptics) is a classic
//  "register file behind an I2C address". This helper keeps the drivers small
//  and readable: read8/write8/update8 plus burst read/write.
// =============================================================================
#pragma once

#include <Arduino.h>
#include <Wire.h>

namespace hal {

class I2cDev {
 public:
  I2cDev() = default;
  I2cDev(TwoWire* bus, uint8_t addr) : bus_(bus), addr_(addr) {}

  void attach(TwoWire* bus, uint8_t addr) {
    bus_ = bus;
    addr_ = addr;
  }

  bool attached() const { return bus_ != nullptr; }
  uint8_t address() const { return addr_; }
  TwoWire* bus() const { return bus_; }

  // True if the device ACKs its address.
  bool probe() const;

  // Burst access starting at `reg`. Return false on any bus error.
  bool read(uint8_t reg, uint8_t* dst, size_t len) const;
  bool write(uint8_t reg, const uint8_t* src, size_t len) const;

  // Single register helpers. read8() returns -1 on bus error.
  int read8(uint8_t reg) const;
  bool write8(uint8_t reg, uint8_t value) const;

  // Read-modify-write: bits in `mask` are replaced by the same bits of `value`.
  bool update8(uint8_t reg, uint8_t mask, uint8_t value) const;
  bool setBits(uint8_t reg, uint8_t bits) const { return update8(reg, bits, bits); }
  bool clearBits(uint8_t reg, uint8_t bits) const { return update8(reg, bits, 0); }

 private:
  TwoWire* bus_ = nullptr;
  uint8_t addr_ = 0;
};

// True if something ACKs `addr` on `bus`.
bool i2cProbe(TwoWire& bus, uint8_t addr);

// Writes a one-line map of responding addresses, e.g. "0x19 0x35 0x51".
// Returns the number of devices found.
int i2cScan(TwoWire& bus, char* out, size_t outLen);

}  // namespace hal
