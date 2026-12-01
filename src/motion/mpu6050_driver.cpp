#include "mpu6050_driver.h"

#include <Arduino.h>

namespace {
// Bit definitions for MPU-6050 configuration registers
constexpr uint8_t CONFIG_DLPF_44HZ       = 0x03; // Accel 44 Hz / Gyro 42 Hz, Fs = 1 kHz
constexpr uint8_t GYRO_FS_500DPS         = 0x08; // FS_SEL = 1 (±500 dps, 65.5 LSB/dps)
constexpr uint8_t ACCEL_FS_4G            = 0x08; // AFS_SEL = 1 (±4g, 8192 LSB/g)
constexpr uint8_t ACCEL_HPF_5HZ          = 0x01; // 5 Hz HPF removes static 1g for motion detect
constexpr uint8_t SMPLRT_DIV_50HZ        = 19;   // 1000 Hz / (1 + 19) = 50 Hz
constexpr uint8_t INT_CFG_ACTIVE_HIGH_PP       = 0x00; // Active-HIGH, push-pull, 50 us pulse
constexpr uint8_t INT_CFG_ACTIVE_HIGH_PP_LATCH = 0x20; // LATCH_INT_EN=1, Active-HIGH, push-pull (F-09)
constexpr uint8_t INT_EN_NONE            = 0x00;
constexpr uint8_t INT_EN_MOTION          = 0x40; // MOT_EN (bit 6)
constexpr uint8_t PWR1_CLK_PLL_X         = 0x01; // Awake, PLL with X gyro reference
constexpr uint8_t PWR1_CLK_INT8M         = 0x00; // Awake, internal 8 MHz osc
constexpr uint8_t PWR1_LP_CYCLE          = 0x28; // CYCLE=1 (bit5), SLEEP=0, TEMP_DIS=1 (bit3), CLKSEL=0
constexpr uint8_t PWR1_SLEEP             = 0x40; // SLEEP=1 (bit6)
constexpr uint8_t PWR2_ALL_ACTIVE        = 0x00;
constexpr uint8_t PWR2_GYRO_STBY         = 0x07; // STBY_XG | STBY_YG | STBY_ZG
constexpr uint8_t PWR2_LP_5HZ_GYRO_STBY  = 0x47; // LP_WAKE_CTRL=01 (5 Hz) | gyros standby
} // namespace

Mpu6050Driver::Mpu6050Driver()
    : wire_(&Wire),
      i2cAddr_(0),
      whoAmI_(0),
      consecutiveErrors_(0),
      healthy_(false),
      lowPowerCycle_(false),
      sleeping_(false) {}

bool Mpu6050Driver::isAcceptedWhoAmI(uint8_t id) {
  // Clone-tolerant acceptance list: genuine MPU-6050 (0x68), AD0/clone variants (0x69, 0x70, 0x72, 0x98).
  switch (id) {
    case 0x68:
    case 0x70:
    case 0x72:
    case 0x98:
    case 0x69:
      return true;
    default:
      return false;
  }
}

bool Mpu6050Driver::begin(TwoWire* wire) {
  wire_ = (wire != nullptr) ? wire : &Wire;
  i2cAddr_ = 0;
  whoAmI_ = 0;
  consecutiveErrors_ = 0;
  healthy_ = false;
  lowPowerCycle_ = false;
  sleeping_ = false;

  uint8_t probedId = 0;
  if (probeAddress(MPU6050_I2C_ADDR, probedId)) {
    i2cAddr_ = MPU6050_I2C_ADDR;
    whoAmI_ = probedId;
  } else {
    uint8_t altId = 0;
    if (probeAddress(MPU6050_I2C_ADDR_ALT, altId)) {
      i2cAddr_ = MPU6050_I2C_ADDR_ALT;
      whoAmI_ = altId;
    } else {
      // Preserve whichever raw WHO_AM_I byte was last observed (0 if neither ACKed).
      whoAmI_ = (altId != 0) ? altId : probedId;
      return false;
    }
  }

  // Clear any latched wake interrupt from deep sleep (INT_STATUS 0x3A) before reconfiguring.
  (void)readIntStatus();

  if (!setNormalMode()) {
    healthy_ = false;
    return false;
  }

  healthy_ = true;
  consecutiveErrors_ = 0;
  return true;
}

bool Mpu6050Driver::tryRecover() {
  if (wire_ == nullptr) {
    return false;
  }
  return begin(wire_);
}

