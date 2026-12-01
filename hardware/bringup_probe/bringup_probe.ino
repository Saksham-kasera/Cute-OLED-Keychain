/*
 * ESP32-C3 Pocket Pet Keychain — Standalone Hardware Bring-Up Probe
 * =================================================================
 * Zero external library dependencies! Uses only built-in Arduino.h, Wire.h, Esp.h.
 * Compatible with Arduino IDE (ESP32 board package v2.0.17+) and PlatformIO.
 *
 * Pin & bus constants match include/contracts/config.h (Contract v1.0.0) verbatim:
 *   - OLED (1.3" SH1106 I2C, pinout VCC-GND-SCL-SDA): SDA=GPIO6, SCL=GPIO7, addr 0x3C
 *   - MPU6050 (GY-521):                              SDA=GPIO6, SCL=GPIO7, addr 0x68, INT=GPIO4
 *   - Touch Left  (TTP223, Active-HIGH):             GPIO1
 *   - Touch Right (TTP223, Active-HIGH):             GPIO3
 *   - Battery ADC (1:1 220k/220k + 100nF divider):   GPIO0 (ADC1_CH0, <= 2.10V @ 4.20V)
 *
 * Arduino IDE settings for ESP32-C3 Super Mini:
 *   - Board: "ESP32C3 Dev Module"
 *   - USB CDC On Boot: "Enabled" (required to see Serial Monitor over native USB)
 *   - Upload Speed: 921600 (or 460800 if flaky)
 *
 * Interactive Serial commands (115200 baud):
 *   'r' / 'R' : Re-run full probe (chip info, I2C scan, SH1106 test pattern, MPU WHO_AM_I)
 */

#include <Arduino.h>
#include <Wire.h>
#include <Esp.h>
#include <math.h>
#include <stdio.h>

// ===== Contract Constants (matches include/contracts/config.h v1.0.0) =====
#ifndef DISPLAY_W
#define DISPLAY_W              128
#endif
#ifndef DISPLAY_H
#define DISPLAY_H              64
#endif
#ifndef OLED_I2C_ADDR
#define OLED_I2C_ADDR          0x3C
#endif
#ifndef OLED_I2C_ADDR_ALT
#define OLED_I2C_ADDR_ALT      0x3D
#endif
#ifndef OLED_COL_OFFSET
#define OLED_COL_OFFSET        2       // SH1106 132x64 RAM centered on 128x64 glass
#endif

#ifndef PIN_VBAT_ADC
#define PIN_VBAT_ADC           0       // ADC1_CH0 (1:1 divider + 100nF)
#endif
#ifndef PIN_TOUCH_L
#define PIN_TOUCH_L            1       // RTC wake, TTP223 Active-HIGH
#endif
#ifndef PIN_TOUCH_R
#define PIN_TOUCH_R            3       // RTC wake, TTP223 Active-HIGH
#endif
#ifndef PIN_MPU_INT
#define PIN_MPU_INT            4       // RTC wake, MPU6050 INT Active-HIGH
#endif
#ifndef PIN_I2C_SDA
#define PIN_I2C_SDA            6       // Shared I2C SDA
#endif
#ifndef PIN_I2C_SCL
#define PIN_I2C_SCL            7       // Shared I2C SCL
#endif

#ifndef I2C_FREQ_HZ
#define I2C_FREQ_HZ            400000UL
#endif
#ifndef I2C_FREQ_FALLBACK_HZ
#define I2C_FREQ_FALLBACK_HZ   100000UL
#endif
#ifndef MPU6050_I2C_ADDR
#define MPU6050_I2C_ADDR       0x68
#endif
#ifndef MPU6050_I2C_ADDR_ALT
#define MPU6050_I2C_ADDR_ALT   0x69
#endif

#ifndef VBAT_DIVIDER_RATIO
#define VBAT_DIVIDER_RATIO     2.0f
#endif
#ifndef VBAT_MAX_MV
#define VBAT_MAX_MV            4200
#endif
#ifndef VBAT_HIBERNATE_MV
#define VBAT_HIBERNATE_MV      3300
#endif

