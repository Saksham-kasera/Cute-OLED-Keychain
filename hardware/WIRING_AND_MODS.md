# ESP32-C3 Pocket Pet Keychain — Hardware Wiring, Safety Gate & Mods Guide

> **Contract Alignment:** Pin assignments, bus addresses, and thresholds match [`include/contracts/config.h`](../include/contracts/config.h) (`CONTRACT_VERSION 1.0.0`).
> **Confirmed Hardware Baseline:**
> - **MCU:** ESP32-C3 Super Mini (16-pin black board; LDO marking unreadable by eye `[UNVERIFIED]`, flash size to be confirmed via `hardware/bringup_probe/bringup_probe.ino`)
> - **Display:** 1.3" SH1106 I2C OLED (128×64, `0x3C`, column offset `2`) — **Confirmed pinout: `VCC - GND - SCL - SDA`**
> - **IMU:** MPU6050 on GY-521 breakout (`0x68`, clone-tolerant)
> - **Inputs:** 2× TTP223 capacitive touch modules (Active-HIGH momentary)
> - **Power:** 800 mAh 3.7 V LiPo + TP4056 charger module (6-pad vs 4-pad to be verified below) + mini slide switch + `220 kΩ / 220 kΩ` + `100 nF` battery divider
> - **Optional v1 Peripherals:** None (buzzer, vibration motor, WS2812, IR, external RTC all disabled in v1)

---

## 1. Safety Warnings (W1–W5 — Acknowledged Mandatory Rules)

| ID | Safety Warning | Required Action |
|---|---|---|
| **W1** | **LiPo Charge Current & Protection (TP4056)** | Stock TP4056 modules ship at **1.0 A** (`R_PROG = 1.2 kΩ`), which exceeds safe charge rates for an 800 mAh pouch cell. You **MUST** replace `R_PROG` with **`2.4 kΩ` (500 mA)** or **`3.0 kΩ` (400 mA)** and verify over-discharge/short-circuit protection (DW01A on a 6-pad board or a built-in PCM strip on the battery). |
| **W2** | **USB + Battery Simultaneous Power Back-Feed** | Never plug USB into the Super Mini while the LiPo is switched ON until you have passed **Safety Gate 3** (verifying the onboard VBUS-to-`5V` Schottky diode). **Best practice:** Always flip the **Main Slide Switch OFF** before plugging USB into the Super Mini to flash firmware, and **never** plug USB cables into both the Super Mini and the TP4056 simultaneously. |
| **W3** | **OLED Pinout Reversal Hazard (`VCC - GND - SCL - SDA`)** | Your confirmed 1.3" SH1106 pin order is **`VCC - GND - SCL - SDA`** (Pin 1 = `VCC`, Pin 2 = `GND`), which is the **reverse** of many 0.96" SSD1306 boards (`GND - VCC - SCL - SDA`). Reversing `VCC` and `GND` will permanently destroy the OLED charge-pump IC in milliseconds. Always inspect the PCB silkscreen before applying power. |
| **W4** | **ESP32-C3 ADC 3.3 V Maximum Input Limit** | ESP32-C3 pins are **NOT 5 V tolerant**; direct `VBAT` (up to `4.20 V`) will damage `GPIO0`. You **MUST** wire the 1:1 divider (`220 kΩ` / `220 kΩ` + `100 nF` ceramic cap) and confirm the midpoint reads **`<= 2.10 V`** on your multimeter **before** soldering the sense wire to `GPIO0`. |
| **W5** | **Strapping Pins, LiPo Polarity & Thermal Care** | Keep ESP32-C3 boot strapping pins (`GPIO2`, `GPIO8`, `GPIO9`) completely unconnected. Always verify LiPo lead polarity (`+` Red -> `B+`, `-` Black -> `B-`) with a multimeter before soldering — reverse polarity destroys the TP4056 instantly and is a fire hazard. Never short, puncture, or overheat LiPo tabs. |

