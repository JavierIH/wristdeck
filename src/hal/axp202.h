// =============================================================================
//  axp202.h - X-Powers AXP202 power management unit driver
// -----------------------------------------------------------------------------
//  The AXP202 is the heart of the T-Watch power tree:
//    * DCDC3  -> ESP32 3V3 (never switch it off: the watch dies instantly)
//    * LDO2   -> backlight (V1: backlight + display)
//    * LDO3   -> V1 audio / V2 display + touch
//    * LDO4   -> V2 GPS / V3 audio
//    * EXTEN  -> V2 touch reset line
//  It also hosts the side button (PEK), the Li-Po charger, a fuel gauge,
//  a coulomb counter, a pile of ADCs and an interrupt line wired to GPIO35.
// =============================================================================
#pragma once

#include <stdint.h>

#include "hal/i2c_dev.h"

namespace hal {

class Axp202 {
 public:
  static constexpr uint8_t kAddress = 0x35;
  static constexpr uint8_t kChipId = 0x41;

  // Bit positions in REG 12H (power output control).
  enum class Rail : uint8_t { EXTEN = 0, DCDC3 = 1, LDO2 = 2, LDO4 = 3, DCDC2 = 4, LDO3 = 6 };

  enum class VbusLimit : uint8_t { mA900 = 0, mA500 = 1, mA100 = 2, None = 3 };

  enum class ChargeLed : uint8_t { Charger, Off, Blink1Hz, Blink4Hz, On };

  // REG 90H [2:0]
  enum class Gpio0 : uint8_t { OutputLow = 0, OutputHigh = 1, Input = 2, Ldo = 3, Adc = 4, Floating = 7 };

  // REG 36H [5:4] / [1:0]
  enum class LongPress : uint8_t { s1 = 0, s1_5 = 1, s2 = 2, s2_5 = 3 };
  enum class PowerOffHold : uint8_t { s4 = 0, s6 = 1, s8 = 2, s10 = 3 };
  // REG 36H [7:6], AXP202 coding (differs from the AXP192!)
  enum class PowerOnHold : uint8_t { ms128 = 0, s3 = 1, s1 = 2, s2 = 3 };

  // Interrupt sources. Value = 1 << (status register index * 8 + bit).
  struct Irq {
    static constexpr uint64_t VbusRemoved = 1ull << 2;
    static constexpr uint64_t VbusInserted = 1ull << 3;
    static constexpr uint64_t ChargeDone = 1ull << 10;
    static constexpr uint64_t ChargeStart = 1ull << 11;
    static constexpr uint64_t BattRemoved = 1ull << 14;
    static constexpr uint64_t BattInserted = 1ull << 15;
    static constexpr uint64_t PekLong = 1ull << 16;
    static constexpr uint64_t PekShort = 1ull << 17;
    static constexpr uint64_t ChipOverTemp = 1ull << 23;
    static constexpr uint64_t LowWarn2 = 1ull << 24;
    static constexpr uint64_t LowWarn1 = 1ull << 25;
    static constexpr uint64_t PekFalling = 1ull << 37;
    static constexpr uint64_t PekRising = 1ull << 38;
    static constexpr uint64_t Timer = 1ull << 39;
  };

  struct Status {
    bool vbusPresent = false;   // USB cable plugged
    bool vbusUsable = false;    // ...and good enough to power the system
    bool charging = false;      // charger is actively pushing current
    bool battPresent = false;   // a battery is connected
    bool battActivating = false;
  };

  bool begin(TwoWire& bus);
  bool present() const { return ok_; }
  I2cDev& dev() { return dev_; }

  // ---- Power rails ----------------------------------------------------------
  bool setRail(Rail rail, bool on);
  bool railEnabled(Rail rail);
  int railMask();  // raw REG 12H, -1 on error
  bool setLdo2Millivolts(uint16_t mv);  // 1800..3300, 100 mV steps
  bool setLdo3Millivolts(uint16_t mv);  // 700..3500, 25 mV steps
  bool setLdo4Millivolts(uint16_t mv);  // nearest entry of the LDO4 table
  bool setLdo3SwitchMode(bool switchMode);  // true: output follows LDO3IN
  bool setGpio0(Gpio0 mode);

  // ---- Charger & system -----------------------------------------------------
  bool setVbusLimit(VbusLimit limit);
  bool setChargeCurrent(uint16_t mA);       // 300..1800 mA, 100 mA steps
  bool setChargeLed(ChargeLed mode);
  bool setPekTiming(PowerOnHold powerOn, LongPress longPress, PowerOffHold powerOff);
  bool setShutdownVoltage(uint16_t mv);     // 2600..3300 mV, 100 mV steps
  bool enableAdcs(uint8_t en1Mask, uint8_t en2Mask);  // REG 82H / 83H (OR-ed in)

  // ---- Readings -------------------------------------------------------------
  bool readStatus(Status& st);
  float batteryMillivolts();
  float chargeCurrentMilliamps();
  float dischargeCurrentMilliamps();
  float vbusMillivolts();
  float vbusCurrentMilliamps();
  float dieTemperatureC();
  int fuelGaugePercent();  // 0..100, -1 if the gauge is not ready

  // ---- Coulomb counter ------------------------------------------------------
  bool coulombEnable(bool on);
  bool coulombClear();
  float coulombMilliampHours();  // net charge since the last clear

  // ---- Interrupts -----------------------------------------------------------
  bool enableIrq(uint64_t mask, bool on = true);
  bool disableAllIrqs();
  uint64_t readIrq();   // 0 on error
  bool clearIrq(uint64_t mask = ~0ull);

  // ---- Wake-up timer (minutes) ---------------------------------------------
  bool setTimerMinutes(uint8_t minutes);
  bool clearTimerFlag();

  // Cuts every rail. Only the side button (or USB) brings the watch back.
  void powerOff();

 private:
  uint16_t read12(uint8_t regHigh);  // H8 + L4
  uint16_t read13(uint8_t regHigh);  // H8 + L5

  I2cDev dev_;
  bool ok_ = false;
};

// REG 82H bits
namespace axp_adc1 {
constexpr uint8_t BattVoltage = 1 << 7;
constexpr uint8_t BattCurrent = 1 << 6;
constexpr uint8_t AcinVoltage = 1 << 5;
constexpr uint8_t AcinCurrent = 1 << 4;
constexpr uint8_t VbusVoltage = 1 << 3;
constexpr uint8_t VbusCurrent = 1 << 2;
constexpr uint8_t ApsVoltage = 1 << 1;
constexpr uint8_t TsPin = 1 << 0;
}  // namespace axp_adc1

// REG 83H bits
namespace axp_adc2 {
constexpr uint8_t DieTemp = 1 << 7;
}  // namespace axp_adc2

}  // namespace hal