// ===== Probe Tuning Constants =====
static constexpr uint32_t SERIAL_BAUD          = 115200UL;
static constexpr uint32_t USB_CDC_WAIT_MS      = 2500UL;
static constexpr uint32_t TELEMETRY_PERIOD_MS  = 500UL;
static constexpr uint16_t I2C_TIMEOUT_MS       = 50U;
static constexpr uint8_t  ADC_AVG_SAMPLES      = 16U;
static constexpr uint8_t  SH1106_CHUNK_BYTES   = 16U;

// ===== MPU6050 Registers =====
static constexpr uint8_t MPU_REG_CONFIG        = 0x1A;
static constexpr uint8_t MPU_REG_ACCEL_CONFIG  = 0x1C;
static constexpr uint8_t MPU_REG_MOT_THR       = 0x1F;
static constexpr uint8_t MPU_REG_MOT_DUR       = 0x20;
static constexpr uint8_t MPU_REG_INT_PIN_CFG   = 0x37;
static constexpr uint8_t MPU_REG_INT_ENABLE    = 0x38;
static constexpr uint8_t MPU_REG_INT_STATUS    = 0x3A;
static constexpr uint8_t MPU_REG_ACCEL_XOUT_H  = 0x3B;
static constexpr uint8_t MPU_REG_PWR_MGMT_1    = 0x6B;
static constexpr uint8_t MPU_REG_WHO_AM_I      = 0x75;
static constexpr float   MPU_ACCEL_LSB_PER_G   = 16384.0f; // +/-2g range

// ===== Runtime Probe State =====
static uint8_t  g_oledAddr          = 0;
static uint8_t  g_mpuAddr           = 0;
static uint32_t g_activeI2cHz       = I2C_FREQ_HZ;
static bool     g_oledOk            = false;
static bool     g_mpuOk             = false;
static uint8_t  g_mpuWhoAmI         = 0x00;

static uint32_t g_lastTelemetryMs   = 0;
static bool     g_touchLLatched     = false;
static bool     g_touchRLatched     = false;
static bool     g_mpuIntLatched     = false;

// ===== Low-Level I2C Helpers =====
static bool i2cProbeAddr(uint8_t addr) {
    Wire.beginTransmission(addr);
    return (Wire.endTransmission() == 0);
}

static bool i2cWriteReg(uint8_t addr, uint8_t reg, uint8_t val) {
    Wire.beginTransmission(addr);
    Wire.write(reg);
    Wire.write(val);
    return (Wire.endTransmission() == 0);
}

static bool i2cReadRegs(uint8_t addr, uint8_t startReg, uint8_t* outBuf, size_t len) {
    Wire.beginTransmission(addr);
    Wire.write(startReg);
    if (Wire.endTransmission(false) != 0) {
        return false;
    }
    const size_t got = Wire.requestFrom((uint8_t)addr, (uint8_t)len);
    if (got != len) {
        while (Wire.available() > 0) {
            (void)Wire.read();
        }
        return false;
    }
    for (size_t i = 0; i < len; ++i) {
        outBuf[i] = (uint8_t)Wire.read();
    }
    return true;
}

// ===== Chip & Memory Diagnostics =====
static const char* flashModeToStr(FlashMode_t mode) {
    switch (mode) {
        case FM_QIO:  return "QIO";
        case FM_QOUT: return "QOUT";
        case FM_DIO:  return "DIO";
        case FM_DOUT: return "DOUT";
        case FM_FAST_READ: return "FAST_READ";
        case FM_SLOW_READ: return "SLOW_READ";
        default:      return "UNKNOWN";
    }
}

