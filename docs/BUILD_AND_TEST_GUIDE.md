# 🛠️ Hardware Build, Bring-Up & Test Guide

Follow this guide **in exact order**—starting with the **W1–W5 mandatory safety rules**, **TP4056 6-pad check & `R_PROG` mod**, **Multimeter Safety Gates 1–6**, and **Arduino IDE `bringup_probe.ino` verification**—before flashing production firmware or sealing your keychain enclosure. For the full ASCII schematic and power budget table, see [`hardware/WIRING_AND_MODS.md`](../hardware/WIRING_AND_MODS.md).

---

## 🛑 Mandatory Safety Warnings (W1–W5 — Read Before Applying Power!)

| ID | Safety Warning | Mandatory Action |
|---|---|---|
| **W1** | **LiPo Charge Current & Protection (TP4056)** | Stock TP4056 modules ship at **1.0 A** (`R_PROG = 1.2 kΩ`), which exceeds safe charge rates for the confirmed **800 mAh 1S LiPo**. You **MUST** replace `R_PROG` with **`2.4 kΩ` (500 mA)** or **`3.0 kΩ` (400 mA, 0.5C)** *(use `4.7–10 kΩ` only if substituting a smaller 200–300 mAh cell)* and verify over-discharge/short protection (**6-pad `DW01A` board** or a built-in PCM strip on the battery). |
| **W2** | **No Simultaneous USB-C + Battery Switch ON (Back-Feed Hazard)** | **NEVER plug USB-C into the ESP32-C3 Super Mini while the Main Slide Switch (`SW1`) is ON**, and **NEVER** plug USB cables into both the Super Mini and TP4056 simultaneously. Always pass **Gate 3** (VBUS-to-`5V` Schottky blocking diode check) and **always flip `SW1` OFF before plugging USB-C into the Super Mini to flash or monitor firmware**. |
| **W3** | **OLED Pinout Reversal Hazard (`VCC - GND - SCL - SDA`)** | The confirmed 1.3" SH1106 pin order is **`VCC - GND - SCL - SDA`** (Pin 1 = `VCC`, Pin 2 = `GND`), which is the **reverse** of many 0.96" SSD1306 boards (`GND - VCC - SCL - SDA`). Reversing `VCC` and `GND` destroys the OLED charge-pump IC in milliseconds. Always inspect the PCB silkscreen before applying power. |
| **W4** | **ESP32-C3 ADC 3.3 V Maximum Input Limit** | ESP32-C3 pins are **NOT 5 V tolerant**; direct `VBAT` (up to `4.20 V`) will damage `GPIO0`. You **MUST** wire the 1:1 divider (`220 kΩ / 220 kΩ` + `100 nF` ceramic cap) and verify the midpoint reads **`<= 2.10 V`** on your multimeter (**Gate 5**) **before** soldering the sense wire to `GPIO0`. |
| **W5** | **Strapping Pins, LiPo Polarity & Thermal Care** | Leave ESP32-C3 boot strapping pins (**`GPIO2`, `GPIO8`, `GPIO9`**) completely unconnected. Always verify LiPo lead polarity (`+` Red → `B+`, `-` Black → `B-`) with a multimeter (**Gate 1**) before soldering — reverse polarity destroys the TP4056 instantly and is a fire hazard. Never short, puncture, or overheat LiPo tabs. |

---

## ⚠️ Phase 0: Mandatory Hardware Mods (Do Before Soldering Power!)

### 1. TP4056 Variant Check (6-Pad Protected vs 4-Pad Unprotected) & `R_PROG` Mod — **CRITICAL LiPo Safety (W1)**

#### A. Identify Your TP4056 Board First
Inspect the output end (opposite the USB-C charging port) and count the ICs:

| Feature | **6-Pad Protected TP4056 (RECOMMENDED)** | **4-Pad Unprotected TP4056 (CAUTION)** |
|---|---|---|
| **Solder Pads** | 6 pads: `IN+`, `IN-` (USB end) + **`B+`, `B-`, `OUT+`, `OUT-`** | 4 pads: `IN+`, `IN-` (USB end) + **`B+`, `B-` ONLY** |
| **ICs on PCB** | **3 ICs:** `TP4056` (8-pin) + **`DW01A`** (6-pin protection) + **`FS8205A`** (8-pin dual MOSFET) | **1 IC:** `TP4056` (8-pin) only |
| **Over-Discharge / Short Protection** | **Built-in** (cuts `OUT-` at ~2.4–2.5 V and on short circuit) | **NONE on charger board** |
| **Wiring Rule** | LiPo → `B+`/`B-`; `SW1` & ESP32 → **`OUT+`/`OUT-`** *(if `OUT` reads `0 V` after first solder, plug USB into TP4056 for 1 s to wake the DW01A latch)* | **Only safe if your 800 mAh LiPo has its own built-in PCM protection PCB** (yellow Kapton strip at battery tabs with tiny 6-pin + 8-pin ICs). Otherwise, replace with a 6-pad protected TP4056 before use! |

#### B. Replace TP4056 `R_PROG` (`R3`, Pin 2 to `GND`)
Standard TP4056 USB-C charger boards ship with **`R_PROG = 1.2 kΩ`**, which forces **`1000 mA` (1 A)** charge current (`1.25C` on an 800 mAh cell — unsafe!). Replace the tiny SMD `R_PROG` resistor connected to **TP4056 Pin 2 (`PROG`)** using `I_CHG (mA) ≈ 1200 / R_PROG (kΩ)`:

| Cell Capacity | Target Charge Current | C-Rate | Recommended `R_PROG` | Recommendation |
|---|---|---|---|---|
| **800 mAh 1S LiPo** *(Confirmed Baseline)* | `1000 mA` *(stock)* | `1.25 C` | `1.2 kΩ` (`122`) | **UNSAFE — DO NOT USE** |
| **800 mAh 1S LiPo** *(Confirmed Baseline)* | **`500 mA`** | **`0.625 C`** | **`2.4 kΩ`** *(or two `1.2 kΩ` in series)* | **Recommended (fast & safe, ~2.0 h)** |
| **800 mAh 1S LiPo** *(Confirmed Baseline)* | **`400 mA`** | **`0.50 C`** | **`3.0 kΩ`** *(or `2.7 kΩ` = 444 mA / `3.3 kΩ` = 364 mA)* | **Best for battery longevity & lowest heat (~2.3 h)** |
| *Optional Substitution: 200–300 mAh cell* | *`120–250 mA`* | *`0.5–0.8 C`* | *`4.7–10 kΩ`* | *Use ONLY if substituting a smaller 200–300 mAh LiPo* |

> 🛑 **Never charge the 800 mAh LiPo with the stock `1.2 kΩ` resistor.** Verify `R_PROG` resistance (`2.35–2.45 kΩ` or `2.94–3.06 kΩ`) from TP4056 Pin 2 to `GND` in **Gate 2** before connecting the battery.

### 2. GY-521 (MPU6050) Power LED Mod — **Battery Saver**
The GY-521 breakout includes a bright always-on green power LED that wastes **`~1–3 mA` continuously** (`[UNVERIFIED — measure on your specific GY-521 module]`), which dominates deep-sleep drain.
- Locate the green LED (or its adjacent `1 kΩ` / `2.2 kΩ` series resistor) on the GY-521 board.
- Carefully desolder/remove the LED or resistor with a fine-tip soldering iron. The MPU6050 functions identically with drastically lower standby draw.

### 3. TTP223 Capacitive Touch Module Jumpers
Leave solder pads **`A`** and **`B`** **OPEN (unbridged)** on both TTP223 modules:
- `A = Open, B = Open` → **Active-HIGH, Momentary** output (required by `IInputService` and RTC wake on `GPIO1` / `GPIO3`).
- Optional: remove each TTP223's tiny onboard indicator LED to save power and prevent light bleed inside the enclosure.

### 4. Battery ADC 1:1 Voltage Divider (`GPIO0`)
ESP32-C3 ADC pins are **3.3 V max** and linear up to ~2.5 V at `11 dB` attenuation. Never wire `VBAT` (`4.20 V` full charge) directly to `GPIO0`!
- Build a **1:1 divider** using **`220 kΩ` (top, `VBAT → GPIO0`)** and **`220 kΩ` (bottom, `GPIO0 → GND`)** — or `100 kΩ / 100 kΩ` if `220 kΩ` is unavailable.
- Add a **`100 nF` ceramic capacitor** from `GPIO0` to `GND` right next to the ESP32-C3 pin to stabilize ADC sampling impedance.
- At `4.20 V` full charge, `GPIO0` sees **`<= 2.10 V`** (safe & well inside linear range; `220 kΩ + 220 kΩ` draws only `~9.5 µA`).