---

## 2. Confirmed Pin-to-Pin Wiring Table

### 2.1 ESP32-C3 Super Mini Connections

| Super Mini Pin | Function (`config.h`) | Connects To | Signal / Notes |
|---|---|---|---|
| **`5V`** | Battery Power Input | Mini Slide Switch `COM` (from TP4056 `OUT+`) + top of `220 kΩ` divider | Feeds onboard 3.3 V LDO (3.5 V–4.2 V LiPo). **Do not connect raw LiPo directly to `3V3`!** |
| **`3V3`** | Regulated 3.3 V Rail | OLED `VCC`, MPU6050 `VCC`, Left TTP223 `VCC`, Right TTP223 `VCC` | Star-fed from Super Mini's regulated `3V3` pin. |
| **`GND`** | Common Ground | TP4056 `OUT-`, OLED `GND`, MPU6050 `GND`, both TTP223 `GND`, bottom of `220 kΩ` + `100 nF` cap | Keep grounds short and joined to a single star point. |
| **`GPIO0`** | `PIN_VBAT_ADC` (ADC1_CH0) | Midpoint of `220 kΩ / 220 kΩ` divider + `100 nF` cap to `GND` | Max `2.10 V` at `4.20 V` battery (11 dB attenuation). Verify before connecting (W4). |
| **`GPIO1`** | `PIN_TOUCH_L` (RTC wake) | Left TTP223 `I/O` | Active-HIGH push-pull momentary (`A`=open, `B`=open). |
| **`GPIO3`** | `PIN_TOUCH_R` (RTC wake) | Right TTP223 `I/O` | Active-HIGH push-pull momentary (`A`=open, `B`=open). |
| **`GPIO4`** | `PIN_MPU_INT` (RTC wake) | MPU6050 (GY-521) `INT` | Active-HIGH wake-on-motion interrupt. |
| **`GPIO6`** | `PIN_I2C_SDA` | OLED `SDA` + MPU6050 `SDA` | Shared I2C data (400 kHz primary, 100 kHz fallback). |
| **`GPIO7`** | `PIN_I2C_SCL` | OLED `SCL` + MPU6050 `SCL` | Shared I2C clock (400 kHz primary, 100 kHz fallback). |
| `GPIO2`, `GPIO8`, `GPIO9` | Boot Strapping Pins | **Leave UNCONNECTED** | Reserved by ESP32-C3 ROM bootloader (W5). |
| `GPIO10` | Reserved (`PIN_BUZZER = -1`) | **Leave UNCONNECTED** | Reserved for optional v2 passive piezo buzzer. |
| `GPIO5`, `GPIO20`, `GPIO21` | Unused | **Leave UNCONNECTED** | Free for future expansion / UART debug. |

### 2.2 Module-Specific Pinout Verification

#### 1.3" SH1106 OLED — Exact Pin Order (W3!)
```
  [ Pin 1 ]  VCC  --->  Super Mini 3V3   (RED — DOUBLE-CHECK SILKSCREEN!)
  [ Pin 2 ]  GND  --->  Super Mini GND   (BLACK)
  [ Pin 3 ]  SCL  --->  Super Mini GPIO7
  [ Pin 4 ]  SDA  --->  Super Mini GPIO6
```
> **I2C Pull-Ups:** Both the GY-521 breakout (typically `4.7 kΩ` to `3.3 V`) and most 1.3" SH1106 modules (`4.7 kΩ`–`10 kΩ` to `VCC`) include onboard pull-up resistors. Wired in parallel, total pull-up resistance is ~`2.2–3.3 kΩ`, which is ideal for 400 kHz I2C. **Do not add extra external pull-ups** unless `bringup_probe.ino` fails at 400 kHz.