static void printChipDiagnostics() {
    char buf[160];
    const uint64_t efuseMac = ESP.getEfuseMac();
    const uint32_t flashBytes = ESP.getFlashChipSize();
    const uint32_t flashMB = flashBytes / (1024UL * 1024UL);

    Serial.println();
    Serial.println(F("============================================================"));
    Serial.println(F("  ESP32-C3 Pocket Pet Keychain — Bring-Up Diagnostic Probe  "));
    Serial.println(F("============================================================"));

    snprintf(buf, sizeof(buf), "Chip Model   : %s (rev %u, %u core%s)",
             ESP.getChipModel(),
             (unsigned)ESP.getChipRevision(),
             (unsigned)ESP.getChipCores(),
             (ESP.getChipCores() == 1 ? "" : "s"));
    Serial.println(buf);

    snprintf(buf, sizeof(buf), "CPU Freq     : %lu MHz", (unsigned long)ESP.getCpuFreqMHz());
    Serial.println(buf);

    snprintf(buf, sizeof(buf), "Flash Size   : %lu bytes (%lu MB) | %lu MHz | Mode: %s",
             (unsigned long)flashBytes,
             (unsigned long)flashMB,
             (unsigned long)(ESP.getFlashChipSpeed() / 1000000UL),
             flashModeToStr(ESP.getFlashChipMode()));
    Serial.println(buf);

    if (flashBytes < (4UL * 1024UL * 1024UL)) {
        Serial.println(F("  [WARN] Flash < 4 MB! Production firmware expects 4 MB flash."));
    }

    snprintf(buf, sizeof(buf), "Heap Free    : %lu bytes (Total: %lu bytes)",
             (unsigned long)ESP.getFreeHeap(),
             (unsigned long)ESP.getHeapSize());
    Serial.println(buf);

    snprintf(buf, sizeof(buf), "Base MAC     : %02X:%02X:%02X:%02X:%02X:%02X",
             (unsigned)((efuseMac >> 0) & 0xFFU),
             (unsigned)((efuseMac >> 8) & 0xFFU),
             (unsigned)((efuseMac >> 16) & 0xFFU),
             (unsigned)((efuseMac >> 24) & 0xFFU),
             (unsigned)((efuseMac >> 32) & 0xFFU),
             (unsigned)((efuseMac >> 40) & 0xFFU));
    Serial.println(buf);

    snprintf(buf, sizeof(buf), "Pin Map      : SDA=GPIO%d SCL=GPIO%d TOUCH_L=GPIO%d TOUCH_R=GPIO%d MPU_INT=GPIO%d VBAT=GPIO%d",
             PIN_I2C_SDA, PIN_I2C_SCL, PIN_TOUCH_L, PIN_TOUCH_R, PIN_MPU_INT, PIN_VBAT_ADC);
    Serial.println(buf);
}

// ===== I2C Scanner (400 kHz with 100 kHz Fallback) =====
static uint8_t scanI2cBusAt(uint32_t freqHz) {
    char buf[128];
    Wire.setClock(freqHz);
    g_activeI2cHz = freqHz;
    g_oledAddr = 0;
    g_mpuAddr = 0;

    snprintf(buf, sizeof(buf), "\n[I2C] Scanning SDA=GPIO%d, SCL=GPIO%d at %lu kHz...",
             PIN_I2C_SDA, PIN_I2C_SCL, (unsigned long)(freqHz / 1000UL));
    Serial.println(buf);

    uint8_t foundCount = 0;
    for (uint8_t addr = 0x08; addr <= 0x77; ++addr) {
        if (i2cProbeAddr(addr)) {
            ++foundCount;
            const char* tag = "Unknown device";
            if (addr == OLED_I2C_ADDR || addr == OLED_I2C_ADDR_ALT) {
                if (g_oledAddr == 0) {
                    g_oledAddr = addr;
                }
                tag = (addr == OLED_I2C_ADDR) ? "SH1106 OLED (expected 0x3C)" : "SH1106 OLED (alt 0x3D)";
            } else if (addr == MPU6050_I2C_ADDR || addr == MPU6050_I2C_ADDR_ALT) {
                if (g_mpuAddr == 0) {
                    g_mpuAddr = addr;
                }
                tag = (addr == MPU6050_I2C_ADDR) ? "MPU6050 IMU (expected 0x68)" : "MPU6050 IMU (alt 0x69)";
            }
            snprintf(buf, sizeof(buf), "  -> Found 0x%02X : %s", (unsigned)addr, tag);
            Serial.println(buf);
        }
    }

    if (foundCount == 0) {
        Serial.println(F("  -> No I2C devices responded."));
    }
    return foundCount;
}