---

## 🔌 Phase 1: Confirmed Pinout & Multimeter Safety Checks

### Confirmed Wiring Map ([`include/contracts/config.h`](../include/contracts/config.h) v1.0.1)

| ESP32-C3 Super Mini Pin | Connected To | Signal / Notes |
|---|---|---|
| **`GPIO0`** (`ADC1_CH0`) | Battery 1:1 Divider midpoint (`220k/220k` + `100nF`) | `<= 2.10 V @ 4.20 V` |
| **`GPIO1`** (RTC wake) | Left TTP223 `I/O` | Active-HIGH (`PIN_TOUCH_L`) |
| **`GPIO3`** (RTC wake) | Right TTP223 `I/O` | Active-HIGH (`PIN_TOUCH_R`) |
| **`GPIO4`** (RTC wake) | GY-521 `INT` | Active-HIGH motion interrupt (`PIN_MPU_INT`) |
| **`GPIO6`** | SH1106 `SDA` **+** GY-521 `SDA` | Shared I2C Data (`400 kHz` / `100 kHz` fallback) |
| **`GPIO7`** | SH1106 `SCL` **+** GY-521 `SCL` | Shared I2C Clock (⚠️ check OLED pin order: `VCC-GND-SCL-SDA`!) |
| **`3V3`** | SH1106 `VCC`, GY-521 `VCC`, TTP223 L/R `VCC` | Clean 3.3 V regulated rail |
| **`GND`** | All module `GND`s, divider bottom, `100nF` cap, TP4056 `OUT-` | Common star ground |
| **`5V` / Power Switch (`SW1`)** | Mini Slide Switch `SW1` `COM` (from TP4056 `OUT+`) + top of `220 kΩ` divider | Feeds onboard 3.3 V LDO (never connect raw LiPo to `3V3`). **Flip `SW1` OFF before plugging USB-C into Super Mini (W2)!** |
| **`GPIO2`, `GPIO8`, `GPIO9`** | **Leave UNCONNECTED** | ESP32-C3 ROM boot strapping pins (W5) |

> ⚠️ **OLED Pinout Trap (W3):** Your confirmed 1.3" SH1106 pin order is **`VCC - GND - SCL - SDA`**, whereas many 0.96" SSD1306 modules use `GND - VCC - SCL - SDA`. Always read the silkscreen on your exact OLED PCB before applying power!

### Mandatory Pre-Power Multimeter Safety Gates (Gates 1–6 — Run in Order!)

**Do NOT apply battery power or attach all modules at once.** Pass every gate below with your multimeter before proceeding to Phase 2 (matches [`hardware/WIRING_AND_MODS.md`](../hardware/WIRING_AND_MODS.md) §4):

1. **Gate 1 — LiPo Cell Health & Polarity (W5):**
   - Measure the 800 mAh LiPo leads in **DC Volts (20 V)**.
   - **PASS:** Positive **`+3.50 V` to `+4.22 V`** (red probe on red wire, black on black). If negative (`-`), mark true polarity immediately; if `< 3.00 V`, do not force-charge unattended.
2. **Gate 2 — TP4056 `R_PROG` & Short Check (W1):**
   - With **no USB and no battery** attached, measure **Ohms (20 kΩ)** from **TP4056 Pin 2 (`PROG`)** to **`GND` (`IN-` / `B-`)**.
   - **PASS:** **`2.35–2.45 kΩ`** (500 mA) or **`2.94–3.06 kΩ`** (400 mA) — NOT `~1.20 kΩ`! Confirm **Continuity** between `OUT+` and `OUT-` is open (no steady beep).