#### MPU6050 (GY-521 Breakout)
| GY-521 Pin | Connects To | Notes |
|---|---|---|
| `VCC` | Super Mini `3V3` | Powered via GY-521 onboard LDO (MPU6050 sees ~3.1–3.2 V, valid for 2.375–3.46 V spec). |
| `GND` | Super Mini `GND` | Common ground. |
| `SCL` | Super Mini `GPIO7` | Shared I2C clock. |
| `SDA` | Super Mini `GPIO6` | Shared I2C data. |
| `INT` | Super Mini `GPIO4` | Motion wake interrupt (`PIN_MPU_INT`). |
| `AD0` | Leave unconnected (or tie to `GND`) | GY-521 has onboard pull-down -> I2C address `0x68`. |
| `XDA`, `XCL` | Leave unconnected | Auxiliary master bus (unused). |

#### 2× TTP223 Touch Modules
| TTP223 Pin / Jumper | Setting / Connection | Notes |
|---|---|---|
| `VCC` | Super Mini `3V3` | Works cleanly down to 2.0 V (~5 µA standby each). |
| `GND` | Super Mini `GND` | Common ground. |
| `I/O` | Left -> `GPIO1`, Right -> `GPIO3` | Push-pull output; firmware uses `INPUT` (no internal pull-up). |
| Solder Jumper `A` | **OPEN** (default) | Active-HIGH output (required for ESP32-C3 deep-sleep `HIGH` wake). |
| Solder Jumper `B` | **OPEN** (default) | Momentary mode (not toggle). |

---

## 3. Complete System ASCII Schematic

```text
  +--------------------+       +---------------------------------------+
  |  800 mAh 3.7V LiPo |       |  TP4056 + DW01A (6-Pad Protected)     |
  |                    |       |  * R_PROG (R3) SWAPPED TO 2.4k or 3k  |
  |   (+) Red  --------+------>| B+                               OUT+ +---+
  |   (-) Black -------+------>| B-                               OUT- +-+ |
  +--------------------+       |  [USB-C Charging Port Only]           | | |
                               +---------------------------------------+ | |
                                                                         | |
                        +------------------------------------------------+ |
                        | (Common Star GND)                                |
                        |                                  Mini Slide      |
                        |                                  Switch (SW1)    |
                        |                                     __/ __       |
                        |                                  +-o  /   o------+
                        |                                  |  (ON = Power,
                        |                                  |   OFF = Safe Flash/Storage)
                        |          +---[ 220 kOhm ]--------+
                        |          |                       |
                        |          +----+-----> GPIO0      +-----> Super Mini 5V
                        |          |    |      (PIN_VBAT_ADC)      (feeds onboard 3.3V LDO)
                        |     [220 kOhm] === 100 nF                (Optional: 47uF-100uF cap
                        |          |    |  ceramic                 across 5V-GND for Wi-Fi peaks)
                        |          +----+
                        |          |
                        +----------+---------------------------> Super Mini GND
                                   |
     +-----------------------------+----------------------------------------+
     |                     Super Mini 3V3 (Regulated Output)                |
     |                             |                                        |
     |         +-------------------+------------------+------------------+  |
     |         |                   |                  |                  |  |
     |         v                   v                  v                  v  |
     |  +--------------+   +---------------+   +------------+    +------------+
     |  | 1.3" SH1106  |   | MPU6050 GY-521|   | TTP223 (L) |    | TTP223 (R) |
     |  | OLED (0x3C)  |   | (0x68)        |   | A=0, B=0   |    | A=0, B=0   |
     |  |              |   | *PWR LED OFF! |   |            |    |            |
     |  | 1:VCC <- 3V3 |   | VCC <- 3V3    |   | VCC <- 3V3 |    | VCC <- 3V3 |
     |  | 2:GND <- GND |   | GND <- GND    |   | GND <- GND |    | GND <- GND |
     |  | 3:SCL <- GP7 |   | SCL <- GPIO7  |   | I/O -> GP1 |    | I/O -> GP3 |
     |  | 4:SDA <- GP6 |   | SDA <- GPIO6  |   +------------+    +------------+
     |  +--------------+   | INT -> GPIO4  |
     |                     +---------------+
     |                                                                      |
     +----------------------------------------------------------------------+
     Notes:
       - All GND pins tie together at the common star GND.
       - GPIO6 (SDA) and GPIO7 (SCL) connect OLED and MPU6050 in parallel.
       - GPIO2, GPIO8, GPIO9 (strapping pins) and GPIO10 (v2 buzzer) stay unconnected.
```

