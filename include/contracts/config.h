#pragma once
#include <stdint.h>

// ===== Contract Version =====
#define CONTRACT_VERSION_MAJOR 1
#define CONTRACT_VERSION_MINOR 0
#define CONTRACT_VERSION_PATCH 1

// ===== Confirmed Display Config (1.3" SH1106 I2C) =====
#define DISPLAY_W              128
#define DISPLAY_H              64
#define DISPLAY_COLOR_DEPTH    1       // 1-bpp monochrome
#define DISPLAY_IFACE_I2C      1
#define DISPLAY_IFACE_SPI      0
#define DISPLAY_DRIVER_SH1106  1
#define OLED_I2C_ADDR          0x3C
#define OLED_I2C_ADDR_ALT      0x3D
#define OLED_COL_OFFSET        2       // SH1106 132x64 RAM centered on 128x64 glass
#define OLED_FB_BYTES          ((DISPLAY_W * DISPLAY_H) / 8)

// ===== Confirmed Pin Map (ESP32-C3 Super Mini 16-pin Black) =====
#define PIN_VBAT_ADC           0       // ADC1_CH0 (1:1 divider + 100nF, <=2.10V @ 4.2V)
#define PIN_TOUCH_L            1       // RTC wake, TTP223 Active-HIGH
#define PIN_TOUCH_R            3       // RTC wake, TTP223 Active-HIGH
#define PIN_MPU_INT            4       // RTC wake, MPU6050 INT Active-HIGH
#define PIN_I2C_SDA            6       // Shared I2C SDA
#define PIN_I2C_SCL            7       // Shared I2C SCL
#define PIN_BUZZER             -1      // Disabled in v1 (future v2: GPIO10)

// ===== Bus Speeds & Sensor Addresses =====
#define I2C_FREQ_HZ            400000UL
#define I2C_FREQ_FALLBACK_HZ   100000UL
#define MPU6050_I2C_ADDR       0x68
#define MPU6050_I2C_ADDR_ALT   0x69

// ===== Frame & Timing Constants =====
#define TARGET_FPS_NORMAL      30
#define TARGET_FPS_SAVER       15
#define FRAME_BUDGET_US        33333UL
#define WATCHDOG_TIMEOUT_S     8

// ===== Battery & Power Tier Thresholds =====
#define VBAT_DIVIDER_RATIO     2.0f    // 220k / 220k (or 100k / 100k)
#define VBAT_MAX_MV            4200
#define VBAT_HIBERNATE_MV      3300
#define BAT_PCT_SAVER_ENTER    30
#define BAT_PCT_SAVER_EXIT     35
#define BAT_PCT_CRIT_ENTER     15
#define BAT_PCT_CRIT_EXIT      20
#define BAT_PCT_HIBERNATE      3
#define CRIT_PEEK_MS           4000UL  // 3-5s clock+battery peek in CRITICAL mode

// ===== Feature Flags (v1) =====
#define ENABLE_BUZZER          0
#define ENABLE_VIB_MOTOR       0
#define ENABLE_WS2812          0
#define ENABLE_IR              0
#define ENABLE_EXT_RTC         0
#define ENABLE_MQTT_HA         1       // Compile-time enabled, runtime off by default
#define ENABLE_BLE_HUB         1
#define ENABLE_ESPNOW          1
#define ENABLE_WEB_DASHBOARD   1
#define WIFI_MAX_TX_POWER_QDBM 34      // 8.5 dBm (34 * 0.25 dBm) Super Mini stability cap

// ===== Custom Display Images / Animations =====
#define MAX_CUSTOM_IMAGES      8
#define MAX_CUSTOM_NAME_LEN    24
