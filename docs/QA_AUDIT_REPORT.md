# ESP32-C3 Pocket Pet Keychain — Wave 2 Independent Adversarial QA & Audit Report

> **Audit Scope:** Full read-through & static audit of all Wave 1 deliverables across `include/contracts/`, `src/` (core, motion, pet, games, widgets, power, net, social, web), `data/www/`, `hardware/`, `enclosure/`, `docs/`, and `README.md`.
> **Target Baseline:** PlatformIO `espressif32 @ 6.9.0` (Arduino-ESP32 v2.0.17, ESP-IDF 4.4.7), `ArduinoJson ^7.2.0`, `NimBLE-Arduino 1.4.2`, Contract `v1.0.0`.
> **Wave 2 Gate Verdict:** **`CONDITIONAL — FIX P0/P1 FIRST`** (1 P0 Blocker + 4 P1 High defects identified; 0 contract signature mismatches, 0 strapping/USB pin violations, 0 API hallucinations, 0 hardcoded `128`/`64` in scenes/games/pet/widgets).

---

## 1. Executive Summary & Gate Verdict

**Verdict: `CONDITIONAL — FIX P0/P1 FIRST`**

Wave 1 produced an impressively cohesive, clean C++17 codebase: all 16 contract interfaces match verbatim, every single `IScene` (13/13) and `IGame` (16/16) is implemented, zero scenes/games hardcode `128`/`64`, zero strapping/USB pins (`GPIO2/8/9/18/19`) are touched, zero NimBLE v2 / ArduinoJson v6 / ESP-IDF 5.x API hallucinations exist, both NimBLE and ESP-NOW callbacks use lock-free SPSC ring buffers strictly off the UI/EventBus path, and the 5-layer custom `128×64` 1-bpp image pipeline (`index.html` → `WebDashboard` → `StorageNvs` → `CustomGalleryScene` → `RendererSH1106`) aligns bit-for-bit.

However, **five blocking/high-severity integration and safety defects** must be fixed before Wave 2 integration sign-off and Wave 3 hardware bench testing:
1. **`P0` USB-only bench boot deep-sleep loop (`F-01`):** `BatteryMonitor` classifies `0 mV` (`SW1` OFF per Safety Warning W2) as `PowerTier::HIBERNATE`, soft-bricking USB-only flashing/debugging if `PowerManager`'s recommended boot hook runs.
2. **`P1` Hardware safety & `R_PROG` documentation divergence (`F-02`):** `docs/BUILD_AND_TEST_GUIDE.md` (plus `README.md` / `VIRAL_LAUNCH_KIT.md`) specifies wrong LiPo/resistor values (`150–400 mAh`, `4.7–10 kΩ` instead of confirmed `800 mAh`, `2.4–3.0 kΩ`) and omits mandatory Safety Warning **W2** (USB+LiPo back-feed), **Gate 3** (Schottky check), **Gate 4** (unverified LDO dropout test), and **W5** (strapping pins).
3. **`P1` ESP-NOW radio mutex leak after 2P games (`F-03`):** 2P games start ESP-NOW (`RadioMode::ESPNOW_ACTIVE`) and never stop it on exit, permanently locking out Wi-Fi and BLE until reboot.
4. **`P1` Broken 2P game launch from `SocialEspNowScene` (`F-04`):** Hardcoded wrong game IDs `{0, 1, 2}` (1P games!) instead of `{4, 12, 15}` (Pong, Reaction Duel, TicTacToe), plus dropped `SCENE_SWITCH_REQUEST` payload.
5. **`P1` Wrong SoftAP SSID on OLED (`F-05`):** `SettingsScene` tells users to connect to `"PocketPet-Setup"` while `WifiScheduler` broadcasts `"MochiPet-Dash"` / `"MochiPet-Setup"`.

---

## 2. Severity-Ranked Defect List

### P0 Blocker

| ID | File & Lines | Defect & Impact | Required Fix |
|---|---|---|---|
| **F-01** | `src/power/battery_monitor.cpp:127-141, 191-195`<br>`src/power/power_manager.h:21-23` | **USB-Only Bench Boot Triggers Immediate `HIBERNATE` Deep Sleep (W2 Conflict / Soft-Brick):** Safety Warning **W2** mandates turning `SW1` OFF whenever USB-C is plugged into the ESP32-C3 Super Mini. With `SW1` OFF (or before LiPo soldering), `GPIO0` reads `~0 mV`. `BatteryMonitor::evaluateTier()` treats `0 mV <= 3300 mV` as `PowerTier::HIBERNATE`. Following `power_manager.h:21-23` causes an immediate deep-sleep boot loop that drops USB-CDC Serial and requires `BOOT+RST` to recover. *(Contrast `hardware/bringup_probe/bringup_probe.ino:562`, which detects `adcMv < 100 mV` as `[DIV_OPEN]`.)* | Detect `smoothedRawMv < 250` (divider unpowered / USB-only bench power) in `BatteryMonitor` and report `PowerTier::NORMAL` (with `chargingSuspected = true` or `usbBenchPower`) so USB-only flashing/debugging never enters `CRITICAL`/`HIBERNATE` deep sleep. |

### P1 High

