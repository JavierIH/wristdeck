#include "hal/axp202.h"

namespace hal {

namespace {
// Register map (AXP202 datasheet, rev 1.x)
constexpr uint8_t REG_STATUS = 0x00;
constexpr uint8_t REG_MODE_CHG = 0x01;
constexpr uint8_t REG_IC_TYPE = 0x03;
constexpr uint8_t REG_POWER_OUT = 0x12;
constexpr uint8_t REG_LDO24_VOLT = 0x28;
constexpr uint8_t REG_LDO3_VOLT = 0x29;
constexpr uint8_t REG_IPS_SET = 0x30;
constexpr uint8_t REG_VOFF_SET = 0x31;
constexpr uint8_t REG_OFF_CTL = 0x32;
constexpr uint8_t REG_CHARGE1 = 0x33;
constexpr uint8_t REG_PEK_SET = 0x36;
constexpr uint8_t REG_INTEN1 = 0x40;
constexpr uint8_t REG_INTSTS1 = 0x48;
constexpr uint8_t REG_VBUS_VOLT_H = 0x5A;
constexpr uint8_t REG_VBUS_CURR_H = 0x5C;
constexpr uint8_t REG_TEMP_H = 0x5E;
constexpr uint8_t REG_BAT_VOLT_H = 0x78;
constexpr uint8_t REG_BAT_CHG_CURR_H = 0x7A;
constexpr uint8_t REG_BAT_DIS_CURR_H = 0x7C;
constexpr uint8_t REG_ADC_EN1 = 0x82;
constexpr uint8_t REG_ADC_EN2 = 0x83;
constexpr uint8_t REG_ADC_RATE = 0x84;
constexpr uint8_t REG_TIMER = 0x8A;
constexpr uint8_t REG_GPIO0_CTL = 0x90;
constexpr uint8_t REG_COULOMB_CHG = 0xB0;
constexpr uint8_t REG_COULOMB_DIS = 0xB4;
constexpr uint8_t REG_COULOMB_CTL = 0xB8;
constexpr uint8_t REG_FUEL_GAUGE = 0xB9;

constexpr uint8_t kDcdc3Bit = 1u << static_cast<uint8_t>(Axp202::Rail::DCDC3);

// LDO4 has a fixed, non-linear voltage table (REG 28H [3:0]).
constexpr uint16_t kLdo4Table[16] = {1250, 1300, 1400, 1500, 1600, 1700, 1800, 1900,
                                     2000, 2500, 2700, 2800, 3000, 3100, 3200, 3300};
}  // namespace

bool Axp202::begin(TwoWire& bus) {
  dev_.attach(&bus, kAddress);
  const int id = dev_.read8(REG_IC_TYPE);
  ok_ = (id == kChipId);
  return ok_;
}

// ---- Power rails --------------------------------------------------------------

bool Axp202::setRail(Rail rail, bool on) {
  if (!ok_) return false;
  const uint8_t bit = 1u << static_cast<uint8_t>(rail);
  if (bit == kDcdc3Bit && !on) return false;  // would kill the ESP32
  const int cur = dev_.read8(REG_POWER_OUT);
  if (cur < 0) return false;
  uint8_t next = on ? (cur | bit) : (cur & ~bit);
  next |= kDcdc3Bit;  // belt and braces
  return next == cur || dev_.write8(REG_POWER_OUT, next);
}

bool Axp202::railEnabled(Rail rail) {
  const int cur = dev_.read8(REG_POWER_OUT);
  return cur >= 0 && (cur & (1u << static_cast<uint8_t>(rail)));
}

int Axp202::railMask() { return dev_.read8(REG_POWER_OUT); }

bool Axp202::setLdo2Millivolts(uint16_t mv) {
  if (mv < 1800) mv = 1800;
  if (mv > 3300) mv = 3300;
  const uint8_t code = static_cast<uint8_t>((mv - 1800) / 100);
  return dev_.update8(REG_LDO24_VOLT, 0xF0, code << 4);
}

bool Axp202::setLdo3Millivolts(uint16_t mv) {
  if (mv < 700) mv = 700;
  if (mv > 3500) mv = 3500;
  const uint8_t code = static_cast<uint8_t>((mv - 700) / 25);
  return dev_.update8(REG_LDO3_VOLT, 0x7F, code);
}

bool Axp202::setLdo4Millivolts(uint16_t mv) {
  uint8_t best = 0;
  for (uint8_t i = 0; i < 16; ++i) {
    if (kLdo4Table[i] <= mv) best = i;
  }
  return dev_.update8(REG_LDO24_VOLT, 0x0F, best);
}

bool Axp202::setLdo3SwitchMode(bool switchMode) {
  return dev_.update8(REG_LDO3_VOLT, 0x80, switchMode ? 0x80 : 0x00);
}

bool Axp202::setGpio0(Gpio0 mode) {
  return dev_.update8(REG_GPIO0_CTL, 0x07, static_cast<uint8_t>(mode));
}

// ---- Charger & system ---------------------------------------------------------

bool Axp202::setVbusLimit(VbusLimit limit) {
  return dev_.update8(REG_IPS_SET, 0x03, static_cast<uint8_t>(limit));
}

bool Axp202::setChargeCurrent(uint16_t mA) {
  if (mA < 300) mA = 300;
  if (mA > 1800) mA = 1800;
  const uint8_t code = static_cast<uint8_t>((mA - 300) / 100);
  return dev_.update8(REG_CHARGE1, 0x0F, code);
}

bool Axp202::setChargeLed(ChargeLed mode) {
  // bit3: 0 = LED driven by the charger, 1 = driven by bits [5:4]
  uint8_t v = 0;
  switch (mode) {
    case ChargeLed::Charger: return dev_.update8(REG_OFF_CTL, 0x38, 0x00);
    case ChargeLed::Off: v = 0x08 | (0 << 4); break;
    case ChargeLed::Blink1Hz: v = 0x08 | (1 << 4); break;
    case ChargeLed::Blink4Hz: v = 0x08 | (2 << 4); break;
    case ChargeLed::On: v = 0x08 | (3 << 4); break;
  }
  return dev_.update8(REG_OFF_CTL, 0x38, v);
}

bool Axp202::setPekTiming(PowerOnHold powerOn, LongPress longPress, PowerOffHold powerOff) {
  // bit3 = power off when the button is held longer than the power-off time.
  // bit2 (PWROK delay) is left alone. The power-on time must be written too:
  // after a full power-off the chip falls back to its OTP default (3 s).
  const uint8_t v = (static_cast<uint8_t>(powerOn) << 6) | (static_cast<uint8_t>(longPress) << 4) | 0x08 |
                    static_cast<uint8_t>(powerOff);
  return dev_.update8(REG_PEK_SET, 0xFB, v);
}

bool Axp202::setShutdownVoltage(uint16_t mv) {
  if (mv < 2600) mv = 2600;
  if (mv > 3300) mv = 3300;
  return dev_.update8(REG_VOFF_SET, 0x07, static_cast<uint8_t>((mv - 2600) / 100));
}

bool Axp202::enableAdcs(uint8_t en1Mask, uint8_t en2Mask) {
  bool ok = true;
  if (en1Mask) ok &= dev_.setBits(REG_ADC_EN1, en1Mask);
  if (en2Mask) ok &= dev_.setBits(REG_ADC_EN2, en2Mask);
  return ok;
}

// ---- Readings -----------------------------------------------------------------

uint16_t Axp202::read12(uint8_t regHigh) {
  uint8_t b[2] = {0, 0};
  if (!dev_.read(regHigh, b, 2)) return 0;
  return static_cast<uint16_t>((b[0] << 4) | (b[1] & 0x0F));
}

uint16_t Axp202::read13(uint8_t regHigh) {
  uint8_t b[2] = {0, 0};
  if (!dev_.read(regHigh, b, 2)) return 0;
  return static_cast<uint16_t>((b[0] << 5) | (b[1] & 0x1F));
}

bool Axp202::readStatus(Status& st) {
  uint8_t b[2];
  if (!dev_.read(REG_STATUS, b, 2)) return false;
  st.vbusPresent = b[0] & (1 << 5);
  st.vbusUsable = b[0] & (1 << 4);
  st.charging = b[1] & (1 << 6);
  st.battPresent = b[1] & (1 << 5);
  st.battActivating = b[1] & (1 << 3);
  return true;
}

float Axp202::batteryMillivolts() { return read12(REG_BAT_VOLT_H) * 1.1f; }
float Axp202::chargeCurrentMilliamps() { return read12(REG_BAT_CHG_CURR_H) * 0.5f; }
float Axp202::dischargeCurrentMilliamps() { return read13(REG_BAT_DIS_CURR_H) * 0.5f; }
float Axp202::vbusMillivolts() { return read12(REG_VBUS_VOLT_H) * 1.7f; }
float Axp202::vbusCurrentMilliamps() { return read12(REG_VBUS_CURR_H) * 0.375f; }
float Axp202::dieTemperatureC() { return read12(REG_TEMP_H) * 0.1f - 144.7f; }

int Axp202::fuelGaugePercent() {
  const int v = dev_.read8(REG_FUEL_GAUGE);
  if (v < 0 || (v & 0x80)) return -1;
  return v > 100 ? 100 : v;
}

// ---- Coulomb counter ------------------------------------------------------------

bool Axp202::coulombEnable(bool on) { return dev_.update8(REG_COULOMB_CTL, 0xC0, on ? 0x80 : 0x00); }

bool Axp202::coulombClear() { return dev_.setBits(REG_COULOMB_CTL, 0x20); }

float Axp202::coulombMilliampHours() {
  uint8_t c[4], d[4];
  if (!dev_.read(REG_COULOMB_CHG, c, 4) || !dev_.read(REG_COULOMB_DIS, d, 4)) return 0.0f;
  const uint32_t chg = (uint32_t(c[0]) << 24) | (uint32_t(c[1]) << 16) | (uint32_t(c[2]) << 8) | c[3];
  const uint32_t dis = (uint32_t(d[0]) << 24) | (uint32_t(d[1]) << 16) | (uint32_t(d[2]) << 8) | d[3];
  const int rateReg = dev_.read8(REG_ADC_RATE);
  const float rateHz = 25.0f * float(1 << ((rateReg < 0 ? 0 : rateReg) >> 6));
  // Datasheet: C = 65536 * 0.5 mA * (Ccharge - Cdischarge) / 3600 / ADC rate
  return 65536.0f * 0.5f * (float(chg) - float(dis)) / 3600.0f / rateHz;
}

// ---- Interrupts -----------------------------------------------------------------

bool Axp202::enableIrq(uint64_t mask, bool on) {
  bool ok = true;
  for (uint8_t i = 0; i < 5; ++i) {
    const uint8_t bits = static_cast<uint8_t>(mask >> (8 * i));
    if (!bits) continue;
    ok &= dev_.update8(REG_INTEN1 + i, bits, on ? bits : 0);
  }
  return ok;
}

bool Axp202::disableAllIrqs() {
  bool ok = true;
  for (uint8_t i = 0; i < 5; ++i) ok &= dev_.write8(REG_INTEN1 + i, 0x00);
  return ok;
}

uint64_t Axp202::readIrq() {
  uint8_t b[5];
  if (!dev_.read(REG_INTSTS1, b, 5)) return 0;
  uint64_t v = 0;
  for (int i = 4; i >= 0; --i) v = (v << 8) | b[i];
  return v;
}

bool Axp202::clearIrq(uint64_t mask) {
  bool ok = true;
  for (uint8_t i = 0; i < 5; ++i) {
    const uint8_t bits = static_cast<uint8_t>(mask >> (8 * i));
    if (bits) ok &= dev_.write8(REG_INTSTS1 + i, bits);  // write-1-to-clear
  }
  return ok;
}

// ---- Timer ------------------------------------------------------------------------

bool Axp202::setTimerMinutes(uint8_t minutes) {
  // Writing the value also clears a pending timeout flag (bit7, W1C).
  return dev_.write8(REG_TIMER, 0x80 | (minutes & 0x7F));
}

bool Axp202::clearTimerFlag() { return dev_.setBits(REG_TIMER, 0x80); }

void Axp202::powerOff() { dev_.setBits(REG_OFF_CTL, 0x80); }

}  // namespace hal