bool Mpu6050Driver::setNormalMode() {
  if (wire_ == nullptr || i2cAddr_ == 0) {
    return false;
  }

  // Wake device first without blocking 100 ms full reset; clear SLEEP & CYCLE.
  if (!writeReg(REG_PWR_MGMT_1, PWR1_CLK_PLL_X)) {
    return false;
  }
  // Brief 2 ms settle for clock/PLL after waking from SLEEP/CYCLE.
  delay(2);

  if (!writeReg(REG_PWR_MGMT_2, PWR2_ALL_ACTIVE)) return false;
  if (!writeReg(REG_USER_CTRL, 0x00)) return false;       // FIFO & I2C master off
  if (!writeReg(REG_INT_ENABLE, INT_EN_NONE)) return false;
  if (!writeReg(REG_INT_PIN_CFG, INT_CFG_ACTIVE_HIGH_PP)) return false;
  if (!writeReg(REG_CONFIG, CONFIG_DLPF_44HZ)) return false;
  if (!writeReg(REG_SMPLRT_DIV, SMPLRT_DIV_50HZ)) return false;
  if (!writeReg(REG_GYRO_CONFIG, GYRO_FS_500DPS)) return false;
  if (!writeReg(REG_ACCEL_CONFIG, ACCEL_FS_4G)) return false;

  // Clear any latched interrupt status.
  (void)readIntStatus();

  lowPowerCycle_ = false;
  sleeping_ = false;
  healthy_ = true;
  consecutiveErrors_ = 0;
  return true;
}

bool Mpu6050Driver::setLowPowerCycleMode() {
  if (wire_ == nullptr || i2cAddr_ == 0) {
    return false;
  }

  // Per MPU-6050 datasheet: clear SLEEP/CYCLE first, select 8 MHz internal osc,
  // put gyros into standby, then set LP_WAKE_CTRL=5 Hz and CYCLE=1 + TEMP_DIS=1.
  if (!writeReg(REG_PWR_MGMT_1, PWR1_CLK_INT8M)) return false;
  if (!writeReg(REG_ACCEL_CONFIG, ACCEL_FS_4G)) return false;
  if (!writeReg(REG_INT_ENABLE, INT_EN_NONE)) return false;
  if (!writeReg(REG_PWR_MGMT_2, PWR2_LP_5HZ_GYRO_STBY)) return false;
  if (!writeReg(REG_PWR_MGMT_1, PWR1_LP_CYCLE)) return false;

  lowPowerCycle_ = true;
  sleeping_ = false;
  return true;
}

bool Mpu6050Driver::configureMotionWakeInterrupt(uint8_t thresholdMg, uint8_t durationMs) {
  if (wire_ == nullptr || i2cAddr_ == 0) {
    return false;
  }

  // Wake into internal 8 MHz clock with CYCLE=0 while programming motion registers.
  if (!writeReg(REG_PWR_MGMT_1, PWR1_CLK_INT8M)) return false;
  if (!writeReg(REG_PWR_MGMT_2, PWR2_GYRO_STBY)) return false;
  if (!writeReg(REG_INT_ENABLE, INT_EN_NONE)) return false;

  // ±4g full scale + 5 Hz ACCEL_HPF removes static gravity before MOT_THR comparison.
  // NOTE [HW/CLONE]: Some MPU-6050 clone revisions (e.g. 0x72/0x98) vary slightly in
  // MOT_THR LSB weight (1 mg vs 2 mg per LSB) and HPF behavior; verify on target board.
  if (!writeReg(REG_ACCEL_CONFIG, static_cast<uint8_t>(ACCEL_FS_4G | ACCEL_HPF_5HZ))) {
    return false;
  }

  // Active-HIGH, push-pull, latched interrupt pin (LATCH_INT_EN=1, 0x20) so ESP32-C3
  // deep sleep on the 150 kHz slow clock never misses a 50 us pulse (F-09).
  if (!writeReg(REG_INT_PIN_CFG, INT_CFG_ACTIVE_HIGH_PP_LATCH)) return false;

  // MPU-6050 Rev 4.2 MOT_THR is 2 mg/LSB; clamp to [1, 255].
  uint16_t scaledThr = (static_cast<uint16_t>(thresholdMg) + 1U) / 2U;
  if (scaledThr < 1U) scaledThr = 1U;
  if (scaledThr > 255U) scaledThr = 255U;
  const uint8_t durReg = (durationMs == 0U) ? 1U : durationMs;

  if (!writeReg(REG_MOT_THR, static_cast<uint8_t>(scaledThr))) return false;
  if (!writeReg(REG_MOT_DUR, durReg)) return false;

  // Clear any stale interrupt before arming MOT_EN.
  (void)readIntStatus();

  if (!writeReg(REG_INT_ENABLE, INT_EN_MOTION)) return false;

  // Enter 5 Hz Low-Power Accel Cycle mode with gyros in standby and temp sensor off.
  if (!writeReg(REG_PWR_MGMT_2, PWR2_LP_5HZ_GYRO_STBY)) return false;
  if (!writeReg(REG_PWR_MGMT_1, PWR1_LP_CYCLE)) return false;

  lowPowerCycle_ = true;
  sleeping_ = false;
  return true;
}

