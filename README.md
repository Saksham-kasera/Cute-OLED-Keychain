<div align="center">

# 🐾 Cute OLED Keychain — **v2 Edition (`MochiPet`)**

### *A pocket-sized, motion-aware, 16-game Tamagotchi-meets-smart-keychain powered by ESP32-C3, a 1.3" SH1106 OLED, an MPU6050 6-axis IMU, and dual capacitive touch pads.*

[![Edition](https://img.shields.io/badge/Edition-v2.0%20MochiPet-38f2d0?style=for-the-badge)](https://github.com/Saksham-kasera/Cute-OLED-Keychain)
[![MCU](https://img.shields.io/badge/MCU-ESP32--C3%20Super%20Mini-000000?style=for-the-badge&logo=espressif)](https://www.espressif.com/)
[![Display](https://img.shields.io/badge/OLED-1.3%22%20SH1106%20128%C3%9764-0ea5e9?style=for-the-badge)](#confirmed-hardware--pinout)
[![Games](https://img.shields.io/badge/Arcade-16%20Mini--Games%20(3%20are%202P)-f59e0b?style=for-the-badge)](#-16-built-in-mini-games-game_hub)
[![PlatformIO](https://img.shields.io/badge/PlatformIO-espressif32%206.9.0-ff7f00?style=for-the-badge&logo=platformio)](platformio.ini)
[![Contract](https://img.shields.io/badge/Contract-v1.0.1-22c55e?style=for-the-badge)](include/contracts/config.h)
[![License](https://img.shields.io/badge/License-MIT-a855f7?style=for-the-badge)](#license)

[What's New in v2](#-whats-new-in-v2-edition) •
[Architecture](#-system-architecture) •
[16 Games](#-16-built-in-mini-games-game_hub) •
[Web Studio](#-on-device-web-control-center--pixel-studio) •
[Gestures](#-2-touch-gesture-cheat-sheet) •
[Hardware & Safety](#-confirmed-hardware--pinout) •
[Quick Start](#-quick-start-flashing-guide) •
[Docs](#-documentation-index)

</div>

---

> **Looking for v1?** The original single-file 6-game retro arcade prototype + HTML5 Web Simulator is preserved untouched on the **[`v1` branch](https://github.com/Saksham-kasera/Cute-OLED-Keychain/tree/v1)** (tag `v1.0.0`) and archived locally in [`legacy/esp32_oled_demo.ino`](legacy/esp32_oled_demo.ino).

---

## 🚀 What's New in v2 Edition

**v2** is a ground-up modular **PlatformIO + C++17** firmware, hardware, web UI, and 3D-printable enclosure platform built around frozen contracts (`v1.0.1`) and a strict single-radio scheduler:

| Capability | v1 Retro Console (`v1` branch) | v2 Edition — **MochiPet** (`main`) |
|---|---|---|
| **Architecture** | Single 4,011-line `.ino` sketch | Modular 13-scene PlatformIO codebase under frozen [`include/contracts/`](include/contracts/config.h) |
| **Living Pet** | Static home robot face | **20 expressions**, cubic tweening, eye gravity tracking, **5 species**, **6 hats**, needs/coins/XP & particle butterfly |
| **Arcade Games** | 6 single-player games | **16 games** (`g00`–`g15`) with NVS high scores, coin payouts & **3 wireless 2-player ESP-NOW games** |
| **Motion Intelligence** | None | **MPU6050 6-axis IMU**: 14 motion gestures, auto-180° screen flip, step counter, spirit level, dice, 8-ball & wake-on-motion |
| **Touch Input** | 2 mechanical buttons + 1 touch pad | **2× TTP223 capacitive pads** recognizing **10 gestures** (tap, double-tap, long-press, chord, swipes, 2s pocket lock) |
| **Smartphone Link** | None | **NimBLE HID Media Remote** + **Android GATT Priority Alerts** (`Call > WhatsApp VIP > Email > App`) + `ntfy.sh` & 2-way Telegram |
| **Clock & Widgets** | None | Digital/Analog/Pet clocks, world clocks, alarm, **keyless Open-Meteo weather/AQI/sun/moon**, Pomodoro, stopwatch, streaks, step chart |
| **Web Customization** | Browser simulator only | **Offline on-device Web Control Center** (`MochiPet-Dash`) with **128×64 Pixel Studio**, image converter, **WhatsApp VIP editor**, & OTA |
| **Power & Enclosure** | USB-powered bench demo | 4-tier battery state machine (`NORMAL`/`SAVER`/`CRITICAL`/`HIBERNATE`), RTC drift learning, & **parametric OpenSCAD keychain shell** |

---

## 📊 Verified PlatformIO Build & Hardware Status

Compiled with PlatformIO (`espressif32 @ 6.9.0`, `esp32-c3-devkitm-1`, `-std=gnu++17 -Os`, [`partitions_4mb.csv`](partitions_4mb.csv)) and flashed over `COM3` onto an **ESP32-C3 Super Mini (`rev v0.4`, `4 MB Flash`)**:

| Resource / Artifact | Verified Measurement | Partition / Budget | Utilization & Headroom |
|---|---:|---:|---|
| **Firmware Flash (`app0` @ `0x010000`)** | **`1,538,842 B`** (`1,502.8 KB`) | `1,769,472 B` (`1,728 KB`) | **87.0%** (~225 KB free; dual-OTA `app1` @ `0x1C0000`) |
| **Static RAM (`.data` + `.bss`)** | **`61,148 B`** (`59.7 KB`) | `327,680 B` (`320 KB`) | **18.7%** (~260 KB dynamic heap before radio stack) |
| **LittleFS Web Control Center (`0x370000`)** | **`70,156 B`** (`/www/index.html`) | `589,824 B` (`576 KB`) | **~11.9%** (~500 KB free for custom `128×64` animations) |
| **Target Display Renderer** | Custom direct-`Wire` `RendererSH1106` | `128×64` 1-bpp (`OLED_COL_OFFSET = 2`) | Dirty-page `400 kHz` I2C flush (`100 kHz` auto-fallback) |
| **Hardware Bench Status** | Build & `4 MB` flash write verified on `COM3` | Physical bench gates | Battery runtime, current draw, LDO dropout & case mm `[UNVERIFIED — verify on hardware]` |

---

## 🧠 System Architecture

```mermaid
flowchart LR
    subgraph HW["Hardware Layer (ESP32-C3 Super Mini)"]
        T["2× TTP223 Touch (GPIO1 / GPIO3)"]
        M["MPU6050 IMU (I2C 0x68 + INT GPIO4)"]
        O["1.3&quot; SH1106 OLED (I2C 0x3C SDA=6 SCL=7)"]
        B["VBAT 1:1 Divider (GPIO0 ADC1_CH0)"]
    end

    subgraph CORE["Core & Services (Contract v1.0.1)"]
        EB["EventBus (32-slot zero-heap ring)"]
        RM["Radio Mutex (WIFI_BURST | DASHBOARD_AP | BLE | ESPNOW)"]
        ST["StorageNvs (Wear-leveled NVS + LittleFS)"]
        PM["PowerManager + RtcTimekeeper (drift_ppm)"]
        RN["RendererSH1106 (Dirty-page 30 FPS)"]
    end

    subgraph APPS["13 Scenes & Control Center"]
        PET["Pet Home (20 expr / 5 species / 6 hats)"]
        GAM["Game Hub (16 Games + 3 ESP-NOW 2P)"]
        WID["Clock / Open-Meteo Weather / Utilities / Motion Tools"]
        SOC["Music Remote (BLE HID) & Android Priority Inbox"]
        WEB["Web Dashboard & 128×64 Pixel Studio (http://192.168.4.1)"]
    end

    T & M --> EB
    B --> PM --> EB
    EB --> PET & GAM & WID & SOC
    ST <--> PET & GAM & WEB
    RM --> SOC & WEB
    PET & GAM & WID & SOC --> RN --> O
```

---

## ✨ Feature Breakdown

### 1. 🐣 Living Pocket Pet (`PET_HOME`)
- **Iconic Full-Screen v1-Style Face:** Frameless glowing anime eyes (`24×26`-proportioned sockets on `128×64` with gliding `10×12` dark irises, specular glints, 360° curious iris rolls, `///` blush slashes, and bold curved/filled smiles) — keeping **all 20 v2 expressions**, cubic tweening, natural blinking, and gravity-following irises:
  `NEUTRAL`, `HAPPY`, `EXCITED`, `LOVE`, `WINK`, `BLUSH`, `SLEEPY`, `ASLEEP`, `YAWN`, `DIZZY`, `PANIC`, `ANGRY`, `SAD`, `HUNGRY`, `CURIOUS`, `MUSIC_DANCE`, `FOCUS`, `PROUD`, `SICK_LOW_BAT`, `NOTIFICATION_ALERT`.
- **5 unlockable species** (`Mochi Bot`, `Cat`, `Fox`, `Ghost`, `Bunny`) & **6 hats** (`None`, `Crown`, `Beanie`, `Wizard`, `Headphones`, `Halo`).
- **Idle ecosystem & economy:** Random idle routines (360° iris roll, look-around, stretch, whistle, dance, sneeze, chase fluttering particle butterfly, sleep with `Zzz` at night), plus hunger/energy/happiness decay, XP leveling, and coins persisted in NVS.
- **Smart Screen Timeout:** When battery is **above 60%** (or on USB power, unless manually Pocket Locked with `HOLD_BOTH_2S`), screen timeout is **disabled (Always On)** while burn-in pixel shifting and animations keep the OLED safe; below 60%, normal auto-dim (`30 s`) and inactivity sleep (`90 s`) conserve battery.

### 2. 🎮 16 Built-In Mini-Games (`GAME_HUB`)
Every game scales proportionally from `IRenderer::width()` / `height()`, declares its control badges, awards coins, and saves high scores (`g00`–`g15`) in NVS `pet_scores`:

| ID | Game | Controls | Mode / Highlights |
|---|---|---|---|
| `g00` | **Pet Runner** | `Touch` / `Shake` | Endless obstacle hopper with jump buffer, ducking, birds & treats |
| `g01` | **Flappy Pet** | `Touch` / `Tilt X` | Winged pet through tightening pipe gaps with tilt-glide physics |
| `g02` | **Pet Snake** | `Touch` / `Tilt XY` | Classic grid snake with timed golden bonus apples & tail-vacate logic |
| `g03` | **Breakout** | `Touch` / `Tilt X` | Multi-level armored brick wall, angled bounces & pet-eared paddle |
| `g04` | **Pet Pong** | `Touch` / `Tilt X` / **`2P`** | Adaptive solo AI **or wireless ESP-NOW 2-player duel** to 7 points |
| `g05` | **Space Pet** | `Touch` / `Tilt X` | Marching 3-row alien armada, destructible shields & rapid chord fire |
| `g06` | **Pet Tetris** | `Touch` / `Tilt X` | 7-bag tetrominoes, wall-kick rotation, ghost piece & reactive mascot |
| `g07` | **Stack Tower** | `Touch` | Precision oscillating blocks with slice physics & perfect-drop widening |
| `g08` | **Tilt Maze** | `Tilt XY` / `Touch` | 5 BFS-verified mazes with velocity/wall bounce & countdown bonuses |
| `g09` | **Balance Pet** | `Tilt XY` / `Touch` | Balance on a floating platform against telegraphed directional wind gusts |
| `g10` | **Doodle Pet** | `Tilt X` / `Touch` | Endless vertical jumper with spring, moving & crumbly platforms |
| `g11` | **Treat Catch** | `Tilt X` / `Shake` / `Touch` | Catch snacks, dodge bombs & **shake to trigger 3× Shake-to-Feed fever** |
| `g12` | **Reaction Duel** | `Touch` / `Shake` / **`2P`** | 5-round millisecond reflex duel (**Solo or ESP-NOW 2P showdown**) |
| `g13` | **Simon Pet** | `Touch` / `Shake` | Growing 3-cue memory pattern (adapts automatically if IMU offline) |
| `g14` | **Memory Match** | `Touch` | 4×3 grid of 6 crisp 1-bpp icon pairs with fewest-moves scoring |
| `g15` | **TicTacToe** | `Touch` / **`2P`** | Alpha-beta Minimax AI **or turn-based ESP-NOW 2-player match** |

### 3. 🧭 Motion Intelligence (`MPU6050`) & Motion Tools (`MOTION_WIDGETS`)
- **14 physical gestures recognized:** `PICKUP`, `PUT_DOWN`, `SHAKE_LIGHT`, `SHAKE_HARD`, `FLIP_UPSIDE_DOWN` (auto-flips OLED 180° + `CURIOUS`), `FLIP_UPRIGHT`, `FREE_FALL` (`PANIC` + sweat drops), `SPIN` (`DIZZY`), `BODY_TAP_SINGLE`, `BODY_TAP_DOUBLE`, `LONG_STILLNESS`, `GENTLE_ROCK` (`SLEEPY`), `JUMP`, and `STEP_INCREMENT` (500-step milestone reward).
- **Clone-tolerant driver:** Accepts `WHO_AM_I` `0x68`, `0x69`, `0x70`, `0x72`, `0x98` with `0x20` latched `MPU_INT` deep-sleep wake on `GPIO4`.
- **6 Motion Utility Tools:** Spirit Level, 1d6/2d6 Shake Dice, 3D-spin Coin Flip, Shake Magic 8-Ball, Stand-Up Reminder (45 min stillness), and Motion Desk-Guard Alarm.

### 4. 🔔 Android Priority Notifications & 🎵 BLE Media Remote
- **Unified NimBLE 1.4.2 Server (`MochiPet`)**: Pair once in Android Bluetooth settings for both:
  1. **Native BLE HID Media Remote (`MUSIC_REMOTE`)**: Play/Pause, Next, Prev, Vol+, Vol− with animated 8-bar equalizer & dancing pet (`TRACK|Artist - Title` GATT companion support).
  2. **Priority Notification Queue (`CALL > WHATSAPP_VIP > EMAIL > APP`)**:
     - **Calls (`URGENT`)**: Persistent alert banner until dismissed.
     - **WhatsApp VIP (`HIGH_PRI`)**: Only **specific VIP contacts/chats** interrupt by default (`wa_vip` allowlist editable from the Web Dashboard); noisy group chats stay silent!
     - **Offline via BLE GATT** (MacroDroid UUID `6E400001-B5A3-F393-E0A9-E50E24DCCA9E`) **or anywhere via Wi-Fi** (`ntfy.sh`, 2-way Telegram `/poke` `/hug` `/say` `/feed`, Discord webhook).
- Full Android walkthrough: **[docs/ANDROID_NOTIFICATIONS_SETUP.md](docs/ANDROID_NOTIFICATIONS_SETUP.md)**.

### 5. 🎨 On-Device Web Control Center & Pixel Studio
Start **Settings → Web Dashboard**, join **`MochiPet-Dash`**, and open **`http://192.168.4.1`** in your phone browser (100% offline — zero CDNs):
- **Pet & Scores:** Rename pet, change species/hat, trigger any of the 20 expressions, feed/pet, and inspect all 16 game high scores.
- **VIP Contacts & Alerts:** Visual chip editor for your **WhatsApp VIP allowlist**, toggle notification categories, and fire live test alerts to the OLED.
- **128×64 Pixel Studio & Custom Gallery (`CUSTOM_GALLERY`):** Interactive pixel-art canvas + in-browser PNG/JPG converter (brightness threshold + **Floyd-Steinberg dithering**) + up to **16-frame animations** saved directly to LittleFS `/custom/` (max 8 slots).
- **All Settings & Wi-Fi OTA:** Configure up to 4 Wi-Fi networks, brightness, touch/motion sensitivity, IMU calibration, timezone, alarm, Open-Meteo lat/lon, ntfy/Telegram/Discord/MQTT, and upload `.bin` OTA updates.

### 6. ⏰ Clocks, Keyless Weather & Utilities (`CLOCK` / `WEATHER` / `UTILITY_WIDGETS`)
- **Clock:** Digital Big + Date, Analog Hands, Pet Clock, 5 World Clocks (`UTC`, `NYC`, `LON`, `IST`, `TYO`), daily alarm, `NEED SYNC` indicator, and learned internal RC `drift_ppm` compensation across deep sleep.
- **Weather:** Keyless **Open-Meteo** temperature, feels-like, WMO icon, Hi/Lo forecast, US AQI bar, Sunrise/Sunset, mathematical Moon Phase, and offline/online daily quote.
- **Utilities:** Stopwatch, Countdown Timer, 25/5 Pomodoro Focus Buddy (`+5` coins/session), Battery/Wi-Fi telemetry, 3 Habit Streaks, 7-day Step History chart, and configurable Ticker.

---

## 👆 2-Touch Gesture Cheat Sheet

Two external TTP223 capacitive pads (`L = GPIO1`, `R = GPIO3`) drive **10 gestures** across every screen (timings below at default sensitivity `3` from [`src/core/input_engine.cpp`](src/core/input_engine.cpp)):

| Gesture | Physical Action | Launcher / Global | Pet Home (`PET_HOME`) | Music Remote (`MUSIC_REMOTE`) | Game Hub / Playing (`GAME_HUB`) |
|---|---|---|---|---|---|
| **`TAP_L`** | Quick tap Left | Prev item *(Popup: Dismiss)* | Head-pat (hearts + happy) | Prev Track (`\|<`) | Hub: `-1` / Playing: Left or Action A |
| **`TAP_R`** | Quick tap Right | Next item *(Popup: Dismiss)* | Feed snack (`+15` hunger) | Next Track (`>\|` / Start BLE) | Hub: `+1` / Playing: Right or Action B |
| **`DOUBLE_TAP_L`** | 2× tap Left (`<= 280 ms`) | — | Toggle Quick Stats HUD | Volume Down (`VOL -`) | Hub: **Launch 2P ESP-NOW** *(on `2P` games)* |
| **`DOUBLE_TAP_R`** | 2× tap Right (`<= 280 ms`) | Open / Select | Open App Launcher | Volume Up (`VOL +`) | Hub: Launch Solo (1P) / Confirm |
| **`CHORD_BOTH`** | Tap L + R together (`<= 115 ms`) | Open / Select *(Popup/Inbox: Dismiss)* | Cycle Hat *(wraps Species)* | **Play / Pause** *(or Start BLE)* | Hub: Launch Solo (1P) / In-game Action |
| **`LONG_PRESS_L`** | Hold Left (`~600 ms`) | Back (`PET_HOME` / Launcher) | Open App Launcher | Back to Launcher | Hub: Back / Playing: **Pause Menu** |
| **`LONG_PRESS_R`** | Hold Right (`~600 ms`) | Open / Select *(Inbox: Dismiss)* | Open Settings | Volume Up (`VOL +`) | Varies by game |
| **`SWIPE_L_TO_R`** | Slide/tap L → R (`< 330 ms`) | Next item | Jump to Clock | — | Hub: Jump `-4` games |
| **`SWIPE_R_TO_L`** | Slide/tap R → L (`< 330 ms`) | Prev item | Jump to Game Hub | — | Hub: Jump `+4` games |
| **`HOLD_BOTH_2S`** | Hold L + R (`~2.0 s`) | **Global Pocket Lock Toggle** | Global Pocket Lock Toggle | Global Pocket Lock Toggle | Global Pocket Lock Toggle |

---

## 🔧 Confirmed Hardware & Pinout

All pins and thresholds are locked in [`include/contracts/config.h`](include/contracts/config.h) (**Contract v1.0.1**):

| Subsystem | Confirmed Part | ESP32-C3 Pin / Bus | Critical Notes |
|---|---|---|---|
| **MCU** | ESP32-C3 Super Mini (16-pin Black) | USB-C (Native CDC) | `4 MB` flash verified; Wi-Fi TX capped at `8.5 dBm` (`WIFI_MAX_TX_POWER_QDBM = 34`) |
| **Display** | 1.3" SH1106 I2C OLED (`128×64`) | `SDA = GPIO6`, `SCL = GPIO7` (`0x3C`) | Pin order **`VCC - GND - SCL - SDA`**! `400 kHz` I2C (`100 kHz` fallback) |
| **IMU** | MPU6050 Breakout (GY-521) | Shared I2C (`0x68`), `INT = GPIO4` | `GPIO4` RTC wake Active-HIGH; optional `PWR` LED removal cuts ~1–3 mA sleep drain |
| **Touch L / R** | 2× TTP223 Modules (`A=open, B=open`) | `GPIO1` (`L`), `GPIO3` (`R`) | Momentary Active-HIGH; both RTC deep-sleep wake capable |
| **Battery Sense** | 1:1 Divider (`220 kΩ / 220 kΩ` + `100 nF`) | `GPIO0` (`ADC1_CH0`) | Keeps ADC `<= 2.10 V` at `4.20 V` full LiPo (`100 kΩ / 100 kΩ` also works) |
| **Power & Charger** | TP4056 (6-pad `DW01A` preferred) + **800 mAh 1S LiPo** + Slide Switch (`SW1`) | `B+/B-` → cell, `OUT+` → `SW1` → `5V` pin | **Mandatory:** Swap stock `R_PROG` (`1.2 kΩ`) → **`2.4 kΩ` (500 mA)** or **`3.0 kΩ` (400 mA, 0.5C)** |
| **Strapping / USB** | `GPIO2`, `GPIO8`, `GPIO9` & `GPIO18/19` | **Leave Unconnected** | Reserved for ROM bootloader strapping & USB-Serial/JTAG |
| **v2 Expansion** | Free clean GPIOs | `GPIO5` (wake), `GPIO10` (buzzer), `GPIO20/21` | `IAudioSink` hook already compiled in (`PIN_BUZZER = -1` in v1) |

> ⚠️ **CRITICAL HARDWARE SAFETY RULES (W1–W5):**
> 1. **NEVER plug USB-C into the Super Mini while `SW1` (battery slide switch) is ON**, and never plug USB into the Super Mini and TP4056 simultaneously (**W2**).
> 2. **NEVER charge the 800 mAh LiPo with stock `1.2 kΩ` `R_PROG` (1 A)** — swap to `2.4–3.0 kΩ` first (**W1**).
> 3. **Double-check OLED silkscreen (`VCC - GND - SCL - SDA`)** before powering on (**W3**).
> 4. Pass all **Multimeter Safety Gates 1–6** (including Super Mini LDO dropout test down to `3.50 V`) in **[hardware/WIRING_AND_MODS.md](hardware/WIRING_AND_MODS.md)** before closing the case!

---

## 🗂️ Repository Structure

```text
Cute-OLED-Keychain/
├── platformio.ini                   # PlatformIO config (espressif32 @ 6.9.0, NimBLE 1.4.2, LittleFS)
├── partitions_4mb.csv               # Verified 4 MB Dual-OTA + 576 KB LittleFS partition map
├── include/
│   └── contracts/                   # Frozen Contract v1.0.1 headers & pin map (13 interfaces)
├── src/
│   ├── main.cpp                     # Non-blocking loop, 8s WDT, USB-bench safety & scene wiring
│   ├── core/                        # EventBus, direct-Wire RendererSH1106, InputEngine, StorageNvs, Settings, Gallery
│   ├── motion/                      # Clone-tolerant Mpu6050Driver & 14-gesture MotionEngine
│   ├── pet/                         # PetStateStore, procedural PetFaceRenderer (20 expr) & PetScene
│   ├── games/                       # GameRegistry, GameHubScene, ActiveGameScene & 16 games (g00..g15)
│   ├── widgets/                     # ClockScene, WeatherScene, UtilityWidgetsScene, MotionWidgetsScene
│   ├── power/                       # BatteryMonitor (ADC1 LUT/hysteresis), PowerManager & RtcTimekeeper
│   ├── net/                         # WifiScheduler (Radio Mutex + 8.5 dBm cap), CloudServices & NotificationService
│   ├── social/                      # BleHub (HID + GATT), EspNowSocial (2P & emotes) & MusicScene
│   └── web/                         # Captive portal & REST API server (WebDashboard)
├── data/
│   └── www/
│       └── index.html               # Single-file offline Web Control Center & 128×64 Pixel Studio
├── hardware/
│   ├── bringup_probe/
│   │   └── bringup_probe.ino        # Zero-dependency Arduino IDE diagnostic sketch
│   └── WIRING_AND_MODS.md           # Full schematic, Gates 1–6, TP4056/GY-521 mods & power estimates
├── enclosure/
│   ├── case_params.scad             # Parametric CAD variables (caliper-check before printing!)
│   ├── pocket_pet_case.scad         # Support-free 2-piece keychain case with 1.2 mm touch walls
│   └── PRINT_SPEC.md                # Print-shop order spec (PLA+/PETG, tolerances & checklist)
├── docs/
│   ├── ANDROID_NOTIFICATIONS_SETUP.md
│   ├── BUILD_AND_TEST_GUIDE.md
│   ├── WEB_FLASHER_PLAN.md
│   ├── VIRAL_LAUNCH_KIT.md
│   └── QA_AUDIT_REPORT.md
├── test/
│   └── test_host_stubs/
│       └── host_stubs.h             # Arduino-free host mock interfaces
└── legacy/
    └── esp32_oled_demo.ino          # Original v1 prototype sketch (preserved for reference)
```

---

## ⚡ Quick-Start Flashing Guide

> **First-time builders:** Run [`hardware/bringup_probe/bringup_probe.ino`](hardware/bringup_probe/bringup_probe.ino) in Arduino IDE and pass **Multimeter Gates 1–6** in [`docs/BUILD_AND_TEST_GUIDE.md`](docs/BUILD_AND_TEST_GUIDE.md) before connecting your LiPo! Always keep **`SW1` OFF** whenever USB-C is plugged into the Super Mini.

### 1. Clone & Build
```bash
git clone https://github.com/Saksham-kasera/Cute-OLED-Keychain.git
cd Cute-OLED-Keychain
pio run
```

### 2. Flash Firmware + LittleFS Web Control Center
Because the ESP32-C3 re-enumerates its native USB port for ~1–2 seconds after reset, pause briefly between `upload` and `uploadfs` (and close Arduino IDE Serial Monitor so the COM port isn't locked):

```powershell
# PowerShell (Windows)
pio run -t upload
Start-Sleep -Seconds 3
pio run -t uploadfs
```
```bash
# macOS / Linux
pio run -t upload && sleep 3 && pio run -t uploadfs
```
*(If flashing fails to connect: hold **BOOT**, tap **RST**, release **BOOT**, and re-run.)*

### 3. Open Serial Monitor (`115200` baud)
```bash
pio device monitor -b 115200
```

---

## ⚠️ Known Limitations & Pre-Print Checklist

1. **Physical Bench Verification `[UNVERIFIED — verify on hardware]`:** Real-world multimeter current draw, 800 mAh battery runtime, Super Mini LDO dropout down to `3.50 V` (Gate 4), VBUS Schottky check (Gate 3), and 20-cycle BLE↔Wi-Fi heap soak testing remain to be measured on your fully wired bench unit.
2. **Outsourced 3D Printing:** Measure your physical 1.3" SH1106 OLED, 800 mAh LiPo, and breakout PCBs with calipers against [`enclosure/case_params.scad`](enclosure/case_params.scad) and [`enclosure/PRINT_SPEC.md`](enclosure/PRINT_SPEC.md) before ordering prints.
3. **Single 2.4 GHz Radio Mutex:** Wi-Fi, BLE, and ESP-NOW never run simultaneously; opening the Web Dashboard or starting 2P ESP-NOW pauses BLE HID/notifications until exited.
4. **TLS & Burst Sync:** `CloudServices` uses `WiFiClientSecure::setInsecure()` (no CA root bundle in 4 MB flash) and pauses UI animation briefly (up to ~5.5 s worst case) during active HTTPS bursts.
5. **No Audio / External RTC in v1:** `PIN_BUZZER = -1` (`GPIO10` reserved for v2); clock resets after full battery drain (`< 3.30 V`) until next Wi-Fi NTP sync (`NEED SYNC`).

---

## 📚 Documentation Index

| Guide | Purpose |
|---|---|
| **[Hardware Wiring, Safety Gates & Mods](hardware/WIRING_AND_MODS.md)** | W1–W5 rules, ASCII schematic, Gates 1–6 multimeter checks, TP4056 `R_PROG` & GY-521 LED mod |
| **[Hardware Build, Bring-Up & Test Guide](docs/BUILD_AND_TEST_GUIDE.md)** | Step-by-step Arduino probe, PlatformIO flashing, full QA checklist & troubleshooting |
| **[Android Notifications & BLE Setup](docs/ANDROID_NOTIFICATIONS_SETUP.md)** | Priority Call / WhatsApp VIP / Email / App bridge via MacroDroid BLE GATT + Wi-Fi `ntfy.sh` + Telegram |
| **[3D-Printable Enclosure Print Spec](enclosure/PRINT_SPEC.md)** | Parametric OpenSCAD guide, tolerances, PLA+/PETG settings & caliper checklist |
| **[Browser Web Flasher Plan](docs/WEB_FLASHER_PLAN.md)** | One-click Chrome/Edge ESP Web Tools flasher & GitHub Actions workflow |
| **[QA Audit & Sign-Off Report](docs/QA_AUDIT_REPORT.md)** | Independent adversarial review, fix verification & consolidated limitations |
| **[Viral Launch Kit](docs/VIRAL_LAUNCH_KIT.md)** | Demo video shot list, launch copy, thumbnails & community mod ideas |

---

## 📜 License

Released under the **MIT License** — build, remix, hack new games, and share your own pocket pet keychain!