3. **Gate 3 — Super Mini VBUS-to-`5V` Schottky Blocking Diode Check (W2):**
   - Leave the Super Mini **standalone** (nothing wired) and plug USB-C into your PC. Measure **DC Volts** from Super Mini **`5V` pin** to `GND`:
     - **`4.50 V – 4.85 V`:** Good sign — a Schottky diode (~0.25–0.40 V drop) is likely present between USB VBUS and `5V`.
     - **`4.95 V – 5.15 V`:** Caution — `5V` may be tied directly to USB VBUS with **NO blocking diode!**
   - Confirm with **USB UNPLUGGED** in **Diode Mode** (if pads are accessible): forward (`VBUS → 5V`) `0.15–0.40 V`, reverse (`5V → VBUS`) **`OL` (open)**.
   - **Mandatory Rule (W2 — Regardless of Result):** **No simultaneous USB-C + battery switch ON.** Always slide **`SW1` OFF** before plugging USB-C into the Super Mini to flash firmware, and never plug USB cables into both the Super Mini and TP4056 simultaneously.
4. **Gate 4 — Super Mini LDO Dropout Test down to `3.5 V` (`[UNVERIFIED LDO PART]`):**
   - Because the LDO marking on the 16-pin black Super Mini is unreadable by eye, verify it is a true low-dropout regulator (`ME6211` / `RT9013` / `XC6206`) and **NOT** a high-dropout `AMS1117-3.3` (~1.1 V dropout, which browns out below ~4.1 V):
   - Flash `bringup_probe.ino` over USB first (with `SW1` OFF). Unplug USB, then power the Super Mini **`5V` pin** from your LiPo (via TP4056 `OUT+` + `SW1`) or a variable bench supply and measure the **`3V3` pin**:
     - At `5V` input = `4.10–4.20 V`: `3V3` should read **`3.25 V – 3.35 V`**.
     - At `5V` input = `3.60 V` (simulate from a 4.2 V cell with one temporary 1N4007/1N4148 silicon diode in series, ~0.6 V drop) down to **`3.50 V`**:
       - **PASS (True LDO):** `3V3` reads **`>= 3.20 V`** at `3.60 V` input and **`>= 3.10 V`** at `3.50 V` input.
       - **FAIL (High-dropout LDO):** `3V3` drops **`< 3.00 V`** at `3.70–3.80 V` input or brownout-resets. **STOP** and replace/bypass with an external low-dropout 3.3 V LDO (`ME6211C33` / `RT9013`, 500 mA preferred).
5. **Gate 5 — Battery Voltage Divider Midpoint Check (W4):**
   - Wire `220 kΩ` (top, switched `VBAT`) + `220 kΩ` (bottom, `GND`) + `100 nF` cap with the sense wire **DISCONNECTED from `GPIO0`**. Turn `SW1` **ON** and measure midpoint to `GND`:
   - **PASS:** **`VBAT / 2 ± 2%`** and **strictly `<= 2.10 V`** at `4.20 V` full charge. Turn `SW1` **OFF**, then solder midpoint to `GPIO0`.
6. **Gate 6 — Final Continuity & Idle Logic Levels (W3):**
   - With **`SW1` OFF and USB unplugged**: confirm `3V3` to `GND` and `5V` to `GND` are **NOT** shorted (`> 50 Ω`, no steady beep); confirm OLED Pin 1 (`VCC`) → `3V3`, Pin 2 (`GND`) → `GND`, `GPIO6` → both `SDA`, `GPIO7` → both `SCL` (no `SDA`/`SCL` short).
   - Once powered ON (USB with `SW1` OFF, or LiPo with USB unplugged): confirm `3V3` reads **`3.25–3.35 V`**, and resting logic levels on `GPIO1` (`TOUCH_L`), `GPIO3` (`TOUCH_R`), and `GPIO4` (`MPU_INT`) read **`~0 V` (LOW)**, jumping to **`~3.3 V` (HIGH)** when touched/shaken.

---

## 🧪 Phase 2: Flash `bringup_probe.ino` First (Arduino IDE)

Before compiling the full PlatformIO firmware, run the **zero-dependency diagnostic probe** [`hardware/bringup_probe/bringup_probe.ino`](../hardware/bringup_probe/bringup_probe.ino) to verify every wire and chip in isolation.

> 🛑 **Safety Reminder (W2):** Keep **`SW1` OFF** whenever USB-C is plugged into the ESP32-C3 Super Mini! While `SW1` is OFF, the battery divider is unpowered so `bringup_probe.ino` will safely report `[DIV_OPEN]` on `GPIO0` — test battery voltage in Gate 5 with your multimeter (and on battery-only power with USB unplugged).

