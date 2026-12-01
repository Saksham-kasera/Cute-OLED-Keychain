# ESP32-C3 Pocket Pet Keychain (v1) — 3D Print Shop Order Specification

> **STOP — READ BEFORE PAYING AN OUTSIDE 3D PRINT SHOP**
> All PCB, connector, and LiPo dimensions in [`case_params.scad`](case_params.scad) are currently based on standard online datasheets (`[ASSUMED — MEASURE BEFORE PRINT]`).
> **You MUST measure your physical parts with a ruler or digital caliper using Section 4 below, update `case_params.scad`, and re-export fresh STLs before submitting your order.**

---

## 1. Outside 3D Print Shop Order Sheet

Copy and paste the table below directly into your print shop quote / order notes:

| Parameter | Required Setting | Notes |
|---|---|---|
| **Files to Print** | `pocket_pet_front.stl` (×1)<br>`pocket_pet_back.stl` (×1) | Exported from `pocket_pet_case.scad` with `render_mode = "front"` and `"back"`. Already pre-oriented flat on `Z = 0`. |
| **Process** | **FDM / FFF** | Standard desktop or industrial FDM. |
| **Material** | **PETG** (preferred) or **PLA+** | **PETG** handles warm pockets/car heat and drop impacts better without softening; **PLA+** gives crisper cosmetic edges. Avoid brittle Silk PLA or carbon-fiber filaments (conductive carbon fiber breaks TTP223 capacitive touch!). |
| **Nozzle Diameter** | **0.4 mm** | Critical: thin capacitive touch wall (`1.2 mm`) is designed for exactly 3 × 0.4 mm perimeters. |
| **Layer Height** | **0.20 mm** | Clean 45° chamfers, crisp OLED bezel, accurate `SPLIT_Z` seam. |
| **Wall / Perimeter Count** | **3 walls** (`1.2 mm`) | Keeps outer `2.4 mm` shell and `1.2 mm` TTP223 touch wall 100% solid. |
| **Top / Bottom Solid Layers** | **5 top / 5 bottom** (`1.0 mm`) | Ensures solid flat LiPo bay floor and crisp OLED front face. |
| **Infill** | **20% Gyroid** | Isotropic strength for keychain drops; solid around screw bosses and keyring lug. |
| **Supports** | **NONE (0% supports)** | Both shells are engineered with 45° bevels and split-open U-slots so **no support removal** is needed. |
| **Brim / Raft** | **None** (or skirt only) | Large flat bed contact area (`~70 × 50 mm`). Avoid heavy brims that require trimming around the OLED window chamfer. |
| **Color / Finish** | Matte / Satin opaque preferred | Avoid translucent filaments if you do not want internal TP4056 / ESP32 LEDs bleeding through the shell. **Do NOT use metallic/carbon-filled filament** (shields Wi-Fi/BLE antenna & breaks TTP223 capacitive sensing!). |
| **Dimensional Accuracy** | `±0.2 mm` XY, `±0.15 mm` Z | Ask shop not to over-extrude elephant foot on layer 1 (affects lip seam & OLED bezel). |

*Estimated print metrics (unverified until sliced by print shop): `~28–36 g` total filament, `~2.0–2.5 hours` total print time on a modern 0.4 mm FDM printer.*

---

## 2. Print Orientation & Support-Free Design Verification

Both STL exports from `pocket_pet_case.scad` are already pre-rotated to their exact print orientation on `Z = 0`:

| Part | `render_mode` | Build Plate Contact Face | Max Overhang | Supports Required |
|---|---|---|---|---|
| **Front Shell** | `"front"` | Outer OLED faceplate **face-down** (`Z_case = 24.0` → `Z_print = 0`) | `45°` (outer pebble chamfer + OLED bezel chamfer); `~13°` on subtle Left/Right tactile dimples | **ZERO** — USB-C cutouts, Slide Switch slot, and TTP223 vertical pockets all open upward at `SPLIT_Z`! |
| **Back Shell** | `"back"` | Outer back pebble face **back-down** (`Z_case = 0` → `Z_print = 0`) | `45°` (outer pebble chamfer + keyring lug top chamfer + screw counterbore conical steps) | **ZERO** — Keyring lug prints flat on the bed; LiPo bay fence & PCB ledges grow straight up! |
| **Combined Preview** | `"print_bed"` | Both shells side-by-side (`10 mm` gap) on `Z = 0` | `45°` | **ZERO** (export separate STLs if shop prefers individual parts). |