---

## 4. Pre-Power Multimeter Safety Gate (Run in Order!)

**Do NOT apply battery power or attach all modules at once.** Pass each gate below using your multimeter first.

### Gate 1 — LiPo Cell Health & Polarity (W5)
1. Set multimeter to **DC Volts (20 V range)**.
2. Probe the LiPo leads directly (red probe on red wire, black probe on black wire).
3. **PASS criteria:** Reading is **positive** (`+3.50 V` to `+4.22 V`).
   - If the reading has a **`-` sign**, your wire colors are reversed — mark the true `+` and `-` immediately!
   - If `< 3.00 V`, the cell is over-discharged or in protection cutoff; do not force-charge unattended.

### Gate 2 — TP4056 `R_PROG` & Short Check (W1)
1. With **no USB and no battery** connected, complete the `R_PROG` swap in **Section 5**.
2. Set multimeter to **Ohms (20 kΩ range)** and measure from **TP4056 IC Pin 2 (`PROG`)** to **`GND` (`IN-` / `B-`)**.
3. **PASS criteria:** Reads **`2.35–2.45 kΩ`** (for 500 mA) or **`2.94–3.06 kΩ`** (for 400 mA). If it still reads **`~1.20 kΩ`**, you are still at 1 A — do **NOT** connect the 800 mAh LiPo yet.
4. Check **Continuity** between `OUT+` and `OUT-`: must be **open** (no steady beep).

### Gate 3 — Super Mini VBUS-to-`5V` Schottky Diode Check (W2)
Some ESP32-C3 Super Mini clones include a Schottky blocking diode between USB `VBUS` and the `5V` header pin; cheap clones sometimes replace it with a `0 Ω` jumper. Test yours before wiring the battery:
1. Leave the Super Mini **standalone** (nothing wired to it). Plug USB into your PC.
2. Measure **DC Volts** from Super Mini **`5V` pin** to **`GND`**:
   - **`4.50 V – 4.85 V`:** Good sign — a Schottky diode (~0.25–0.40 V drop) is likely present between USB VBUS and the `5V` pin.
   - **`4.95 V – 5.15 V`:** Caution — `5V` may be directly tied to USB VBUS with NO blocking diode!
3. Confirm with **USB UNPLUGGED** using multimeter **Diode Mode** (if you can touch the USB-C `VBUS` pin or the diode pad beside the USB connector):
   - Forward (`VBUS` -> `5V` pin): `0.15 V – 0.40 V`.
   - Reverse (`5V` pin -> `VBUS`): **`OL` (open)**.
4. **Rule regardless of result:** **Always slide `SW1` to OFF before plugging USB into the Super Mini to flash firmware.** If your board had no blocking diode (`~5.0 V` in step 2), mark the enclosure/notes: *"NEVER connect USB while Switch is ON."*