static void runI2cScanWithFallback() {
    uint8_t count400 = scanI2cBusAt(I2C_FREQ_HZ);
    const bool bothFound = (g_oledAddr != 0) && (g_mpuAddr != 0);

    if (!bothFound) {
        Serial.println(F("[I2C] Not all expected devices found at 400 kHz — retrying at 100 kHz fallback..."));
        const uint8_t count100 = scanI2cBusAt(I2C_FREQ_FALLBACK_HZ);
        if (count100 > count400) {
            Serial.println(F("[I2C] Fallback 100 kHz discovered more devices (check pull-ups / wire length)."));
        } else if (count100 == 0) {
            Serial.println(F("[I2C] Still 0 devices at 100 kHz. Check VCC/GND/SCL/SDA wiring & 3V3 rail!"));
        }
    }

    Serial.print(F("[I2C] Summary: OLED="));
    if (g_oledAddr != 0) {
        Serial.printf("0x%02X", (unsigned)g_oledAddr);
    } else {
        Serial.print(F("MISSING"));
    }
    Serial.print(F(" | MPU6050="));
    if (g_mpuAddr != 0) {
        Serial.printf("0x%02X", (unsigned)g_mpuAddr);
    } else {
        Serial.print(F("MISSING"));
    }
    Serial.printf(" | Active Clock=%lu kHz\n", (unsigned long)(g_activeI2cHz / 1000UL));
}

// ===== Raw SH1106 I2C Driver (Zero External Libraries) =====
static bool sh1106SendCmd(uint8_t addr, uint8_t cmd) {
    Wire.beginTransmission(addr);
    Wire.write((uint8_t)0x00); // Control byte: Co=0, D/C#=0 (command)
    Wire.write(cmd);
    return (Wire.endTransmission() == 0);
}

static bool sh1106SendCmd2(uint8_t addr, uint8_t cmd, uint8_t arg) {
    Wire.beginTransmission(addr);
    Wire.write((uint8_t)0x00);
    Wire.write(cmd);
    Wire.write(arg);
    return (Wire.endTransmission() == 0);
}

static bool sh1106TestPatternPixel(int x, int y) {
    // 1 px crisp outer border along exact display bounds (verifies OLED_COL_OFFSET=2)
    if (x == 0 || x == (DISPLAY_W - 1) || y == 0 || y == (DISPLAY_H - 1)) {
        return true;
    }
    // 2 px blank margin inside outer border so border is unmistakable
    if (x <= 2 || x >= (DISPLAY_W - 3) || y <= 2 || y >= (DISPLAY_H - 3)) {
        return false;
    }
    // Inner 1 px box around the checkerboard field
    if (x == 3 || x == (DISPLAY_W - 4) || y == 3 || y == (DISPLAY_H - 4)) {
        return true;
    }
    // Top-left solid 6x6 orientation anchor (proves segment remap + COM scan direction)
    if (x >= 6 && x < 12 && y >= 6 && y < 12) {
        return true;
    }
    // 8x8 checkerboard across remaining interior
    const int cx = (x - 4) / 8;
    const int cy = (y - 4) / 8;
    return (((cx + cy) & 1) == 0);
}