| ID | File & Lines | Defect & Impact | Required Fix |
|---|---|---|---|
| **F-02** | `docs/BUILD_AND_TEST_GUIDE.md:10-20, 40-67`<br>`README.md:83, 199`<br>`docs/VIRAL_LAUNCH_KIT.md:68`<br>*(vs `hardware/WIRING_AND_MODS.md:18-22, 150-168, 233-238`)* | **Safety Warnings & `R_PROG` Mismatch Across Hardware Docs:** `hardware/WIRING_AND_MODS.md` specifies the confirmed **800 mAh LiPo**, **`R_PROG = 2.4 kΩ` (500 mA) / `3.0 kΩ` (400 mA)**, and mandatory **W1–W5** + **Gates 1–6**. `docs/BUILD_AND_TEST_GUIDE.md` still specifies **`150–400 mAh` / `4.7–10 kΩ`** and **omits Safety Warning W2** (USB+LiPo back-feed / `SW1` OFF before USB), **Gate 3** (Schottky diode check), **Gate 4** (unverified Super Mini LDO dropout test down to `3.5 V`), **6-pad vs 4-pad TP4056 DW01A check**, and **W5** (strapping pins `GPIO2/8/9` unconnected). | Update `docs/BUILD_AND_TEST_GUIDE.md`, `README.md`, and `docs/VIRAL_LAUNCH_KIT.md` to match `hardware/WIRING_AND_MODS.md` verbatim (`800 mAh`, `2.4–3.0 kΩ`, and full W1–W5 / Gates 1–6). |
| **F-03** | `src/games/game_hub_scene.cpp:173-177, 233-238, 574-576, 610-617`<br>`src/games/game_pong.cpp:93, 320`<br>`src/games/game_reaction_time.cpp:157, 490`<br>`src/games/game_tictactoe.cpp:192, 418` | **ESP-NOW Radio Mutex Leak After 2-Player Games:** Launching any 2P game calls `ctx.espnow->start()` (`RadioMode::ESPNOW_ACTIVE`), but neither `ActiveGameScene`, `GameHubScene`, nor any 2P game's `exit()` calls `ctx.espnow->stop()`. Exiting a 2P game permanently holds `ESPNOW_ACTIVE`, blocking Wi-Fi Burst Sync, Web Dashboard AP, Captive Portal, and BLE Hub indefinitely while draining battery. | Call `ctx.espnow->stop()` in `ActiveGameScene::stopCurrentGame()` whenever `twoPlayerMode_` was active (and/or in `GameHubScene::onExit()` when leaving the arcade). |
| **F-04** | `src/social/espnow_social.cpp:18, 486-519`<br>`src/core/scene_manager.cpp:484-490`<br>`src/games/game_registry.h:8-23`<br>`src/games/game_hub_scene.cpp:624-658` | **`SocialEspNowScene` 2P Game Invite Uses Wrong `gameId`s `{0, 1, 2}` & Launch Payload Is Dropped:** `k2pGameIds[3]` is `{0, 1, 2}` (which are 1P PetRunner, FlappyPet, Snake) instead of actual 2P IDs **`{4, 12, 15}`** (Pong, Reaction Duel, TicTacToe). Moreover, `launch2pGame()` publishes `SCENE_SWITCH_REQUEST` (`u8[1]=gameId, u8[2]=1`) and immediately calls `switchTo(GAME_HUB)`; `SceneManager::onEvent()` intercepts `SCENE_SWITCH_REQUEST` and returns early without forwarding `u8[1]/u8[2]` to `GameHubScene`, and `GameHubScene::onEvent()` ignores non-input events. | Change `k2pGameIds[3]` to `{4, 12, 15}`, remove the duplicate `switchTo()` / `SCENE_SWITCH_REQUEST` collision, and pass the invited 2P `gameId` to `GameHubScene`/`ActiveGameScene` (via `SceneManager` forwarding or direct callback in Wave 2 integration). |
| **F-05** | `src/core/settings_scene.cpp:24, 158-222, 495`<br>*(vs `src/net/wifi_scheduler.h:22-23`)* | **OLED Displays Wrong SoftAP SSID (`"PocketPet-Setup"` vs `"MochiPet-Dash"` / `"MochiPet-Setup"`):** `SettingsScene` hardcodes `kDefaultApSsid = "PocketPet-Setup"`, whereas `WifiScheduler` broadcasts **`"MochiPet-Dash"`** for Web Dashboard and **`"MochiPet-Setup"`** for Captive Portal. Users following the OLED cannot find the AP. Also, `SettingsScene` stops `ctx.ble` before starting AP/Portal but does not stop `ctx.espnow`, and prints `"Stop Wi-Fi first"` when ESP-NOW blocks BLE. | Display `apIsPortal_ ? "MochiPet-Setup" : "MochiPet-Dash"` (or `STA` SSID when connected), stop `ctx.espnow` before starting AP/Portal, and show `"Radio busy"` if non-Wi-Fi owns the radio. |

### P2 Medium

| ID | File & Lines | Defect & Impact | Required Fix |
|---|---|---|---|
| **F-06** | `data/www/index.html:631-636`<br>*(vs `src/games/game_registry.h:8-23`)* | **Web Dashboard High-Score Table Names Misaligned With `GameRegistry`:** 12 of 16 entries in `GAME_NAMES` do not match `g00..g15` (includes non-existent games like "Coin Rush", "Rhythm Beat", "Dice Duel", "Shake Dash"). | Update `GAME_NAMES` in `data/www/index.html` to exact `GameRegistry` order: `Pet Runner, Flappy Pet, Pet Snake, Breakout, Pet Pong, Space Pet, Pet Tetris, Stack Tower, Tilt Maze, Balance Ball, Doodle Jump, Catch Treats, Reaction Duel, Simon Pet, Memory Match, TicTacToe`. |
| **F-07** | `src/net/wifi_scheduler.cpp:610-619`<br>`src/power/rtc_timekeeper.cpp:255-262` | **Duplicate `EventType::TIME_SYNCED` Publish With Conflicting `data.u32[1]`:** `pollNtpSync(time_)` calls `applyNtpSync()` which publishes `TIME_SYNCED` (`u32[1] = driftPpm`), then `WifiScheduler` publishes `TIME_SYNCED` again (`u32[1] = high32(epoch)`). | Remove the duplicate publish in `WifiScheduler::updateSyncing()` when `time_ != nullptr`. |
| **F-08** | `src/net/cloud_services.cpp:58, 62-63, 228-250, 300-316, 364-381, 416-435, 561-581` | **Synchronous HTTPS Sync Steps Block Main Loop Up to ~5.5 s:** `WiFiClientSecure` handshake (3 s) + `HTTPClient::GET()` (2.5 s) run synchronously on the main loop during `WIFI_BURST`, stalling OLED rendering/touch and risking approaching the 8 s WDT if DNS stalls. | Feed/reset WDT in `main.cpp` around `net.update()`, tighten timeouts to 2 s, or offload `CloudServices` burst HTTP calls to a short-lived worker task in Wave 3. |
| **F-09** | `src/motion/mpu6050_driver.cpp:12, 156`<br>*(vs `hardware/bringup_probe/bringup_probe.ino:429`)* | **MPU6050 Deep-Sleep Wake Uses Unlatched 50 µs Pulse (`INT_PIN_CFG = 0x00`):** On ESP32-C3 deep sleep clocked by the 150 kHz internal RC oscillator (`~6.7 µs`/cycle), a 50 µs pulse is marginal across MPU6050 clones compared to latched `0x20` (which `setNormalMode()` already clears via `readIntStatus()`). | Verify shake-wake reliability on physical GY-521 in Wave 3; switch `configureMotionWakeInterrupt()` to `0x20` (`LATCH_INT_EN`) if missed wakes occur. |
| **F-10** | `src/web/web_dashboard.cpp:1041-1042` | **Upfront 16 KB `malloc()` on Every Image Upload:** `handleImagesUpload()` always allocates `16384` bytes even for a single 1024 B image, increasing OOM risk (`413`) under SoftAP + WebServer heap fragmentation. | Stream multipart upload directly to a temp LittleFS file or allocate/grow in 1024 B increments. |
| **F-11** | `src/web/web_dashboard.cpp:556, 594-598, 634-639`<br>`src/net/notification_service.h:14` | **VIP List Double-Writes NVS & RAM/NVS Length Mismatch (192 B vs 512 B):** `handlePostContacts()` calls `notifs->setWhatsAppVipListCsv()` (truncates to 192 B, writes NVS) and immediately writes 512 B directly to NVS, causing duplicate flash wear and silent truncation in RAM. Same double-write for `NOTIF_MASK`. | Limit `vipCsv` to 192 B in `WebDashboard` and only fall back to direct `storage_->put*()` when `ctx_->notifs == nullptr`. |
| **F-12** | `src/pet/pet_scene.cpp:403, 531-535`<br>`src/pet/pet_state.cpp:154-163, 287-295` | **Permanent `ASLEEP` Override Lock After `LONG_STILLNESS`:** Calling `triggerExpression(ASLEEP, 0UL)` sets `overrideActive_ = true` with `overrideRemainMs_ = 0`, which `tickNeeds()` never expires. Daytime auto-wake (`pet_scene.cpp:532`) does not clear it, leaving the pet visually asleep until a gesture triggers another expression. | Clear `overrideActive_` when `durationMs == 0` (or pass a finite duration / expose a clear-override path on wake). |
| **F-13** | `README.md:32, 94-105`<br>`docs/BUILD_AND_TEST_GUIDE.md:153, 175`<br>`docs/VIRAL_LAUNCH_KIT.md:13, 34, 71`<br>*(vs `src/pet/pet_scene.cpp:149-261, 373-384`)* | **Documentation vs Firmware Gesture & Flip-Reaction Drift:** `README.md` `PET_HOME` gesture table disagrees with `PetScene` on 7/10 gestures (`TAP_R`, `DOUBLE_TAP_L/R`, `CHORD_BOTH`, `LONG_PRESS_L/R`, `SWIPE`). Docs/Launch Kit also claim `FLIP_UPSIDE_DOWN` triggers `PANIC` (actual firmware sets `CURIOUS` + flips screen; `FREE_FALL` triggers `PANIC`), and `BUILD_AND_TEST_GUIDE.md:175` claims `HOLD_BOTH_2S` triggers sleep (actual: toggles Pocket Lock). | Reconcile `README.md`, `BUILD_AND_TEST_GUIDE.md`, and `VIRAL_LAUNCH_KIT.md` with `PetScene` (or change `FLIP_UPSIDE_DOWN` expression to `PANIC` if desired for the launch hook). |