> **Print Shop Note on Counterbores:** All 4 M2 screw holes on the Back Shell use a 45° internal conical step between the `Ø4.4 mm` head counterbore and `Ø2.3 mm` shaft, eliminating unsupported horizontal ceiling bridges with zero post-print drilling needed.

---

## 3. Envelope, Wall & Tolerance Table

Default outer dimensions (with datasheet assumptions): **`74.8 × 54.0 × 24.0 mm`** (plus `10.25 mm` top keyring lug).

| Feature | Nominal Value | Tolerance / Clearance | Purpose |
|---|---|---|---|
| **Outer Pebble Wall (`WALL_T`)** | `2.40 mm` | 6 perimeters @ 0.4 mm | Pocket-drop durability |
| **Back Floor under LiPo (`BACK_FLOOR_T`)** | `2.20 mm` | Completely flat interior | Zero sharp ribs touching LiPo pouch (Warning W1) |
| **Front OLED Faceplate (`FRONT_FACE_T`)** | `2.00 mm` (`1.40 mm` over glass pocket) | `45°` chamfered bezel | Crisp wide-angle OLED visibility |
| **TTP223 Touch Wall (`TOUCH_WALL_T`)** | **`1.20 mm`** at dimple center (`1.55 mm` around pad) | 3 solid perimeters @ 0.4 mm | Reliable capacitive sensing through PLA+/PETG + tactile finger dimples |
| **Shell Alignment Lip (`LIP_CLEARANCE`)** | `1.00 mm` lip / `1.10 mm` skirt | **`0.30 mm`** radial FDM clearance (`+0.30 mm` Z depth) | Snug snap alignment without forcing; interrupted at ports & TTP223 walls |
| **PCB XY Pocket Clearance (`PCB_CLEAR_XY`)** | `+0.40 mm` per side (`+0.80 mm` total) | Standard FDM XY tolerance | Compensates for PCB edge routing burrs & FDM corner rounding |
| **LiPo Cushion Allowance (`BATT_CUSHION_*`)** | `+1.50 mm` per side XY, `+1.50 mm` total Z | Soft `R = 4.0 mm` bay corners | Room for protective EVA foam + Kapton separator + minor cell swelling |
| **Keyring Split-Ring Lug** | `Ø5.50 mm` hole, `3.50 mm` radial wall, `5.50 mm` thick | Prints flat on bed | High tensile strength along XY layer lines |
| **M2 Corner Screws (×4)** | Back through-hole `Ø2.30 mm`; Front pilot `Ø1.75 mm` (`"self_tap"`) or `Ø3.20 mm` (`"heat_set"`) | Configurable via `SCREW_BOSS_MODE` | Secure 4-corner clamping (`M2 × 12 mm` or `M2 × 14 mm` screws) |

---

## 4. Mandatory Pre-Print Caliper Checklist

Before paying a 3D print shop, measure every physical part you received with a digital caliper (or millimeter ruler to `0.5 mm`) and check off each parameter in [`enclosure/case_params.scad`](case_params.scad):