### 1. Arduino IDE Settings
1. Open `hardware/bringup_probe/bringup_probe.ino` in **Arduino IDE** (with Espressif ESP32 board package `v2.0.17` installed).
2. Configure **Tools** menu:
   - **Board:** `ESP32C3 Dev Module`
   - **USB CDC On Boot:** **`Enabled`** *(CRITICAL — Serial Monitor stays silent over native USB if disabled!)*
   - **Upload Speed:** `921600` *(drop to `460800` if upload stalls)*
   - **Port:** Select your ESP32-C3 COM port
3. Click **Upload** (if upload fails to sync, hold **BOOT**, tap **RST**, release **BOOT**, and click Upload again).
4. Open **Serial Monitor** at **`115200 baud`** and type **`r`** + Enter to re-run the full report anytime.

### 2. Expected `bringup_probe.ino` Pass Criteria

Verify every line of output against this checklist:

- [ ] **Chip & Flash Size:** Reports `ESP32-C3`, `160 MHz`, and **`Flash Size: 4194304 bytes (4 MB)`** (no `[WARN] Flash < 4 MB!`).
- [ ] **I2C Bus Scan (`400 kHz`):** Finds **both**:
  - `0x3C` (or `0x3D`) — `SH1106 OLED`
  - `0x68` (or `0x69`) — `MPU6050 IMU`
  - *(If it fell back to `100 kHz`, shorten I2C wires or inspect solder joints.)*
- [ ] **SH1106 OLED Test Pattern:** Look at the physical glass:
  - Crisp **1-pixel outer border** along all 4 edges (no shifted garbage column on left/right — proves `OLED_COL_OFFSET = 2`).
  - **Solid 6x6 square** in the **top-left** corner (proves orientation).
  - Clean **8x8 checkerboard** filling the interior.
- [ ] **MPU6050 `WHO_AM_I` & Accelerometer:**
  - `WHO_AM_I` prints `0x68` (authentic) or `0x70`/`0x71`/`0x72`/`0x98`/`0x34` (accepted clone) — **NOT** `0x00` or `0xFF`.
  - Live telemetry shows resting vector magnitude **`|a| ≈ 0.95g – 1.05g`**, and axes respond smoothly when you tilt the board.
  - Giving the board a crisp shake flips **`INT=1(*)`** on `GPIO4`.
- [ ] **Capacitive Touch Pads:**
  - Resting: `TL=0(.) TR=0(.)`.
  - Touch Left pad: `TL=1(*)`. Touch Right pad: `TR=1(*)`.
- [ ] **Battery ADC (`GPIO0`):**
  - While USB-only (`SW1` OFF per W2): safely reports `[DIV_OPEN]` (`~0 mV`).
  - Under battery power (USB unplugged, `SW1` ON — verify via `PET_HOME` stats / Gate 5): `ADC` reads **`<= 2100 mV`** (no `[WARN:ADC>2.15V!]`) and `VBAT` matches your multimeter measurement within **`±50–100 mV`**.

> ✅ **Gate Passed!** Do not proceed to Phase 3 until all 6 probe items pass cleanly.

---

## 🚀 Phase 3: Flash Production Firmware & LittleFS (PlatformIO)

> 🛑 **Safety Reminder (W2):** Always flip **`SW1` OFF** before plugging USB-C into the ESP32-C3 Super Mini to flash firmware or open Serial Monitor!

Production firmware uses **PlatformIO** (`[env:esp32c3_supermini]`, `espressif32 @ 6.9.0`, `esp32-c3-devkitm-1`, Arduino-ESP32 `v2.0.17`, ESP-IDF `4.4.7`, `ArduinoJson ^7.2.0`, `NimBLE-Arduino 1.4.2`, Contract **`v1.0.1`**, plus the custom zero-overhead direct-I2C `RendererSH1106` display driver with `OLED_COL_OFFSET = 2`).

### 1. Build Firmware & Verify Resource Pass Criteria
```bash
pio run
```

Confirm the PlatformIO build output matches these **verified baseline pass criteria** (`partitions_4mb.csv`):