bool Mpu6050Driver::sleepPowerOff() {
  if (wire_ == nullptr || i2cAddr_ == 0) {
    return false;
  }

  // Disable motion interrupt before entering SLEEP so INT stays LOW in CRITICAL/HIBERNATE.
  (void)writeReg(REG_INT_ENABLE, INT_EN_NONE);
  (void)readIntStatus();
  if (!writeReg(REG_PWR_MGMT_1, PWR1_SLEEP)) {
    return false;
  }

  lowPowerCycle_ = false;
  sleeping_ = true;
  return true;
}

uint8_t Mpu6050Driver::readIntStatus() {
  if (wire_ == nullptr || i2cAddr_ == 0) {
    return 0;
  }
  uint8_t status = 0;
  if (!readReg(i2cAddr_, REG_INT_STATUS, status)) {
    return 0;
  }
  return status;
}

bool Mpu6050Driver::readBurst(MpuRawSample& out) {
  if (wire_ == nullptr || i2cAddr_ == 0 || sleeping_) {
    return false;
  }

  wire_->beginTransmission(i2cAddr_);
  wire_->write(REG_ACCEL_XOUT_H);
  if (wire_->endTransmission(false) != 0) {
    recordError();
    return false;
  }

  const uint8_t received = wire_->requestFrom(i2cAddr_, static_cast<uint8_t>(14));
  if (received != 14) {
    // Drain any partial bytes left in Wire RX buffer.
    while (wire_->available() > 0) {
      (void)wire_->read();
    }
    recordError();
    return false;
  }

  uint8_t buf[14];
  for (uint8_t i = 0; i < 14; ++i) {
    const int b = wire_->read();
    if (b < 0) {
      recordError();
      return false;
    }
    buf[i] = static_cast<uint8_t>(b);
  }

  out.ax      = static_cast<int16_t>((static_cast<uint16_t>(buf[0]) << 8) | buf[1]);
  out.ay      = static_cast<int16_t>((static_cast<uint16_t>(buf[2]) << 8) | buf[3]);
  out.az      = static_cast<int16_t>((static_cast<uint16_t>(buf[4]) << 8) | buf[5]);
  out.tempRaw = static_cast<int16_t>((static_cast<uint16_t>(buf[6]) << 8) | buf[7]);
  out.gx      = static_cast<int16_t>((static_cast<uint16_t>(buf[8]) << 8) | buf[9]);
  out.gy      = static_cast<int16_t>((static_cast<uint16_t>(buf[10]) << 8) | buf[11]);
  out.gz      = static_cast<int16_t>((static_cast<uint16_t>(buf[12]) << 8) | buf[13]);

  // In LP accel cycle mode, gyros are in standby and their output registers hold stale data.
  if (lowPowerCycle_) {
    out.gx = 0;
    out.gy = 0;
    out.gz = 0;
  }

  consecutiveErrors_ = 0;
  healthy_ = true;
  return true;
}

bool Mpu6050Driver::probeAddress(uint8_t addr, uint8_t& outWhoAmI) {
  outWhoAmI = 0;
  wire_->beginTransmission(addr);
  if (wire_->endTransmission(true) != 0) {
    return false;
  }
  uint8_t id = 0;
  if (!readReg(addr, REG_WHO_AM_I, id)) {
    return false;
  }
  outWhoAmI = id;
  return isAcceptedWhoAmI(id);
}

bool Mpu6050Driver::writeReg(uint8_t reg, uint8_t val) {
  if (wire_ == nullptr || i2cAddr_ == 0) {
    return false;
  }
  wire_->beginTransmission(i2cAddr_);
  wire_->write(reg);
  wire_->write(val);
  if (wire_->endTransmission(true) != 0) {
    recordError();
    return false;
  }
  return true;
}

bool Mpu6050Driver::readReg(uint8_t addr, uint8_t reg, uint8_t& outVal) {
  if (wire_ == nullptr || addr == 0) {
    return false;
  }
  wire_->beginTransmission(addr);
  wire_->write(reg);
  if (wire_->endTransmission(false) != 0) {
    return false;
  }
  if (wire_->requestFrom(addr, static_cast<uint8_t>(1)) != 1) {
    while (wire_->available() > 0) {
      (void)wire_->read();
    }
    return false;
  }
  const int b = wire_->read();
  if (b < 0) {
    return false;
  }
  outVal = static_cast<uint8_t>(b);
  return true;
}

void Mpu6050Driver::recordError() {
  if (consecutiveErrors_ < 255) {
    ++consecutiveErrors_;
  }
  if (consecutiveErrors_ >= MAX_CONSECUTIVE_ERRORS) {
    healthy_ = false;
  }
}