- [ ] **1.3" SH1106 OLED PCB Orientation & Size (`OLED_PCB_W`, `OLED_PCB_H`, `OLED_TOTAL_T`)**
  - **CRITICAL CHECK:** Hold the OLED right-side up (pins `VCC-GND-SCL-SDA` along the **top** edge, 128-pixel width running left-to-right). Measure horizontal width (`OLED_PCB_W`, assumed `35.4 mm`) and vertical height (`OLED_PCB_H`, assumed `33.5 mm`). Some 1.3" vendors swap these!
  - Measure glass outer size (`OLED_GLASS_W` × `OLED_GLASS_H`, assumed `34.5 × 23.0 mm`) and distance from PCB center to active screen center (`OLED_WIN_OFFSET_Y`, assumed `-1.5 mm`, i.e., shifted 1.5 mm downward away from top 4-pin header).
  - Measure center-to-center distance of the 4 corner mounting holes (`OLED_HOLE_DX`, `OLED_HOLE_DY`, assumed `30.5 × 28.5 mm`).
  - *Assembly requirement:* Desolder or do NOT solder vertical pin headers onto the OLED — solder thin 28–30 AWG silicone wires flat/parallel to the PCB so they exit cleanly through the `+Y` wire slot!
- [ ] **800 mAh 1S LiPo Pouch (`BATT_L`, `BATT_W`, `BATT_T`)**
  - Measure **overall** length including the yellow Kapton protection PCB fold at the wire end (`BATT_L`, assumed `50.0 mm`), width (`BATT_W`, assumed `30.0 mm`), and thickness (`BATT_T`, assumed `6.5 mm`).
  - **SAFETY:** Never compress a LiPo! If your cell is thicker than `6.5 mm` or longer than `50.0 mm`, update `BATT_L`/`BATT_W`/`BATT_T` — `case_params.scad` will automatically resize the bay and outer shell!
- [ ] **ESP32-C3 Super Mini (`MCU_W`, `MCU_L`, `MCU_T`)**
  - Verify width (`18.0 mm`), length (`22.5 mm`), and height including USB-C metal shell (`4.5 mm`). Confirm USB-C port is centered on the short `18.0 mm` edge.
- [ ] **TP4056 Protected Charger Module (`CHG_W`, `CHG_L`, `CHG_T`)**
  - Verify width (`17.0 mm`), length (`26.0 mm`), and height including USB-C port (`4.0 mm`). Verify your board is the **protected** 6-pad variant (`IN+ / IN- / B+ / B- / OUT+ / OUT-`) with USB-C.
- [ ] **USB-C Cable Plug Boot (`USBC_CUT_W`, `USBC_CUT_H`)**
  - Measure the plastic overmold of the USB-C cable you plan to use for charging/flashing. Default cutout is `12.0 × 6.4 mm` — enlarge if your favorite cable has an extra-chunky rubber boot.
- [ ] **2× TTP223 Touch Modules (`TTP_L`, `TTP_H`, `TTP_T`)**
  - Verify module dimensions (`15.0 × 11.0 × 2.5 mm`). Confirm you solder wires on the **back (IC) side** leaving the flat **touch-pad side** completely smooth so it sits flush against the `1.2 mm` thinned outer wall!
- [ ] **MPU6050 GY-521 (`MPU_W`, `MPU_L`, `MPU_T`, `MPU_HOLE_DX`)**
  - Verify board size (`21.0 × 16.0 × 3.2 mm`) and spacing between the two `Ø3.0 mm` mounting holes (`15.2 mm`). Solder 4 wires flat (no tall header pins!).
- [ ] **Mini Slide Switch SS-12D00G3 (`SW_BODY_W`, `SW_BODY_D`, `SW_BODY_H`)**
  - Verify switch body size (`9.0 × 4.5 × 3.5 mm`) and slider travel width (`6.8 mm`). Ensure actuator knob stays sub-flush inside the `1.4 mm` recessed top pocket.
- [ ] **Screw Boss Mode (`SCREW_BOSS_MODE`)**
  - Leave `"self_tap"` if screwing `M2 × 12 mm` (or `M2 × 14 mm`) screws directly into printed plastic.
  - Switch to `"heat_set"` ONLY if you own `M2 × 4 mm` (`OD 3.2 mm`) brass heat-set inserts and a soldering iron tip to press them in.

### Exporting STLs After Editing `case_params.scad`