| Build Artifact / Resource | Verified Baseline | Pass Criterion / Notes |
|---|---|---|
| **Firmware Flash (`app0` OTA slot at `0x010000`)** | **`1,538,842 / 1,769,472 B` (`87.0%`)** | Must fit inside `0x1B0000` (`1,769,472 B`) with ~225 KB OTA headroom |
| **Static RAM (`327,680 B` total)** | **`61,148 / 327,680 B` (`18.7%`)** | Leaves ~260 KB dynamic heap (Wi-Fi & BLE strictly mutually exclusive) |
| **LittleFS Image (`littlefs.bin` at `0x370000`)** | **`576 KB` (`0x090000` = `589,824 B`) partition** | `data/www/index.html` is **`70,156 B`** (~11.9% of 576 KB; ~500 KB free for custom `128×64` images/animations) |

### 2. Upload Firmware to ESP32-C3
```bash
pio run -t upload
```

### 3. Upload LittleFS Web Dashboard (`data/www/`) — **Do Not Skip!**
The on-device Pixel Studio, Custom Image Gallery uploader, and WhatsApp VIP Contact Editor live in LittleFS (`littlefs.bin`, **576 KB** at offset **`0x370000`**):
```bash
pio run -t uploadfs
```

### 4. Inspect First-Boot Serial Logs
```bash
pio device monitor -b 115200
```
Confirm clean initialization:
- Storage (`NVS` + `LittleFS`) mounted cleanly
- `SH1106` renderer active (`128x64`)
- `MPU6050` initialized (clone-tolerant `WHO_AM_I` logged)
- Battery voltage & power tier (`NORMAL`) printed
- Zero watchdog resets (`8s` WDT) or I2C timeouts

---

## ✅ Phase 4: Full Functional Test Checklist

Run through this end-to-end QA checklist after flashing:

### Display, Touch & Motion
- [ ] **OLED Smoothness:** Pet animations run smoothly at `30 FPS` (`NORMAL` tier) with zero screen tearing or column shift.
- [ ] **All 10 Touch Gestures (Verified Against `InputEngine` / `PetScene` / `GameHubScene` / `MusicScene`):**

  | Gesture | Timing (Sens `3` Default) | `PET_HOME` | `APP_LAUNCHER` | `GAME_HUB` / `ACTIVE_GAME` | `MUSIC_REMOTE` |
  |---|---|---|---|---|---|
  | **`TAP_L`** | Short tap Left (`GPIO1`) | Head-pat (hearts + happiness) | Prev item *(Popup: Dismiss)* | Hub: Prev (`-1`) / Pause: Up / Game Over: Toggle | Prev Track (`\|< PREV`) |
  | **`TAP_R`** | Short tap Right (`GPIO3`) | Feed snack (`+15` hunger + crumbs) | Next item *(Popup: Dismiss)* | Hub: Next (`+1`) / Pause: Down / Game Over: Toggle | Next Track (`>\| NEXT`; Start BLE if OFF) |
  | **`DOUBLE_TAP_L`** | 2× Left (`<= 280 ms`) | Toggle Quick Stats Bar | *(Unused)* | Hub: Launch **2P ESP-NOW** (`2P` games) / Pause: Resume | Volume Down (`VOL -`) |
  | **`DOUBLE_TAP_R`** | 2× Right (`<= 280 ms`) | Open App Launcher | Open / Select | Hub: Launch Solo (1P) / Pause & Game Over: Confirm | Volume Up (`VOL +`) |
  | **`CHORD_BOTH`** | L + R (`<= 115 ms` sync) | Cycle Hat *(wraps to next Species)* | Open / Select *(Popup/Inbox: Dismiss)* | Hub: Launch Solo (1P) / Pause & Game Over: Confirm | Play/Pause (`> PLAY` / `\|\| PAUSE`; Start BLE if OFF) |
  | **`LONG_PRESS_L`** | Hold Left (`~600 ms`) | Open App Launcher | Back to Pet Home | Hub & Game Over: Back / Playing: **Pause Menu** | Back to App Launcher |
  | **`LONG_PRESS_R`** | Hold Right (`~600 ms`) | Open Settings | Open / Select *(Inbox: Dismiss)* | In-game: varies by game | Volume Up (`VOL +`) |
  | **`SWIPE_L_TO_R`** | Quick L→R (`< 330 ms`) | Quick jump to Clock (`CLOCK`) | Next item | Hub: Jump `-4` / Game Over: Toggle | *(Unused)* |
  | **`SWIPE_R_TO_L`** | Quick R→L (`< 330 ms`) | Quick jump to Game Hub (`GAME_HUB`) | Prev item | Hub: Jump `+4` / Game Over: Toggle | *(Unused)* |
  | **`HOLD_BOTH_2S`** | Hold L + R (`~2.0 s`) | **Global Pocket Lock Toggle** (`POCKET LOCKED` / `UNLOCKED`) | Global Pocket Lock Toggle | Global Pocket Lock Toggle | Global Pocket Lock Toggle |