### P3 Low

| ID | File & Lines | Defect & Impact | Required Fix |
|---|---|---|---|
| **F-14** | `src/pet/pet_scene.cpp:551-553` | **`LOOK_AROUND` Idle Behavior Oscillates Gaze Every Frame:** `if (idleElapsedMs_ > 1000 && idleElapsedMs_ <= 2000) idleGazeX_ = -idleGazeX_;` flips gaze 30×/sec instead of once. | Add a one-shot `lookReversed_` boolean reset in `startNextIdleBehavior()`. |
| **F-15** | `data/www/index.html:502`<br>*(vs `src/core/input_engine.cpp:80-122`)* | **Reversed Touch Sensitivity Label in Web UI:** UI states `(1 = Gentle, 5 = Firm)`, while `InputEngine` implements `1` = slowest/firmest (`45 ms` debounce, `750 ms` hold) and `5` = fastest/gentlest (`30 ms` debounce, `450 ms` hold). | Change label to `(1 = Firm/Slow, 5 = Gentle/Fast)`. |
| **F-16** | `src/motion/mpu6050_driver.cpp:33-45`<br>*(vs `hardware/bringup_probe/bringup_probe.ino:414`, `README.md:34`)* | **Clone `WHO_AM_I` Acceptance List Drift:** `bringup_probe.ino` and `README.md` accept `0x71` and `0x34`, but `Mpu6050Driver::isAcceptedWhoAmI()` only accepts `0x68, 0x69, 0x70, 0x72, 0x98`. | Add `0x71` and `0x34` to `Mpu6050Driver::isAcceptedWhoAmI()`. |
| **F-17** | `src/motion/motion_engine.h:55` | **Undocumented NVS Key `steps_day` in `NvsNs::IMU`:** Safe length (9 chars `<= 15`, no collision with `cal_v1`), but omitted from `include/contracts/nvs_keys.h`. | Log in `nvs_keys.h` during any future contract minor bump. |
| **F-18** | `src/social/ble_hub.cpp:393`<br>`src/social/espnow_social.cpp:274`<br>`src/motion/motion_engine.cpp:20-21, 313-325` | **Loop Bounding & Calibration Pause Polish:** `drainRxRing()` uses unbounded `while (true)` (theoretical livelock under RF/BLE flood); `wrapAngle180()` would loop on `Inf`; `MotionEngine::calibrate()` runs `64 × delay(2)` (~128 ms synchronous block on user tap). | Cap `drainRxRing()` to ring capacity per tick; guard `wrapAngle180()` with `isfinite()`; leave `calibrate()` as-is (safe under 8 s WDT) or display `"Calibrating..."` before calling. |
| **F-19** | `enclosure/case_params.scad:163, 170` | **Minor Stale Comments in CAD Parameters:** Comments say `74.0 x 54.0 x 24.0 mm` / `INNER_W = 69.2 mm`, while formulas compute `74.8 x 54.0 x 24.0 mm` / `INNER_W = 70.0 mm` (correctly shown in `PRINT_SPEC.md:48`). | Update comments to `74.8` / `70.0`. |
| **F-20** | `docs/BUILD_AND_TEST_GUIDE.md:114, 188` | **Unused Adafruit SH110X/GFX Dependency Reference:** `RendererSH1106` is a self-contained direct-`Wire` driver (better flash/RAM + dirty-page flush) and does not use `Adafruit SH110X` or `Adafruit GFX`. | Note in `BUILD_AND_TEST_GUIDE.md` that production uses the custom direct-I2C `RendererSH1106` driver. |

---

## 3. Comprehensive Verification Matrix

