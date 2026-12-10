#include "hal/gps.h"

#include <Arduino.h>

#include "hal/log.h"

namespace hal {

void Gps::powerOn(Axp202& pmu) {
  if (on_ || !available()) return;
  parser_ = util::NmeaParser();
  pmu.setLdo4Millivolts(3300);
  pmu.setRail(Axp202::Rail::LDO4, true);
  if (board().gpsWake >= 0) {
    pinMode(board().gpsWake, OUTPUT);
    digitalWrite(board().gpsWake, HIGH);  // keep the module awake
  }
  Serial1.begin(9600, SERIAL_8N1, board().gpsRx, board().gpsTx);
  on_ = true;
  onSince_ = millis();
  LOGI("GPS", "powered on");
}

void Gps::powerOff(Axp202& pmu) {
  if (!on_) return;
  Serial1.end();
  if (board().gpsWake >= 0) pinMode(board().gpsWake, INPUT);
  pmu.setRail(Axp202::Rail::LDO4, false);
  on_ = false;
  LOGI("GPS", "powered off after %lus (%lu sentences)", (millis() - onSince_) / 1000,
       static_cast<unsigned long>(parser_.fix().sentences));
}

void Gps::poll() {
  if (!on_) return;
  while (Serial1.available()) {
    const char c = static_cast<char>(Serial1.read());
    if (parser_.feed(c) && parser_.fix().sentences == 1) LOGI("GPS", "first NMEA: %s", parser_.lastSentence());
  }
}

}  // namespace hal