- [ ] **IMU Calibration:** Run **Settings → Calibrate IMU** on a flat surface; verify pitch/roll read `~0°`.
- [ ] **Motion Reactions (`PetScene`):** Verify:
  - Pick up (`PICKUP` → `EXCITED` + bounce + stars)
  - Shake light/hard (`SHAKE_LIGHT` / `SHAKE_HARD` → `DIZZY` + wobble) and spin (`SPIN` → `DIZZY`)
  - Quick drop-catch (`FREE_FALL` → **`PANIC`** + wobble + sweat drops)
  - Flip upside down (`FLIP_UPSIDE_DOWN` → **180° screen auto-flip + `CURIOUS`**) and flip upright (`FLIP_UPRIGHT` → upright restore + `HAPPY`)
  - Gentle rock (`GENTLE_ROCK` → `SLEEPY` + `ZZZ`), long stillness (`LONG_STILLNESS` → `ASLEEP`), and walk 500-step milestone (`STEP_INCREMENT` → `PROUD` + `+10c`)

### Living Pet & 16 Mini-Games
- [ ] **Pet State Persistence:** Feed pet, earn coins, switch species/hat, reboot ESP32-C3 → confirm stats/coins/hat persist from NVS (`pet_state`).
- [ ] **Game Hub (16 Games):** Launch touch-controlled, tilt-controlled, and shake-controlled games; verify coin payout and high-score persistence (`pet_scores` `g00`..`g15`).

### BLE Hub & Priority Android Notifications
- [ ] **BLE Media Remote:** Pair `MochiPet` on Android → verify Play/Pause, Next, Prev, Vol+, Vol- work natively on Spotify/YouTube Music.
- [ ] **BLE GATT Priority Queue:** Using **nRF Connect** or **MacroDroid** (`6E400001-...` / `6E400002-...`):
  - Send `CALL|Mom|555-0192` → persistent Priority 1 Call banner appears until dismissed.
  - Add `Sarah` to Web Dashboard `wa_vip` → send `WA|Sarah|Hi!` (pops up!) vs. `WA|RandomGroup|Spam` (silently blocked while `NOTIF_BIT_WA_OTHER` is OFF!).
  - Send `MAIL|GitHub|Merged` → Priority 3 Email banner appears.
  - Send `APP|Calendar|Meeting` → Priority 4 App banner appears.
  - Send `TRACK|Daft Punk - One More Time` → track title appears on `MUSIC_REMOTE`.

### Web Dashboard, Pixel Studio & Wi-Fi Sync
- [ ] **Web Dashboard Access:** Start Web Dashboard from Settings → open IP on phone browser (verifies LittleFS `uploadfs` succeeded).
- [ ] **Pixel Studio → Custom Gallery:** Draw or upload a `128x64` custom image → verify it saves to LittleFS (`/custom/<name>.bin`) and renders cleanly in `CUSTOM_GALLERY`.
- [ ] **Wi-Fi Burst Sync:** Save home Wi-Fi credentials → trigger Burst Sync → confirm NTP time syncs (clears `NEED SYNC`) and Open-Meteo weather snapshot loads.
- [ ] **Radio Mutex Check:** Switch between `DASHBOARD_AP` → `BLE_ACTIVE` → `ESPNOW_ACTIVE` → verify clean transitions with zero crashes or brownouts.