static bool sh1106InitAndDrawTestPattern(uint8_t addr) {
    if (addr == 0) {
        return false;
    }

    const uint8_t pages = (uint8_t)(DISPLAY_H / 8);

    // SH1106 hardware init sequence
    bool ok = true;
    ok &= sh1106SendCmd(addr, 0xAE);                          // Display OFF
    ok &= sh1106SendCmd2(addr, 0xD5, 0x80);                   // Clock divide / osc freq
    ok &= sh1106SendCmd2(addr, 0xA8, (uint8_t)(DISPLAY_H - 1)); // Multiplex ratio
    ok &= sh1106SendCmd2(addr, 0xD3, 0x00);                   // Display offset = 0
    ok &= sh1106SendCmd(addr, 0x40);                          // Display start line = 0
    ok &= sh1106SendCmd2(addr, 0xAD, 0x8B);                   // SH1106 internal DC-DC ON
    ok &= sh1106SendCmd(addr, 0x32);                          // Pump voltage = 8.0V
    ok &= sh1106SendCmd(addr, 0xA1);                          // Segment remap (normal)
    ok &= sh1106SendCmd(addr, 0xC8);                          // COM scan dir (remapped)
    ok &= sh1106SendCmd2(addr, 0xDA, 0x12);                   // COM pins hardware config
    ok &= sh1106SendCmd2(addr, 0x81, 0x80);                   // Contrast mid-high
    ok &= sh1106SendCmd2(addr, 0xD9, 0x22);                   // Pre-charge period
    ok &= sh1106SendCmd2(addr, 0xDB, 0x35);                   // VCOMH deselect level
    ok &= sh1106SendCmd(addr, 0xA4);                          // Resume to RAM content
    ok &= sh1106SendCmd(addr, 0xA6);                          // Normal (non-inverted) display

    if (!ok) {
        Serial.println(F("[OLED] SH1106 init command failed on I2C."));
        return false;
    }

    // Stream border + checkerboard test pattern page by page (chunked for Wire buffer safety)
    for (uint8_t page = 0; page < pages; ++page) {
        const uint8_t colStart = (uint8_t)OLED_COL_OFFSET;
        ok &= sh1106SendCmd(addr, (uint8_t)(0xB0U | page));
        ok &= sh1106SendCmd(addr, (uint8_t)(0x00U | (colStart & 0x0FU)));
        ok &= sh1106SendCmd(addr, (uint8_t)(0x10U | ((colStart >> 4) & 0x0FU)));
        if (!ok) {
            Serial.println(F("[OLED] SH1106 page address write failed."));
            return false;
        }

        for (int x0 = 0; x0 < DISPLAY_W; x0 += SH1106_CHUNK_BYTES) {
            const int chunkLen = ((x0 + SH1106_CHUNK_BYTES) <= DISPLAY_W)
                                     ? SH1106_CHUNK_BYTES
                                     : (DISPLAY_W - x0);
            Wire.beginTransmission(addr);
            Wire.write((uint8_t)0x40); // Control byte: Co=0, D/C#=1 (GDDRAM data)
            for (int dx = 0; dx < chunkLen; ++dx) {
                const int x = x0 + dx;
                uint8_t colByte = 0;
                for (uint8_t bit = 0; bit < 8; ++bit) {
                    const int y = (int)(page * 8U) + (int)bit;
                    if (sh1106TestPatternPixel(x, y)) {
                        colByte |= (uint8_t)(1U << bit);
                    }
                }
                Wire.write(colByte);
            }
            if (Wire.endTransmission() != 0) {
                Serial.println(F("[OLED] SH1106 GDDRAM write failed."));
                return false;
            }
        }
    }

    ok &= sh1106SendCmd(addr, 0xAF); // Display ON
    if (ok) {
        Serial.printf("[OLED] SH1106 at 0x%02X initialized (%dx%d, col_offset=%d). Verify crisp outer border + checkerboard!\n",
                      (unsigned)addr, DISPLAY_W, DISPLAY_H, OLED_COL_OFFSET);
    }
    return ok;
}

// ===== Raw MPU6050 Driver (Clone-Tolerant) =====
static bool mpuInit(uint8_t addr) {
    if (addr == 0) {
        return false;
    }

    uint8_t who = 0;
    if (!i2cReadRegs(addr, MPU_REG_WHO_AM_I, &who, 1)) {
        Serial.println(F("[MPU] Failed to read WHO_AM_I (0x75)."));
        return false;
    }
    g_mpuWhoAmI = who;

    const char* variantNote = "Clone/compatible variant (accepted)";
    if (who == 0x68) {
        variantNote = "Authentic MPU6050 (0x68)";
    } else if (who == 0x70 || who == 0x71 || who == 0x72 || who == 0x98 || who == 0x34) {
        variantNote = "Known MPU6050 clone/MPU6500-class ID (accepted)";
    } else if (who == 0x00 || who == 0xFF) {
        variantNote = "SUSPECT (0x00/0xFF — check bus/power!)";
    }
    Serial.printf("[MPU] Address 0x%02X | WHO_AM_I (0x75) = 0x%02X -> %s\n",
                  (unsigned)addr, (unsigned)who, variantNote);

    // Wake from sleep & select +/-2g accel + 5 Hz HPF for motion detect
    bool ok = true;
    ok &= i2cWriteReg(addr, MPU_REG_PWR_MGMT_1, 0x00);   // Clear SLEEP bit
    ok &= i2cWriteReg(addr, MPU_REG_CONFIG, 0x03);       // ~44 Hz DLPF
    ok &= i2cWriteReg(addr, MPU_REG_ACCEL_CONFIG, 0x01); // +/-2g + 5 Hz motion HPF
    ok &= i2cWriteReg(addr, MPU_REG_MOT_THR, 16);        // Gentle shake threshold
    ok &= i2cWriteReg(addr, MPU_REG_MOT_DUR, 2);         // 2 ms duration
    ok &= i2cWriteReg(addr, MPU_REG_INT_PIN_CFG, 0x20);  // Active-HIGH, push-pull, latched until INT_STATUS read
    ok &= i2cWriteReg(addr, MPU_REG_INT_ENABLE, 0x40);   // Enable MOT_EN (bit 6)

    // Clear any stale interrupt latch
    uint8_t intStatus = 0;
    (void)i2cReadRegs(addr, MPU_REG_INT_STATUS, &intStatus, 1);

    if (!ok) {
        Serial.println(F("[MPU] Warning: one or more config register writes failed."));
        return false;
    }
    Serial.println(F("[MPU] Awake (+/-2g). Tilt board to check X/Y/Z (~1.00g total); shake to test MPU_INT (GPIO4)."));
    return true;
}