1. Install free [OpenSCAD](https://openscad.org/) (2021.01 or newer).
2. Open `enclosure/pocket_pet_case.scad` with `render_mode = "assembly"` and `show_ghost_hw = true` — press **F5** to visually inspect all internal PCB & battery clearances.
3. Export both print-ready STLs (either via GUI **F6 → File → Export as STL**, or CLI):
   ```powershell
   openscad -o pocket_pet_front.stl -D 'render_mode="front"' enclosure/pocket_pet_case.scad
   openscad -o pocket_pet_back.stl  -D 'render_mode="back"'  enclosure/pocket_pet_case.scad
   ```
4. Verify in a free slicer preview (PrusaSlicer / OrcaSlicer / Bambu Studio) that both STLs lie completely flat on `Z = 0` and slice cleanly with **0 supports** and **3 solid walls** across the Left/Right TTP223 pockets.

---

## 5. Fasteners & Protective Materials BOM

| Item | Qty | Spec / Notes |
|---|---|---|
| **M2 × 12 mm** (or **M2 × 14 mm**) Machine Screws | 4 | Socket head cap (SHCS) or button head; stainless or black oxide. |
| **M2 × 4 mm Brass Heat-Set Inserts** *(optional)* | 4 | Only if `SCREW_BOSS_MODE = "heat_set"`. |
| **1.0 mm EVA Foam / Silicone Pad** | 1 sheet (`50 × 30 mm`) | Lines the Back Shell LiPo bay floor (Warning W1 cushion). |
| **Kapton (Polyimide) Tape** | 1 roll (`15–25 mm` wide) | Insulates top of LiPo pouch & rear of OLED PCB from electronics layer. |
| **Double-Sided Thin Foam/Acrylic Tape** | Small strips | Secures TTP223 touch pad flat against the `1.2 mm` wall & keeps OLED snug. |
| **25 mm Metal Split Keyring** | 1 | Passes through the `Ø5.5 mm` reinforced top lug. |

---

## 6. Quick Assembly Sequence

1. **Line LiPo Bay (Warning W1):** Inspect the Back Shell LiPo bay for any stray plastic strings; sand lightly if needed. Place a `1.0 mm` EVA foam pad on the flat floor, seat the `800 mAh` LiPo cell with its leads exiting smoothly through the bottom-left notch, and cover the top of the cell with Kapton tape + `0.5 mm` thin foam/card insulator.
2. **Seat Electronics on Back Shell:**
   - Drop **MPU6050** onto its 2 top-left guide pins (`+Y` edge).
   - Drop **Mini Slide Switch** into its top-right backstop cradle (dab of hot glue/superglue on outer metal tabs if loose).
   - Seat **TP4056** (Bottom-Left) and **ESP32-C3 Super Mini** (Bottom-Right) onto their bottom support ledges between the guide rails with USB-C ports facing `-Y`.
3. **Seat Front Shell Components:**
   - Apply a thin strip of Kapton tape over the rear solder joints of the **1.3" OLED**, then seat it face-down into the Front Shell cradle onto its 4 corner alignment pegs (wires exiting through the `+Y` top slot, COF ribbon centered in the `-Y` bottom notch).
   - Slide **Left & Right TTP223** modules into the vertical C-rail pockets with the **capacitive touch-pad face pressed tightly against the `1.2 mm` outer wall** (no air gap! A whisper-thin layer of double-sided tape holds the pad flush for maximum sensitivity).
4. **Bench Power & Touch Test Before Closing:** Flip the slide switch ON and confirm OLED display, Left/Right touch response *through* the outer tactile dimples, and MPU6050 tilt/shake.
5. **Close & Fasten:** Tuck wires gently into the `2.4 mm` clearance space between the electronics layer and OLED rear (never pinch wires over the LiPo!). Mate Front and Back shells along the alignment lip and install the 4× `M2 × 12 mm` corner screws until snug (do not over-torque in `"self_tap"` mode).