### Gate 4 — Super Mini LDO Dropout Verification down to `3.5 V` `[UNVERIFIED LDO PART]`
Because the LDO package marking on your 16-pin black Super Mini could not be read by eye, you must verify it is a true low-dropout regulator (like `ME6211` / `RT9013` / `XC6206`, dropout `~100–250 mV`) and **NOT** a high-dropout `AMS1117-3.3` (~1.1 V dropout, which browns out an ESP32-C3 below `~4.1 V`!).
1. Flash `hardware/bringup_probe/bringup_probe.ino` over USB first (with `SW1` OFF) and confirm it boots cleanly.
2. Unplug USB. Power the Super Mini `5V` pin from your LiPo (via TP4056 `OUT+` and `SW1`) — or a variable bench supply — while monitoring the **`3V3` pin** with your multimeter:
   - At `5V` input = `4.10–4.20 V`: `3V3` pin should read **`3.25 V – 3.35 V`**.
   - At `5V` input = `3.70 V` (typical nominal LiPo; you can simulate this from a 4.2 V cell by temporarily putting one 1N4007/1N4148 silicon diode in series, dropping ~0.6 V -> ~3.6 V!):
     - **PASS (Good LDO):** `3V3` pin reads **`>= 3.20 V`** at `3.60 V` input and **`>= 3.10 V`** at `3.50 V` input.
     - **FAIL (High-dropout LDO):** `3V3` drops below `3.00 V` when `5V` input is `3.70–3.80 V` (or ESP32-C3 brownout-resets). If this happens, **STOP** and replace/bypass the onboard LDO with an external low-dropout 3.3 V LDO (`ME6211C33` / `HT7333` / `MCP1700` — note `HT7333`/`MCP1700` max 250 mA needs `470 µF` bulk cap for Wi-Fi; `ME6211` 500 mA or `RT9013` 500 mA is strongly preferred).

### Gate 5 — Battery Voltage Divider Midpoint Check (W4)
1. Wire the `220 kΩ` (top, from switched `VBAT`) + `220 kΩ` (bottom, to `GND`) + `100 nF` cap (midpoint to `GND`), **leaving the sense wire DISCONNECTED from `GPIO0`**.
2. Turn `SW1` **ON** with the LiPo connected.
3. Measure **DC Volts** at the divider midpoint relative to `GND`:
   - **PASS criteria:** Reading is **`VBAT / 2 ± 2%`** (e.g., `1.85 V` for a `3.70 V` cell, and **strictly `<= 2.10 V`** for a full `4.20 V` cell).
   - If the reading equals full `VBAT` (`3.7–4.2 V`), your bottom `220 kΩ` resistor is open or not grounded — **DO NOT connect to `GPIO0`!**
4. Turn `SW1` **OFF**, then solder the divider midpoint wire to **`GPIO0`**.

### Gate 6 — Final Continuity & First Power-On Bring-Up (W3)
1. With `SW1` **OFF** and USB unplugged, check **Continuity**:
   - Super Mini `3V3` to `GND`: must **NOT** be shorted (a brief chirp as caps charge is normal, steady beep = fault).
   - OLED Pin 1 (`VCC`) connects to `3V3`; OLED Pin 2 (`GND`) connects to `GND` (double-check W3!).
   - `GPIO6` -> OLED `SDA` & MPU `SDA`; `GPIO7` -> OLED `SCL` & MPU `SCL`.
2. Flash and run [`hardware/bringup_probe/bringup_probe.ino`](bringup_probe/bringup_probe.ino) (zero external libraries required — opens directly in Arduino IDE with **Board = ESP32C3 Dev Module**, **USB CDC On Boot = Enabled**).
3. Verify Serial Monitor (115200 baud) confirms:
   - `Flash Size` = `4 MB` (`4194304 bytes`) and healthy `Heap Free`
   - I2C scan detects **`0x3C`** (SH1106) and **`0x68`** (MPU6050) at **400 kHz**
   - OLED displays a crisp 1 px outer border + 8×8 checkerboard with no clipped edges
   - MPU6050 prints valid `WHO_AM_I` hex and live `|a| ≈ 1.00 g`
   - Touching Left/Right pads toggles `TL=1` / `TR=1`, shaking triggers `INT=1`, and `VBAT` matches your multimeter within `±50 mV`!

---

## 5. TP4056 Model Identification & `R_PROG` Swap Guide (W1)

