#include "hal/imu.h"

#include <AccelerometerDrv.hpp>
#include <Wire.h>

#include "hal/log.h"

namespace hal {

namespace {
SensorBMA423 gBma;
}

bool Imu::begin() {
  ok_ = gBma.begin(Wire, BMA4XX_I2C_ADDR_SDO_HIGH);
  if (!ok_) {
    LOGE("IMU", "BMA423 init failed");
    return false;
  }
  // 50 Hz is the lowest rate the step-counter feature engine is specified for.
  gBma.configAccelerometer(OperationMode::NORMAL, AccelFullScaleRange::FS_2G, 50.0f, AccelBandwidth::NORMAL_AVG4,
                           AccelPerfMode::CIC_AVG_MODE);
  ok_ = gBma.enableStepCounter(true, 0, false);
  LOGI("IMU", "BMA423 step counter %s, steps %lu", ok_ ? "on" : "FAILED", static_cast<unsigned long>(steps()));
  return ok_;
}

uint32_t Imu::steps() { return ok_ ? gBma.getStepCount() : 0; }

void Imu::resetSteps() {
  if (ok_) gBma.resetStepCounter();
}

}  // namespace hal