static bool mpuReadAccelG(uint8_t addr, float& gx, float& gy, float& gz) {
    uint8_t raw[6];
    if (!i2cReadRegs(addr, MPU_REG_ACCEL_XOUT_H, raw, sizeof(raw))) {
        return false;
    }
    const int16_t ax = (int16_t)(((uint16_t)raw[0] << 8) | raw[1]);
    const int16_t ay = (int16_t)(((uint16_t)raw[2] << 8) | raw[3]);
    const int16_t az = (int16_t)(((uint16_t)raw[4] << 8) | raw[5]);
    gx = (float)ax / MPU_ACCEL_LSB_PER_G;
    gy = (float)ay / MPU_ACCEL_LSB_PER_G;
    gz = (float)az / MPU_ACCEL_LSB_PER_G;
    return true;
}

// ===== Calibrated Battery ADC Reading =====
static uint32_t readVbatAdcMvAvg() {
    uint32_t sumMv = 0;
    for (uint8_t i = 0; i < ADC_AVG_SAMPLES; ++i) {
        sumMv += (uint32_t)analogReadMilliVolts(PIN_VBAT_ADC);
    }
    return sumMv / ADC_AVG_SAMPLES;
}

// ===== Full Bring-Up Sequence =====
static void runFullBringupProbe() {
    printChipDiagnostics();
    runI2cScanWithFallback();

    g_oledOk = sh1106InitAndDrawTestPattern(g_oledAddr);
    g_mpuOk  = mpuInit(g_mpuAddr);

    Serial.println(F("\n------------------------------------------------------------"));
    Serial.println(F("Live 500 ms telemetry started. Send 'r' to re-run full probe."));
    Serial.println(F("Columns: TOUCH_L | TOUCH_R | MPU_INT | ADC_mV -> VBAT_mV | Accel (g)"));
    Serial.println(F("------------------------------------------------------------"));

    g_touchLLatched = false;
    g_touchRLatched = false;
    g_mpuIntLatched = false;
    g_lastTelemetryMs = millis();
}

void setup() {
    Serial.begin(SERIAL_BAUD);

    // Wait briefly (non-blocking bounded) for native USB-CDC Serial Monitor enumeration
    const uint32_t startMs = millis();
    while (!Serial && ((uint32_t)(millis() - startMs) < USB_CDC_WAIT_MS)) {
        yield();
    }

    // Configure GPIO inputs (external active-HIGH push-pull sources; no internal pull-ups)
    pinMode(PIN_TOUCH_L, INPUT);
    pinMode(PIN_TOUCH_R, INPUT);
    pinMode(PIN_MPU_INT, INPUT);

    // Configure ADC1_CH0 (GPIO0) with 11 dB attenuation (covers up to ~2.5V, divider max 2.10V @ 4.20V)
    analogReadResolution(12);
    analogSetPinAttenuation(PIN_VBAT_ADC, ADC_11db);

    // Initialize I2C with bus timeout so a wiring fault cannot hang the probe
    Wire.begin(PIN_I2C_SDA, PIN_I2C_SCL);
    Wire.setTimeOut(I2C_TIMEOUT_MS);

    runFullBringupProbe();
}

