#pragma once

#include <stdint.h>
#include <Wire.h>
#include "contracts/config.h"

struct MpuRawSample {
  int16_t ax;
  int16_t ay;
  int16_t az;
  int16_t tempRaw;
  int16_t gx;
  int16_t gy;
  int16_t gz;
};

class Mpu6050Driver {
public:
  // Verified MPU-6050 register map (Rev 4.2)
  static constexpr uint8_t REG_SMPLRT_DIV   = 0x19;
  static constexpr uint8_t REG_CONFIG       = 0x1A;
  static constexpr uint8_t REG_GYRO_CONFIG  = 0x1B;
  static constexpr uint8_t REG_ACCEL_CONFIG = 0x1C;
  static constexpr uint8_t REG_MOT_THR      = 0x1F;
  static constexpr uint8_t REG_MOT_DUR      = 0x20;
  static constexpr uint8_t REG_INT_PIN_CFG  = 0x37;
  static constexpr uint8_t REG_INT_ENABLE   = 0x38;
  static constexpr uint8_t REG_INT_STATUS   = 0x3A;
  static constexpr uint8_t REG_ACCEL_XOUT_H = 0x3B;
  static constexpr uint8_t REG_USER_CTRL    = 0x6A;
  static constexpr uint8_t REG_PWR_MGMT_1   = 0x6B;
  static constexpr uint8_t REG_PWR_MGMT_2   = 0x6C;
  static constexpr uint8_t REG_WHO_AM_I     = 0x75;

  // Scale factors for AFS_SEL=1 (±4g) and FS_SEL=1 (±500 dps)
  static constexpr float ACCEL_LSB_PER_G   = 8192.0f;
  static constexpr float GYRO_LSB_PER_DPS  = 65.5f;
  static constexpr float TEMP_LSB_PER_C    = 340.0f;
  static constexpr float TEMP_OFFSET_C     = 36.53f;

  static constexpr uint8_t MAX_CONSECUTIVE_ERRORS = 5;

  Mpu6050Driver();

  // Probes 0x68 then 0x69 on shared TwoWire bus and initializes ±4g / ±500 dps / DLPF 44 Hz.
  bool begin(TwoWire* wire = &Wire);

  // Re-probes and re-initializes the sensor after a transient bus disconnect.
  bool tryRecover();

  // Non-blocking 14-byte burst read (accel + temp + gyro).
  bool readBurst(MpuRawSample& out);

  // Restores full 6-axis 50 Hz normal mode (±4g, ±500 dps, DLPF 44 Hz, gyros active).
  bool setNormalMode();

  // Enters low-power Accel-Only Cycle mode: PWR_MGMT_1 CYCLE=1, TEMP_DIS=1;
  // PWR_MGMT_2 LP_WAKE_CTRL=5 Hz + gyros in standby.
  bool setLowPowerCycleMode();

  // Configures Active-HIGH push-pull motion wake interrupt on PIN_MPU_INT (GPIO4)
  // and enters 5 Hz LP accel cycle mode.
  bool configureMotionWakeInterrupt(uint8_t thresholdMg, uint8_t durationMs);

  // Places MPU-6050 into lowest-power SLEEP mode (PWR_MGMT_1 = 0x40) for CRITICAL/HIBERNATE.
  bool sleepPowerOff();

  // Reads and clears INT_STATUS (0x3A). Returns 0 if unreadable.
  uint8_t readIntStatus();

  bool isHealthy() const { return healthy_; }
  bool isLowPowerCycle() const { return lowPowerCycle_; }
  bool isSleeping() const { return sleeping_; }
  uint8_t whoAmI() const { return whoAmI_; }
  uint8_t i2cAddr() const { return i2cAddr_; }
  uint8_t consecutiveErrors() const { return consecutiveErrors_; }

  static bool isAcceptedWhoAmI(uint8_t id);

private:
  bool probeAddress(uint8_t addr, uint8_t& outWhoAmI);
  bool writeReg(uint8_t reg, uint8_t val);
  bool readReg(uint8_t addr, uint8_t reg, uint8_t& outVal);
  void recordError();

  TwoWire* wire_;
  uint8_t i2cAddr_;
  uint8_t whoAmI_;
  uint8_t consecutiveErrors_;
  bool healthy_;
  bool lowPowerCycle_;
  bool sleeping_;
};