### 5.1 Identify Your TP4056 Module (6-Pad Protected vs 4-Pad Unprotected)

Inspect the output edge (opposite the USB charging port) and count the ICs on the PCB:

| Feature | **6-Pad Protected Module (RECOMMENDED)** | **4-Pad Unprotected Module (CAUTION)** |
|---|---|---|
| **Solder Pads** | 6 pads: `IN+`, `IN-` (USB end) + **`B+`, `B-`, `OUT+`, `OUT-`** (battery/load end) | 4 pads: `IN+`, `IN-` (USB end) + **`B+`, `B-` ONLY** |
| **Number of ICs** | **3 ICs:** `TP4056` (8-pin) + `DW01A` (6-pin protection) + `FS8205A` (8-pin dual MOSFET) | **1 IC:** `TP4056` (8-pin) only |
| **Over-discharge / Short Protection** | **Built-in** (cuts `OUT-` around ~2.4–2.5 V and on short circuit) | **NONE on charger board** |
| **Wiring** | LiPo -> `B+`/`B-`; Switch & ESP32 -> **`OUT+`/`OUT-`** | **Only safe if your 800 mAh LiPo has its own built-in PCM protection PCB** (yellow Kapton strip at the battery tabs with a tiny 6-pin + 8-pin IC underneath). Otherwise, replace with a 6-pad protected TP4056 before use! |

```text
   6-Pad Protected TP4056 (SAFE)             4-Pad Unprotected TP4056
  +-----------------------------+           +-------------------------+
  | IN+  [  USB-C  ]      OUT+ o|           | IN+ [ USB-C ]           |
  |      [  PORT   ]        B+ o|           |     [ PORT  ]      B+ o |
  |   [TP4056]  [R3] [DW01A]    |           |  [TP4056] [R3]          |
  |             [FS8205A]   B- o|           |                    B- o |
  | IN-                   OUT- o|           | IN-                     |
  +-----------------------------+           +-------------------------+
```

> **First-Time Activation Tip (6-Pad Boards):** After soldering a LiPo to `B+`/`B-` on a 6-pad board, `OUT+`/`OUT-` may read `0 V` until you briefly plug USB into the TP4056 for 1 second to wake/reset the DW01A protection latch.

### 5.2 Locating `R_PROG` (Pin 2 of TP4056)

Silkscreen labels vary across clones (most commonly **`R3`**, occasionally `R1` or unlabeled), so **always verify by tracing TP4056 Pin 2**:
1. Locate the 8-pin `TP4056` IC (largest IC closest to the USB port). Find **Pin 1** (marked by a circular dot or beveled edge on the package).
2. Count counter-clockwise: **Pin 2 (`PROG`)** is immediately adjacent to Pin 1 on the same side.
3. Put your multimeter in **Continuity / Resistance mode** (power OFF):
   - Find the tiny SMD resistor with one pad showing **`0 Ω` continuity to TP4056 Pin 2** and the other pad showing **`0 Ω` continuity to `GND` (`IN-` / Pin 3)**.
   - Confirm that resistor currently measures **`~1.20 kΩ`** (code `122`). That is `R_PROG`!

### 5.3 Selecting & Replacing `R_PROG`

The TP4056 constant-current formula is:
$$I_{\text{CHG}} \approx \frac{1200\text{ V}}{R_{\text{PROG}}}$$

| Target Charge Current | C-Rate on 800 mAh LiPo | `R_PROG` Value | Approx. Full Charge Time | Recommendation |
|---|---|---|---|---|
| `1000 mA` *(stock)* | `1.25 C` | `1.2 kΩ` (`122`) | — | **UNSAFE / DO NOT USE** |
| **`500 mA`** | **`0.625 C`** | **`2.4 kΩ`** (or two `1.2 kΩ` in series) | ~2.0 hrs | **Recommended (fast & safe)** |
| **`400 mA`** | **`0.50 C`** | **`3.0 kΩ`** (or `2.7 kΩ` = 444 mA / `3.3 kΩ` = 364 mA) | ~2.3 hrs | **Best for battery longevity & lowest heat** |