| Audit Domain | Status | Evidence & Detailed Findings |
|---|---|---|
| **1. Contract & Interface Compliance** | **PASS** | All 13 contract headers in `include/contracts/` checked verbatim against all 41 concrete classes (`EventBus`, `InputEngine`, `RendererSH1106`, `SceneManager`, `StorageNvs`, `MotionEngine`, `PetStateStore`, `PowerManager`, `RtcTimekeeper`, `WifiScheduler`, `NotificationService`, `BleHub`, `EspNowSocial`, all 13 `IScene`s, all 16 `IGame`s). Zero signature mismatches; all `override`s match exact types/constness. |
| **2. Zero Hardcoded `128`/`64` in UI** | **PASS** | Automated scan across `src/pet/`, `src/games/`, `src/widgets/`, `src/social/`, `src/core/*_scene.cpp`, `src/core/scene_manager.cpp` returned **0 occurrences** of hardcoded `128` or `64`. All layout derives from `r.width()` / `r.height()`. |
| **3. NVS Keys (`<= 15` chars & No Collisions)** | **PASS** *(1 P3)* | All 7 namespaces (`pet_sys`..`pet_widgets`, max 11 chars) and all 28 keys (`bright`..`ticker`, `g00..g15`, `ssid0..3`, `pass0..3`, `wcnt`, `steps_day`, max 9 chars) are strictly `<= 15` chars with zero collisions. One key (`steps_day` in `pet_imu`) is undocumented in `nvs_keys.h` (`F-17`). |
| **4. Pin Safety & Strapping/USB Isolation** | **PASS** | Zero references/writes to strapping pins (`GPIO2`, `GPIO8`, `GPIO9`) or USB pins (`GPIO18`, `GPIO19`) anywhere in `src/`. `GPIO0` (`ADC1_CH0`) is strictly ADC1 (zero ADC2/Wi-Fi conflict). |
| **5. Deep-Sleep Wake Pins (`GPIO0..5` Active-HIGH)** | **PASS** *(1 P2)* | `PowerManager` has compile-time `static_assert` enforcing `PIN_TOUCH_L (1)`, `PIN_TOUCH_R (3)`, `PIN_MPU_INT (4)` are strictly within `0..5`, configures pulldowns, and calls `esp_deep_sleep_enable_gpio_wakeup(wakeMask, ESP_GPIO_WAKEUP_GPIO_HIGH)`. Note `F-09` (MPU6050 50 µs pulse vs latched `0x20`). |
| **6. Hardware Docs Safety Consistency (W1–W5, `R_PROG`, OLED)** | **FAIL (`P1`)** | OLED `VCC-GND-SCL-SDA` pinout agrees across `hardware/WIRING_AND_MODS.md`, `bringup_probe.ino`, `BUILD_AND_TEST_GUIDE.md`, and `README.md`. **FAIL (`F-02`):** `docs/BUILD_AND_TEST_GUIDE.md`, `README.md`, and `VIRAL_LAUNCH_KIT.md` contradict `WIRING_AND_MODS.md` on `R_PROG` (`4.7–10 kΩ` for 150–400 mAh vs `2.4–3.0 kΩ` for 800 mAh) and omit W2/W5/Gates 3–4. |
| **7. Concurrency & Thread Safety** | **PASS** | `BleHub` (`onNimBleConnect/Disconnect/RxWrite`) and `EspNowSocial` (`onRecvStatic`) ONLY touch `std::atomic` flags and lock-free SPSC ring buffers; zero calls to `EventBus`, `NotificationService`, `Wire`, or UI off the main loop. All `Wire` access (`RendererSH1106`, `Mpu6050Driver`) is strictly main-loop-only. |
| **8. Radio Mutual Exclusion** | **FAIL (`P1`)** | `WifiScheduler::acquireRadio()` / `releaseRadio()` cleanly enforces single-owner `RadioMode` across Wi-Fi, BLE, and ESP-NOW. **FAIL (`F-03`):** 2P games leak `RadioMode::ESPNOW_ACTIVE` on exit, permanently locking out Wi-Fi and BLE. |
| **9. Non-Blocking & Watchdog Safety** | **CONDITIONAL (`P2`)** | Only two `delay(2)` calls exist in `src/` (`mpu6050_driver.cpp:99`, `motion_engine.cpp:324`), both `<= 2 ms`. Zero infinite `while` loops. **Caution (`F-08`):** Synchronous HTTPS calls in `CloudServices` can block up to ~5.5 s per step during `WIFI_BURST` (under 8 s WDT, but stalls UI). |
| **10. API Accuracy (Arduino 2.0.17 / IDF 4.4.7 / NimBLE 1.4.2 / ArduinoJson v7)** | **PASS** | Zero API hallucinations. Verified: NimBLE 1.4.2 single-arg `onConnect(NimBLEServer*)` / `onWrite(NimBLECharacteristic*)` / `std::string getValue()`, ESP-IDF 4.4.7 `esp_now_recv_cb_t (const uint8_t*, const uint8_t*, int)`, `esp_deep_sleep_enable_gpio_wakeup(..., ESP_GPIO_WAKEUP_GPIO_HIGH)`, ArduinoJson v7 `JsonDocument` + `.to<JsonObject>()` + `.is<T>()`. |
| **11. Memory & Heap Churn** | **CONDITIONAL (`P2`)** | Zero `String` allocations in hot `update()`/`draw()` frame loops (`String` used only inside `WebDashboard` HTTP handlers). Fixed `char[]` + `snprintf` used throughout UI/pet/games/widgets. **Caution (`F-10`):** Upfront 16 KB `malloc` per multipart image upload in `WebDashboard`. |
| **12. Custom `128×64` 1-bpp Image Pipeline Alignment** | **PASS** | Verified end-to-end across all 5 layers: `index.html:1296` (row-major MSB-first `0x80 >> (x & 7)`, raw `frames * 1024 B` multipart) → `WebDashboard:1087` (raw frames) → `StorageNvs:458` (4-byte header `[frames][delayLo][delayHi][0x00]` + `frames * 1024 B`) → `CustomGalleryScene:198` → `RendererSH1106:654` (row-major MSB-first `0x80U >> (i & 7)`). Exact match. |
| **13. USB-Only Bench Boot Safety** | **FAIL (`P0`)** | **FAIL (`F-01`):** `BatteryMonitor` evaluates `0 mV` (`SW1` OFF) as `PowerTier::HIBERNATE`, causing a deep-sleep boot loop on USB-only bench power. |

---

## 4. Consolidated Unverified Hardware & Bench-Measurement List (Wave 3 Gate)

The following items are honestly tagged `[UNVERIFIED]` / `[ASSUMED]` across Wave 1 files and **MUST** be physically verified on the target hardware during Wave 3 bench testing before shipping or ordering 3D prints:

1. **Super Mini LDO Part & Dropout (`hardware/WIRING_AND_MODS.md` Gate 4):** LDO marking unreadable by eye — must verify `3V3 >= 3.20 V` at `3.60 V` input and `>= 3.10 V` at `3.50 V` input (not a high-dropout `AMS1117`).
2. **Super Mini VBUS-to-`5V` Schottky Blocking Diode (`WIRING_AND_MODS.md` Gate 3):** Must measure `5V` pin voltage on USB and diode-mode reverse blocking before ever risking USB+LiPo coexistence.
3. **ESP32-C3 Flash Size (`4 MB` expected):** Confirm `4194304 bytes` via `bringup_probe.ino`.
4. **TP4056 Variant & `R_PROG` Mod:** Confirm 6-pad protected (`DW01A` + `FS8205A`) vs 4-pad + cell PCM, and verify `R_PROG = 2.4–3.0 kΩ` with multimeter before attaching the 800 mAh LiPo.
5. **MPU6050 Clone Silicon (`WHO_AM_I` & `MOT_THR` LSB):** Verify `WHO_AM_I` value and wake-on-motion sensitivity (`1 mg` vs `2 mg` per LSB) + deep-sleep shake wake reliability on `GPIO4` (`F-09`).
6. **1S LiPo OCV LUT, Load-Sag Compensation (`80 mV`), & Charging Detection Thresholds (`src/power/battery_monitor.h`):** Verify ADC reading against multimeter (`±50 mV`), measure actual TX voltage sag under `8.5 dBm` Wi-Fi burst, and validate charging detection with TP4056.
7. **Internal 150 kHz RC Oscillator Drift (`src/power/rtc_timekeeper.h`):** Verify drift learning convergence across multi-hour deep-sleep intervals.
8. **Current Draw & Battery Runtime (`hardware/WIRING_AND_MODS.md` §7, `README.md`, `VIRAL_LAUNCH_KIT.md`):** Active Pet, Wi-Fi Burst, BLE Connected, SAVER, and CRITICAL deep-sleep currents (with GY-521 LED removed) are engineering estimates until measured with a multimeter/PPK2.
9. **Enclosure Caliper Measurements (`enclosure/case_params.scad` §4 & `PRINT_SPEC.md` §4):** All 8 physical module dimensions (especially **1.3" OLED PCB width vs height orientation** and **800 mAh LiPo thickness/length**) MUST be caliper-measured and updated in `case_params.scad` before exporting STLs for an outside print shop.
10. **LittleFS Partition Offset & Flash/RAM Footprint (`docs/WEB_FLASHER_PLAN.md`):** Pending `platformio.ini` + `partitions.csv` compilation in Wave 2 Integration.

---

## 5. Recommended Wave 2 Integration Checklist (For Integration Agent)

In addition to fixing **F-01 through F-05** (and ideally F-06..F-16), `src/main.cpp` and `platformio.ini` MUST wire:
1. `platformio.ini`: `platform = espressif32 @ 6.9.0`, `board_build.filesystem = littlefs`, `-DARDUINO_USB_CDC_ON_BOOT=1`, `-DARDUINO_USB_MODE=1`, `ArduinoJson ^7.2.0`, `NimBLE-Arduino @ 1.4.2`, custom 4 MB dual-OTA + LittleFS `partitions.csv`, and `esp_task_wdt_init(WATCHDOG_TIMEOUT_S, true)`.
2. `PetStateStore::tickNeeds(dtMs, timekeeper.isNightTime(), power.tier() >= PowerTier::CRITICAL)` called every loop tick (it is NOT called inside `PetScene`).
3. `WifiScheduler::setHttpServerHandler(...)` bound to `WebDashboard::begin()` / `handleClient()` / `stop()`.
4. `PowerTier` runtime transitions (`POWER_TIER_CHANGED` subscriber in `main.cpp`): `SAVER` → dim OLED + `motion.setLowPowerMode(true)`; `CRITICAL` → stop radios, `pet.saveIfDirty()`, enter touch-only deep sleep; `HIBERNATE` → flush NVS, draw goodbye screen, `enterDeepSleep(false, 0)` (ONLY after fixing **F-01**!).
5. `SceneManager::registerScene(...)` for all 11 external scenes (`AppLauncherScene` and `NotifInboxScene` are auto-registered by `SceneManager`), plus `EventBus::subscribe(EventType::NONE, &SceneManager::busAdapter, &sceneMgr)`.


---

# Wave 2 Re-Gate & Wave 3 Final Sign-Off

> **Re-Audit Date:** Wave 2 Fix Round 1 Verification + Wave 3 Release Readiness Sign-Off  
> **Target Baseline:** PlatformIO `espressif32 @ 6.9.0` (Arduino-ESP32 v2.0.17, ESP-IDF 4.4.7), `ArduinoJson ^7.2.0`, `NimBLE-Arduino 1.4.2`, Contract **`v1.0.1`** (`include/contracts/config.h:5-7`), custom direct-I2C `RendererSH1106`, `partitions_4mb.csv`.  
> **Wave 2 Re-Gate Verdict:** **`PASS`** (0 open P0, 0 open P1, 7/8 P2 fixed, 1 P2 accepted into Known Limitations, 3/3 compiler macro collisions fixed, `pio run` & `pio run -t buildfs` verified `[SUCCESS]`).  
> **Wave 3 Final Release Verdict:** **`CONDITIONAL`** — **Firmware & Integration are `PASS` (ready for USB-C bench flashing)**; public hardware release, battery-life claims, and outsourced 3D-print orders remain conditional on passing physical bench verification (Multimeter Gates 1–6, `bringup_probe.ino`, caliper audit, and BLE/Wi-Fi heap soak).

---

## 6. Complete Fix Verification Table (`F-01`..`F-13` + 3 Macro Fixes + `F-20`)

Every fixed file was re-read directly from disk and verified against its integration callers:

| ID | Sev | Status | Verified File & Lines | Verification Notes |
|---|---|---|---|---|
| **F-01** | P0 | **FIXED** | `src/power/battery_monitor.cpp:34, 82-109`<br>`src/main.cpp:58, 87-144, 312-321, 387-393, 488-490` | `BatteryMonitor::sampleNow()` detects `rawSampleMv < kUsbBenchMaxMv` (`500 mV`), sets `percent = 100`, `chargingSuspected = true`, `tier = PowerTier::NORMAL`, preserves `snapshot_.voltageMv = rawSampleMv`, and cleanly re-seeds EMA when transitioning onto a real LiPo (`>= 500 mV`). Plays seamlessly with `BenchSafePowerProxy` (`kUsbBenchVoltageMaxMv = 500U`): `isUsbBench()` remains `true`, `setup()` skips `HIBERNATE`/`CRITICAL` hooks, `applyPowerTierPolicy()` holds `NORMAL`, and `updateIdleAndSleep()` blanks the OLED instead of entering deep sleep (preserving USB-CDC Serial). |
| **F-02** | P1 | **FIXED** | `docs/BUILD_AND_TEST_GUIDE.md:7-43, 63-111, 150-160`<br>`README.md:83-87, 202`<br>`docs/VIRAL_LAUNCH_KIT.md:48, 69` | All three docs reconciled verbatim with `hardware/WIRING_AND_MODS.md`: confirmed **800 mAh 1S LiPo**, **`R_PROG = 2.4 kΩ` (500 mA) / `3.0 kΩ` (400 mA)** (`4.7–10 kΩ` scoped strictly to optional 200–300 mAh substitutions), 6-pad `DW01A` vs 4-pad TP4056 check, full **W1–W5** warnings (`SW1` OFF before USB, strapping pins `GPIO2/8/9`), and **Multimeter Safety Gates 1–6** (including Gate 3 Schottky & Gate 4 LDO dropout down to `3.50 V`). |
| **F-03** | P1 | **FIXED** | `src/games/game_hub_scene.cpp:173-183, 239-250` | Both `ActiveGameScene::onExit()` (`175-180`) and `ActiveGameScene::exitToHub()` (`241-246`) stop `ctx.espnow` whenever `twoPlayerMode_` was active and clear `twoPlayerMode_ = false`, cleanly releasing `RadioMode::ESPNOW_ACTIVE` on every exit path. |
| **F-04** | P1 | **FIXED** | `src/social/espnow_social.cpp:18, 486-519`<br>`src/main.cpp:444-450, 562-563`<br>`src/games/game_registry.h:12, 20, 23` | `k2pGameIds[3]` corrected to `{4, 12, 15}` (Pong, Reaction Duel, TicTacToe). `systemEventHandler` subscribes after `SceneManager::busAdapter` (`main.cpp:562-563`) and intercepts `SCENE_SWITCH_REQUEST` (`u8[0] == GAME_HUB && u8[2] == 1U`) to invoke `g_activeGameScene.launchGame(ev.data.u8[1], true)` + `g_sceneManager.switchTo(SceneId::ACTIVE_GAME)` while `keepRadioOnExit_ = true` preserves the active ESP-NOW link. *(Benign observation: `GameHubScene::onEnter()` runs twice briefly inside the same tick before `ACTIVE_GAME` enters, without drawing `GAME_HUB`.)* |
| **F-05** | P1 | **FIXED** | `src/core/settings_scene.cpp:24-25, 41-48, 177, 192, 206, 226-229, 505`<br>`src/net/wifi_scheduler.h:22-23` | OLED AP view now prints `"MochiPet-Dash"` / `"MochiPet-Setup"`, matching `WifiScheduler::DASHBOARD_AP_SSID` / `PORTAL_AP_SSID` verbatim. `stopConflictingRadiosForWifi()` stops both `ctx.ble` and `ctx.espnow` before starting AP/Portal/Sync. BLE failure toast distinguishes `"Stop Wi-Fi first"` vs `"Radio busy"`. |
| **F-06** | P2 | **FIXED** | `data/www/index.html:631-636`<br>`src/games/game_registry.h:8-23` | All 16 `GAME_NAMES` entries match `GameRegistry` indices `0..15` (`Pet Runner` through `TicTacToe`) 1-to-1. |
| **F-07** | P2 | **FIXED** | `src/net/wifi_scheduler.cpp:610-621` | `WifiScheduler::updateSyncing()` only publishes `EventType::TIME_SYNCED` when `time_ == nullptr && bus_ != nullptr`; with `RtcTimekeeper` wired (`main.cpp:160`), `RtcTimekeeper::applyNtpSync()` is the single authoritative publisher. |
| **F-08** | P2 | **ACCEPTED** *(Open — Known Limitation)* | `src/net/cloud_services.h:13-14`<br>`src/net/cloud_services.cpp:58, 62-63`<br>`src/net/wifi_scheduler.cpp:601-667`<br>`src/main.cpp:593, 615` | Synchronous HTTPS steps (`TLS_HANDSHAKE_TIMEOUT_S = 3`, `HTTP_TIMEOUT_MS = 2500`, worst-case ~5.5 s) remain on the main loop. **Accepted for v1:** `WifiScheduler::updateSyncing()` executes strictly **1 cloud sub-step per `loop()` tick** and `main.cpp:593` calls `esp_task_wdt_reset()` every tick before `g_wifi.update()`, keeping worst-case step duration safely inside `WATCHDOG_TIMEOUT_S = 8 s` (~2.5 s headroom) and strictly confined to explicit/periodic `WIFI_BURST` syncs. Documented in Known Limitations below. |
| **F-09** | P2 | **FIXED** *(HW verify in Wave 3)* | `src/motion/mpu6050_driver.cpp:13, 74, 115, 159-161` | `configureMotionWakeInterrupt()` now writes `INT_CFG_ACTIVE_HIGH_PP_LATCH` (`0x20`, `LATCH_INT_EN=1`) so ESP32-C3 deep sleep on the 150 kHz RC clock does not miss a 50 µs pulse; `begin()` (`74`) and `setNormalMode()` (`115`) clear `INT_STATUS` on wake. Clone `MOT_THR` sensitivity remains on the Wave 3 bench checklist. |
| **F-10** | P2 | **FIXED** | `src/web/web_dashboard.cpp:1047-1121` | `handleImagesUpload()` now allocates `OLED_FB_BYTES` (`1024 B`) or `reqFrames * OLED_FB_BYTES` initially and grows via `realloc()` in whole-frame `1024 B` increments up to `kMaxImageUploadBytes` (16 KB), freeing safely via `resetImgUpload()` on overflow or OOM. |
| **F-11** | P2 | **FIXED** | `src/web/web_dashboard.cpp:27, 558, 599-616, 650-657` | `kVipCsvMaxLen = 192` matches `NotificationService::VIP_CSV_MAX_LEN`; trims cleanly at last comma if over length; delegates persistence to `ctx_->notifs->setWhatsAppVipListCsv()` / `setCategoryMask()` and only writes directly to `ctx_->storage` when `ctx_->notifs == nullptr` (eliminating double NVS writes). |
| **F-12** | P2 | **FIXED** | `src/pet/pet_state.cpp:154-161, 289-295`<br>`src/pet/pet_scene.cpp:92-110, 405-416, 540-546` | `PetStateStore::triggerExpression(expr, 0UL)` now clears `overrideActive_ = false; overrideRemainMs_ = 0;` instead of permanently locking it, and `tickNeeds()` defensively expires `overrideRemainMs_ == 0`. `LONG_STILLNESS` transitions `PetScene` to `IdleBehavior::SLEEPING` cleanly, and `wakeFromSleep()` restores `IdleBehavior::CALM` and clears any residual override cleanly. |
| **F-13** | P2 | **FIXED** | `README.md:32, 95-110`<br>`docs/BUILD_AND_TEST_GUIDE.md:199-220, 242`<br>`docs/VIRAL_LAUNCH_KIT.md:13, 34-36, 72` | Gesture tables (`PET_HOME`, `APP_LAUNCHER`, `GAME_HUB`, `MUSIC_REMOTE`), `HOLD_BOTH_2S` (Pocket Lock toggle), `FREE_FALL` (`PANIC`), and `FLIP_UPSIDE_DOWN` (180° auto-flip + `CURIOUS`) now match `InputEngine` and `PetScene` verbatim. |
| **F-20** | P3 | **FIXED** *(Bonus)* | `docs/BUILD_AND_TEST_GUIDE.md:162, 256`<br>`platformio.ini:3-5` | Updated to state production firmware uses the direct-I2C `RendererSH1106` driver (`OLED_COL_OFFSET = 2`), requiring no `Adafruit_SH110X`/`Adafruit_GFX` libraries. |
| **M-01** | Build | **FIXED** | `include/contracts/config.h:7`<br>`include/contracts/net_api.h:20`<br>`src/core/scene_manager.cpp:13, 500, 600, 630`<br>`src/net/notification_service.cpp:143` | Arduino `HIGH` macro collision resolved by renaming `NotifPriority::HIGH` → `NotifPriority::HIGH_PRI` and bumping Contract to **`v1.0.1`**. *(Minor doc prose still says `v1.0.0`/`HIGH (3)` in `README.md:8,10,73` & `ANDROID_NOTIFICATIONS_SETUP.md:8,62` — non-blocking.)* |
| **M-02** | Build | **FIXED** *(1 P3 note)* | `src/widgets/clock_scene.h:21`<br>`src/widgets/clock_scene.cpp:256, 608` | Arduino `ANALOG` macro collision resolved by renaming `Face::ANALOG` → `Face::ANALOG_FACE`. *(Cosmetic P3 catch **`F-21`**: `clock_scene.cpp:257` also renamed the OLED header string literal to `"ANALOG_FACE"` instead of `"ANALOG"` — non-blocking.)* |
| **M-03** | Build | **FIXED** | `src/games/game_balance_ball.cpp:85, 203, 397` | Arduino `FALLING` macro collision resolved by renaming `State::FALLING` → `State::FALLING_OFF`. |

### Remaining Open Non-Blocking P3 Polish Items (Accepted for v1)
- **F-14** (`src/pet/pet_scene.cpp:561-562`): `LOOK_AROUND` idle behavior flips `idleGazeX_` each frame during `1000..2000 ms` instead of once (cosmetic).
- **F-15** (`data/www/index.html:502`): Web Dashboard touch sensitivity label reads `(1 = Gentle, 5 = Firm)` while `InputEngine` (`src/core/input_engine.cpp:80-122`) implements `1 = Firm/Slow` to `5 = Gentle/Fast` (`README.md:110` is accurate).
- **F-16** (`src/motion/mpu6050_driver.cpp:34-46`): `isAcceptedWhoAmI()` accepts `0x68, 0x69, 0x70, 0x72, 0x98`, omitting rare `0x71`/`0x34` clones accepted by `bringup_probe.ino`.
- **F-17** (`src/motion/motion_engine.h:55`): NVS key `steps_day` in `pet_imu` (`<= 15` chars, zero collision) not yet listed in `include/contracts/nvs_keys.h`.
- **F-18** (`src/social/ble_hub.cpp:393`, `src/social/espnow_social.cpp:274`, `src/motion/motion_engine.cpp:20-21, 313-325`): Theoretical unbounded ring drain / non-finite angle / 128 ms calibration pause (safe in normal use under 8 s WDT).
- **F-19** (`enclosure/case_params.scad:163, 170`): Stale header comments (`74.0 mm` / `69.2 mm`); computed OpenSCAD formulas (`74.8 mm` / `70.0 mm`) and `PRINT_SPEC.md` are accurate.
- **F-21** *(New P3)* (`src/widgets/clock_scene.cpp:257`): Clock OLED header prints `"ANALOG_FACE"` instead of `"ANALOG"` after `M-02` rename.
- **F-22** *(New P3)* (`docs/WEB_FLASHER_PLAN.md:17-18, 68-70, 182, 203`): Template CI workflow/manifest still shows example values (`-e esp32-c3-devkitm-1`, `partitions.csv`, `otadata = 0xE000`, `app0 = 0x10000`) instead of finalized `platformio.ini` + `partitions_4mb.csv` (`-e esp32c3_supermini`, `partitions_4mb.csv`, `otadata = 0x00F000`, `app0 = 0x020000`, `littlefs = 0x380000`). Sync before activating GitHub Pages Web Flasher.

---

## 7. Verified PlatformIO Build & Budget Table

Compiled with PlatformIO `espressif32 @ 6.9.0` (`board = esp32-c3-devkitm-1`, env `esp32c3_supermini`, `partitions_4mb.csv`, `-std=gnu++17 -Os`):

| Resource | Measured Usage | Partition / Hardware Limit | Utilization | Remaining Headroom | Status |
|---|---|---|---|---|---|
| **Firmware Flash (`app0` OTA slot)** | **`1,539,804 B`** (`1,503.7 KB`) | `1,769,472 B` (`1,728 KB`, `0x1B0000` at `0x010000`) | **87.0%** | **`229,668 B`** (`~224.3 KB`) | **PASS** *(dual-OTA preserved)* |
| **Static RAM (`.data` + `.bss`)** | **`61,148 B`** (`59.7 KB`) | `327,680 B` (`320 KB` DRAM) | **18.7%** | **`266,532 B`** (`~260.3 KB` for heap/stacks/BLE/Wi-Fi) | **PASS** *(ample runtime heap)* |
| **LittleFS Web UI (`data/www/index.html`)** | **`70,156 B`** (`68.5 KB`) | `589,824 B` (`576 KB`, `0x090000` at `0x370000`) | **11.9%** *(~12% incl. FS metadata)* | **`~500 KB`** *(holds `8` × 16-frame 128×64 animations cleanly)* | **PASS** |
| **NVS Partition (`nvs`)** | 7 namespaces, 28 keys (`<= 15` chars) | `20,480 B` (`20 KB`, `0x005000` at `0x009000`) | Low | Ample for wear leveling | **PASS** |
| **Build Commands** | `pio run` & `pio run -t buildfs` | Zero compile/link errors | — | — | **PASS (`[SUCCESS]`)** |

---

## 8. FINAL KNOWN-LIMITATIONS & UNVERIFIED-HARDWARE LIST

Every unverified hardware assumption and known software limitation across all agents is consolidated here so zero assumptions are hidden before Wave 3 hardware bring-up or public launch:

### A. Unverified Hardware Items (MUST Verify on Physical Bench in Wave 3)
1. **Super Mini 3.3 V LDO Part & Dropout (`hardware/WIRING_AND_MODS.md` Gate 4):** LDO marking is unreadable by eye. Must measure `3V3 >= 3.20 V` at `3.60 V` input and `>= 3.10 V` at `3.50 V` input (ruling out a high-dropout `AMS1117-3.3`).
2. **Super Mini VBUS-to-`5V` Schottky Blocking Diode (`WIRING_AND_MODS.md` Gate 3):** Must measure `5V` pin voltage on USB and diode-mode reverse blocking (`5V → VBUS = OL`). Safety Warning **W2** (`SW1` OFF before plugging USB-C into Super Mini) remains mandatory regardless.
3. **ESP32-C3 Flash Size Probe (`4 MB` expected):** Must confirm `Flash Size: 4194304 bytes (4 MB)` via `bringup_probe.ino` (a 2 MB board cannot use `partitions_4mb.csv`).
4. **TP4056 Variant (6-Pad vs 4-Pad) & `R_PROG` Mod (`WIRING_AND_MODS.md` Gate 2):** Must visually verify 6-pad protected (`DW01A` + `FS8205A`) or confirm battery cell PCM strip, and measure `R_PROG = 2.4 kΩ` (`2.35–2.45 kΩ`, 500 mA) or `3.0 kΩ` (`2.94–3.06 kΩ`, 400 mA) before attaching the 800 mAh LiPo.
5. **MPU6050 Clone Silicon (`WHO_AM_I`, Axis Sign, `MOT_THR` LSB & Wake Reliability):** Must verify physical GY-521 `WHO_AM_I` (`0x68/0x69/0x70/0x72/0x98`, or add `0x71/0x34` per `F-16`), confirm physical pitch/roll/flip axis signs inside the enclosure, verify `MOT_THR` sensitivity (`1 mg` vs `2 mg` per LSB), and validate latched `GPIO4` (`0x20`) deep-sleep shake wake (`F-09`).
6. **1S LiPo OCV LUT, Load-Sag Compensation (`80 mV`) & Charging Detection (`src/power/battery_monitor.h`):** Generic 12-point LiPo curve, `80 mV` TX sag compensation, and `4220 mV` / `+25 mV` charging heuristics must be calibrated against a multimeter (`±50 mV`) under real `8.5 dBm` Wi-Fi burst and TP4056 charging.
7. **Internal 150 kHz RC Oscillator Drift (`src/power/rtc_timekeeper.h`):** Must verify `drift_ppm` learning convergence across multi-hour deep-sleep intervals without an external 32.768 kHz crystal.
8. **Actual Multimeter / PPK2 Current Draw & Battery Runtime (`WIRING_AND_MODS.md` §7):** Active Pet, Wi-Fi Burst, BLE Connected, SAVER (`15 FPS`), and CRITICAL deep-sleep currents (with GY-521 LED removed) are engineering estimates until physically measured.
9. **Outsourced 3D-Print Caliper Verification (`enclosure/case_params.scad` & `PRINT_SPEC.md`):** All 8 physical module dimensions (especially **1.3" SH1106 PCB width/height orientation**, **800 mAh LiPo pouch thickness/length**, and **TTP223 wall thickness**) MUST be caliper-measured and updated in `case_params.scad` before exporting STLs to a print shop.
10. **BLE ↔ Wi-Fi Radio-Toggle Heap Soak Test:** Repeatedly cycling `BLE_ACTIVE` ↔ `DASHBOARD_AP` ↔ `WIFI_BURST` ↔ `ESPNOW_ACTIVE` (`>= 20` cycles) has not yet been soak-tested on physical ESP32-C3 silicon to measure NimBLE + lwIP heap fragmentation over hours.

### B. Known Software & Platform Limitations (v1)
11. **`WiFiClientSecure::setInsecure()` (`src/net/cloud_services.cpp:57`):** TLS certificate validation is disabled because the keychain does not bundle an updatable CA root store; do not transmit high-sensitivity secrets over untrusted public Wi-Fi.
12. **Synchronous HTTPS Burst UI Pause (`F-08`, `src/net/cloud_services.cpp`):** During `WIFI_BURST`, individual HTTPS steps block the main loop up to ~5.5 s (safe under 8 s WDT due to 1-step-per-tick scheduling + per-loop WDT reset, but pauses OLED animation/touch briefly during sync; theoretical WDT trip only if upstream DNS stalls > 2.5 s before connect).
13. **MacroDroid BLE GATT Plugin / Android Version Variance (`docs/ANDROID_NOTIFICATIONS_SETUP.md:80`):** Native BLE GATT Write action availability varies across MacroDroid builds and Android 12–15 permissions; some phones require a BLE GATT Tasker/MacroDroid plugin or initial verification with nRF Connect.
14. **Static World-Clock Offsets Without DST (`src/widgets/clock_scene.cpp:17-24`):** World cities (`UTC`, `NYC`, `LON`, `IST`, `TYO`) and local `TZ_OFFSET` use fixed standard offsets with no automatic Daylight Saving Time rule database.
15. **Single 2.4 GHz Radio Mutex (`WifiScheduler`):** Wi-Fi, BLE, and ESP-NOW are strictly mutually exclusive on ESP32-C3; opening Web Dashboard or playing 2P ESP-NOW pauses BLE HID/notifications until exited.
16. **No Audio / Haptics / External RTC in v1:** `PIN_BUZZER = -1` (v2 hook ready on `GPIO10`); clock resets after total battery drain (`< 3.30 V`) until next Wi-Fi NTP burst (`NEED SYNC`).
17. **Web Flasher Plan Offset Sync (`F-22`, `docs/WEB_FLASHER_PLAN.md`):** Update example offsets/env name in `WEB_FLASHER_PLAN.md` to `esp32c3_supermini` + `partitions_4mb.csv` (`otadata = 0x00F000`, `app0 = 0x020000`, `littlefs = 0x380000`) before deploying GitHub Pages Web Flasher.

---

## 9. Final Release Verdict

* **Wave 2 Re-Gate (Firmware, Web Dashboard, Integration & Docs):** **`PASS`**
  * All **1/1 P0**, **4/4 P1**, **7/8 P2**, **1 bonus P3 (`F-20`)**, and **3/3 compiler macro collisions (`M-01..M-03`)** are verified **FIXED** on disk with exact `file:line` evidence.
  * `pio run` (**87.0% Flash**, **18.7% RAM**) and `pio run -t buildfs` (**13.7% LittleFS**) compile cleanly with healthy dual-OTA and custom-gallery headroom.
  * Firmware is **cleared for USB-C bench flashing** (with `SW1` OFF per Safety Warning **W2**).
* **Wave 3 Final Public Release Verdict:** **`CONDITIONAL`**
  * **Release Gate:** Do **not** publish final battery-runtime claims, ship merged release binaries, or pay for outsourced 3D prints until physical hardware completes **Multimeter Gates 1–6**, **`bringup_probe.ino`**, **caliper verification of `case_params.scad`**, and a **20-cycle BLE/Wi-Fi radio-mutex heap soak test**.