void loop() {
    // Handle on-demand re-probe command over Serial
    while (Serial.available() > 0) {
        const int ch = Serial.read();
        if (ch == 'r' || ch == 'R') {
            runFullBringupProbe();
        }
    }

    // Fast edge latch so brief taps or motion IRQ pulses between 500 ms prints are never missed
    if (digitalRead(PIN_TOUCH_L) == HIGH) {
        g_touchLLatched = true;
    }
    if (digitalRead(PIN_TOUCH_R) == HIGH) {
        g_touchRLatched = true;
    }
    if (digitalRead(PIN_MPU_INT) == HIGH) {
        g_mpuIntLatched = true;
    }

    const uint32_t nowMs = millis();
    if ((uint32_t)(nowMs - g_lastTelemetryMs) < TELEMETRY_PERIOD_MS) {
        return;
    }
    g_lastTelemetryMs = nowMs;

    const int tlNow = digitalRead(PIN_TOUCH_L);
    const int trNow = digitalRead(PIN_TOUCH_R);
    const int miNow = digitalRead(PIN_MPU_INT);

    const bool tlSeen = (tlNow == HIGH) || g_touchLLatched;
    const bool trSeen = (trNow == HIGH) || g_touchRLatched;
    const bool miSeen = (miNow == HIGH) || g_mpuIntLatched;

    g_touchLLatched = false;
    g_touchRLatched = false;
    g_mpuIntLatched = false;

    // Clear latched MPU6050 interrupt register if MPU_INT triggered
    if (g_mpuOk && miSeen) {
        uint8_t dummyStatus = 0;
        (void)i2cReadRegs(g_mpuAddr, MPU_REG_INT_STATUS, &dummyStatus, 1);
    }

    // Read calibrated ADC on GPIO0 and compute estimated VBAT
    const uint32_t adcMv  = readVbatAdcMvAvg();
    const uint32_t vbatMv = (uint32_t)((float)adcMv * VBAT_DIVIDER_RATIO + 0.5f);

    const char* vbatTag = "";
    if (adcMv > 2150UL) {
        vbatTag = " [WARN:ADC>2.15V!]";
    } else if (adcMv < 100UL) {
        vbatTag = " [DIV_OPEN]";
    } else if (vbatMv < (uint32_t)VBAT_HIBERNATE_MV) {
        vbatTag = " [LOW_BATT]";
    } else if (vbatMv > (uint32_t)(VBAT_MAX_MV + 100)) {
        vbatTag = " [OVER_4.3V]";
    }

    char line[220];
    if (g_mpuOk) {
        float gx = 0.0f, gy = 0.0f, gz = 0.0f;
        if (mpuReadAccelG(g_mpuAddr, gx, gy, gz)) {
            const float mag = sqrtf(gx * gx + gy * gy + gz * gz);
            snprintf(line, sizeof(line),
                     "[%7lu ms] TL=%d(%c) TR=%d(%c) INT=%d(%c) | ADC=%4lu mV -> VBAT=%4lu mV%s | ACC X=%+5.2fg Y=%+5.2fg Z=%+5.2fg (|a|=%.2fg)",
                     (unsigned long)nowMs,
                     tlNow, tlSeen ? '*' : '.',
                     trNow, trSeen ? '*' : '.',
                     miNow, miSeen ? '*' : '.',
                     (unsigned long)adcMv,
                     (unsigned long)vbatMv,
                     vbatTag,
                     gx, gy, gz, mag);
        } else {
            snprintf(line, sizeof(line),
                     "[%7lu ms] TL=%d(%c) TR=%d(%c) INT=%d(%c) | ADC=%4lu mV -> VBAT=%4lu mV%s | ACC=I2C_READ_ERR",
                     (unsigned long)nowMs,
                     tlNow, tlSeen ? '*' : '.',
                     trNow, trSeen ? '*' : '.',
                     miNow, miSeen ? '*' : '.',
                     (unsigned long)adcMv,
                     (unsigned long)vbatMv,
                     vbatTag);
        }
    } else {
        snprintf(line, sizeof(line),
                 "[%7lu ms] TL=%d(%c) TR=%d(%c) INT=%d(%c) | ADC=%4lu mV -> VBAT=%4lu mV%s | MPU=NOT_FOUND",
                 (unsigned long)nowMs,
                 tlNow, tlSeen ? '*' : '.',
                 trNow, trSeen ? '*' : '.',
                 miNow, miSeen ? '*' : '.',
                 (unsigned long)adcMv,
                 (unsigned long)vbatMv,
                 vbatTag);
    }
    Serial.println(line);
}