### Power & Sleep *(Physical Bench Measurements `[UNVERIFIED — verify on hardware]`)*
- [ ] **Pocket Lock (`HOLD_BOTH_2S`):** Hold L + R for `~2.0 s` → confirm `POCKET LOCKED` toast + padlock icon appear and all single/double/chord/swipe gestures are blocked until unlocked with another `HOLD_BOTH_2S`. *(Note: `HOLD_BOTH_2S` toggles Pocket Lock, not deep sleep.)*
- [ ] **Sleep & Wake:** Verify idle sleep (`LONG_STILLNESS` / auto-sleep) and `CRITICAL`/`HIBERNATE` deep sleep → wake cleanly via Touch L (`GPIO1`), Touch R (`GPIO3`), or shake (`MPU_INT` on `GPIO4`).
- [ ] **Power Tiers:** Verify `SAVER` (`<= 30%`, `15 FPS`), `CRITICAL` (`<= 15%`, 4s clock+battery peek), and `HIBERNATE` (`<= 3%` or `<= 3.30 V`, NVS flush + goodbye).
- [ ] **Bench Current Draw `[UNVERIFIED — verify on hardware]`:** Measure active OLED+MCU, BLE idle, Wi-Fi burst peak, and deep-sleep current on the confirmed **800 mAh 1S LiPo** with a multimeter/PPK2 (bridging `SW1` per [`hardware/WIRING_AND_MODS.md`](../hardware/WIRING_AND_MODS.md) §7) before publishing final battery runtime claims.

---

## 🩺 Phase 5: Troubleshooting Table

| Symptom | Likely Cause | Fix |
|---|---|---|
| **No Serial Monitor output on USB-C** | `USB CDC On Boot` disabled, or charge-only USB cable | Enable `USB CDC On Boot: Enabled` in Arduino IDE (or `ARDUINO_USB_CDC_ON_BOOT=1` in `platformio.ini`); swap to a verified data cable. |
| **Upload fails (`Failed to connect to ESP32-C3`)** | Board not in ROM download mode | Hold **BOOT**, tap **RST**, release **BOOT**, then run upload. Try lower upload speed (`460800`). |
| **OLED stays black, not in I2C scan** | Swapped `VCC`/`GND` or `SCL`/`SDA` on SH1106 | Check OLED silkscreen (`VCC-GND-SCL-SDA`), verify `3.3 V` across OLED `VCC`/`GND`, confirm `SDA=GPIO6`, `SCL=GPIO7`. |
| **OLED shows 2-pixel vertical snow/garbage on right edge** | Wrong driver (SSD1306 instead of SH1106) or missing column offset | Production uses the direct-I2C `RendererSH1106` driver with `OLED_COL_OFFSET = 2`. Verify with `bringup_probe.ino` border test. |
| **MPU6050 missing or `WHO_AM_I = 0x00 / 0xFF`** | Loose solder joint, `AD0` floating/pulled HIGH (`0x69`), or bus hung | Check `3V3`/`GND`/`SDA`/`SCL` on GY-521; tie `AD0` to `GND` for `0x68` (or let probe auto-detect `0x69`). |
| **`bringup_probe.ino` falls back to `100 kHz` I2C** | Long breadboard wires or weak pull-ups | Keep I2C wires `< 8 cm` twisted/tidy; verify GY-521 + OLED onboard pull-ups aren't missing (`2.2k–4.7k` total to `3V3`). |
| **Touch pad stuck at `1` (`HIGH`) constantly** | TTP223 `B` pad bridged (toggle mode) or pad touching metal/battery | Ensure `A` & `B` pads are open; keep TTP223 antenna pad away from LiPo pouch/ground planes; power-cycle to auto-recalibrate TTP223. |
| **ADC prints `[DIV_OPEN]` or `VBAT` way off** | Missing resistor/ground on divider, or wrong resistor ratio | Measure `GPIO0` with multimeter; confirm equal `220k / 220k` (or `100k / 100k`) resistors and solid `GND` connection. |
| **Random reboot when starting Wi-Fi / Web Dashboard** | Brownout from weak USB port, thin battery wires, or missing `8.5 dBm` TX cap | Use short, thick power wires (`24–26 AWG`), verify `WIFI_MAX_TX_POWER_QDBM = 34` (`8.5 dBm`), and ensure LiPo is charged `> 3.7 V`. |
| **Web Dashboard shows `404` / blank page** | LittleFS image was not flashed | Run **`pio run -t uploadfs`** and reboot. |
| **BLE stops working while Web Dashboard is open** | Expected ESP32-C3 Radio Mutex behavior | Exit Web Dashboard so firmware hands the 2.4 GHz radio back to `BLE_ACTIVE`. |