**Desoldering & Soldering Steps:**
1. Disconnect USB and battery completely.
2. Add a small bead of fresh leaded/fluxed solder across **both ends** of the stock `1.2 kΩ` SMD resistor simultaneously so both pads melt together, then sweep it cleanly off the board with your iron tip or tweezers. **Never pry while cold** or you will lift the PCB pad!
3. Clean pads gently with flux/wick.
4. Solder your replacement **`2.4 kΩ`** or **`3.0 kΩ`** resistor (either an 0603/0805 SMD resistor, or a standard 1/8 W–1/4 W axial through-hole resistor with leads trimmed very short and bent cleanly onto the two pads).
5. **Verify with Multimeter (Gate 2):** Measure resistance from TP4056 Pin 2 to `IN-` (`GND`) -> must read `2.4 kΩ` or `3.0 kΩ` (`±5%`), not open (`OL`) and not shorted (`0 Ω`).

---

## 6. GY-521 (MPU6050) Power-LED Removal Guide

### Why Remove It?
The GY-521 breakout includes an always-on green/red `PWR` LED driven through a `1 kΩ`–`2.2 kΩ` resistor whenever `3V3` is supplied. That single LED wastes **`~1.2–2.0 mA`** continuously — roughly **10× more current** than the entire ESP32-C3 + sensors in deep sleep! Removing it extends CRITICAL deep-sleep standby life from ~12 days to **potentially several weeks**.

### Identifying the LED & Series Resistor
On standard blue GY-521 boards:
- Near the `VCC`/`GND` header edge, look for the small rectangular SMD LED silkscreened **`PWR`** (or **`LED`** / **`D1`**).
- Directly beside it is its series current-limiting resistor (commonly marked **`102`** = `1.0 kΩ` or **`222`** = `2.2 kΩ`, silkscreened **`R1`** or **`R4`**).
- **Quick verification:** Power the GY-521 briefly on `3V3` and watch which SMD component glows! Unplug power before modifying.

### Safe Removal Procedure
You only need to remove **either the `PWR` LED OR its series resistor** (removing the LED itself is easiest to visually confirm):
1. Power OFF and disconnect the GY-521 from the circuit.
2. Tin your soldering iron tip with a small blob of solder and bridge **both ends** of the `PWR` LED simultaneously for 1–2 seconds until the solder melts on both pads.
3. Gently slide the LED off the pads with your iron tip or fine tweezers. **Do not apply downward force or pry sideways** — the neighboring 5-pin SOT-23 voltage regulator (`662K`/`KB33`) and decoupling caps are close by!
4. Inspect with magnification/good light to confirm no solder bridge remains between the two empty LED pads.
5. **Post-Mod Check:** Verify `VCC`-to-`GND` is not shorted, reconnect to `3V3`, and run `hardware/bringup_probe/bringup_probe.ino`. The LED should stay dark while MPU6050 `WHO_AM_I` and live X/Y/Z accelerometer values still read cleanly.

---

## 7. Power Budget Estimate Table `[ESTIMATED — verify with multimeter]`

> **Important Measurement Caveats:**
> - All numbers below are **engineering estimates** (`[ESTIMATED — verify with multimeter]`) for an **800 mAh LiPo** assuming **~720 mAh usable capacity** (90% down to the `3.30 V` `VBAT_HIBERNATE_MV` cutoff).
> - **Deep-sleep currents depend heavily on your Super Mini's unidentified 3.3 V LDO quiescent current (`I_Q`) `[UNVERIFIED LDO PART]`:**
>   - With a low-`I_Q` LDO (e.g., `ME6211` ~40 µA or `XC6206` ~2 µA), total deep-sleep draw is ~`0.15–0.35 mA`.
>   - With a high-`I_Q` LDO (e.g., `AMS1117` ~5 mA) or if the GY-521 power LED is left intact (+`~1.5 mA`), deep-sleep runtime drops dramatically.

| Operating Mode | Subsystems Active | Estimated Avg Current `[ESTIMATED]` | Peak Current `[ESTIMATED]` | Est. Runtime on 800 mAh (720 mAh usable) `[ESTIMATED]` |
|---|---|---|---|---|
| **1. Active Pet / Mini-Games** | ESP32-C3 active (160 MHz, Wi-Fi/BLE off, ~28 mA) + SH1106 30 FPS (~12 mA typical pixel load) + MPU6050 (~3.5 mA) + 2× TTP223 + divider (~0.05 mA) | **~42 – 52 mA** | ~65 mA (full white OLED) | **~14 – 17 hours** continuous |
| **2. Wi-Fi Burst (Web / NTP / MQTT / ESP-NOW)** | Active Pet + Wi-Fi TX capped at 8.5 dBm (`WIFI_MAX_TX_POWER_QDBM = 34`, ~85–120 mA avg during active TX/RX) | **~110 – 150 mA** | ~220 – 260 mA (RF calibration spikes) | **~4.8 – 6.5 hours** continuous *(designed for short on-demand bursts only!)* |
| **3. BLE Connected (Companion Hub)** | Active/idle Pet + NimBLE advertising/connected (periodic notifications + OLED) | **~55 – 80 mA** *(OLED on)* / **~18 – 28 mA** *(OLED off)* | ~130 mA | **~9 – 13 hours** *(OLED on)* / **~25 – 40 hours** *(OLED off)* |
| **4. SAVER Mode (`<= 30%` bat)** | 15 FPS dimmed SH1106 (~6 mA), radios forced OFF, shorter screen-off timeout (~20 s idle -> light/deep sleep) | **~22 – 30 mA** *(awake)* / **~1 – 3 mA** *(typical mixed pocket use)* | ~45 mA | **~24 – 32 hours** continuous awake *(multi-day in pocket)* |
| **5. CRITICAL Deep-Sleep + Clock Peek (`<= 15%` bat)** | ESP32-C3 deep sleep (~0.06–0.15 mA) + LDO `I_Q` (~0.04–0.10 mA, *good LDO*) + MPU6050 WOM/sleep (~0.05–0.15 mA) + 2× TTP223 (~0.01 mA) + 440 kΩ divider (~0.009 mA) + **GY-521 LED removed** + occasional 4 s (`CRIT_PEEK_MS`) OLED clock peeks (~40 mA for 4 s) | **~0.20 – 0.45 mA** *(good LDO, LED removed)*<br>*(~1.8–2.2 mA if GY-521 LED NOT removed)* | ~45 mA during 4 s peek | **~66 – 150 days** from full *(~10 – 22 days remaining from 15% = ~108 mAh)*<br>*(~2 – 2.5 days from 15% if GY-521 LED left on)* |
| **6. Main Slide Switch OFF** | Load completely disconnected; only LiPo self-discharge + DW01A protection IC (~3–5 µA) | **~0.005 – 0.015 mA** | — | **> 1 year** shelf life *(recharge every 3–6 months for LiPo health)* |

### How to Verify Real Current with Your Multimeter
1. Slide **`SW1` OFF**.
2. Set your multimeter to **DC mA** (start on the `200 mA` or `10 A` range first so Wi-Fi startup spikes don't blow the mA fuse!).
3. Touch the multimeter probes **across the two switched terminals of `SW1`** (bridging the open switch so all battery current flows through the meter).
4. Record your real measured currents in Active Pet, Wi-Fi Burst, SAVER, and CRITICAL Deep-Sleep (switch to `2 mA` / `µA` range only after confirming deep sleep is entered, or short the switch with a jumper while changing ranges to avoid resetting the ESP32-C3!).
