// ============================================================================
// ESP32-C3 Pocket Pet Keychain (v1) — Parametric Enclosure Dimensions
// File: enclosure/case_params.scad
// ============================================================================
// IMPORTANT NOTICE BEFORE ORDERING FROM A 3D PRINT SHOP:
// All hardware PCB, connector, and LiPo cell dimensions below are sourced from
// standard online datasheets and marked [ASSUMED — MEASURE BEFORE PRINT].
// Verify EVERY marked value against your physical parts with a ruler or digital
// caliper before exporting STLs and paying an outside print shop!
//
// Units: millimeters (mm)
// Coordinate System (Assembly):
//   X : Left (-X) to Right (+X)  — width of keychain (landscape OLED 128px axis)
//   Y : Bottom (-Y) to Top (+Y)  — height of keychain (USB-C at -Y, keyring at +Y)
//   Z : Back (0) to Front (+Z)   — thickness (Back Shell = 0..SPLIT_Z, Front = SPLIT_Z..CASE_D)
// ============================================================================

// ----------------------------------------------------------------------------
// 1. RENDER & EXPORT CONTROLS [CONFIRMED]
// ----------------------------------------------------------------------------
// Options: "assembly" | "front" | "back" | "print_bed"
render_mode       = "assembly";

// Exploded separation in "assembly" mode (0 = closed, e.g. 16 = exploded view)
assembly_explode  = 0.0;

// Show translucent ghost hardware mockups in "assembly" mode only (never exported in STLs)
show_ghost_hw     = true;

// Curve smoothness: 28 for fast interactive preview, 48-64 for final STL export
CURVE_FN          = 48;

// Fastener boss style in Front Shell:
//   "self_tap" = 1.75 mm pilot hole for M2x12/M2x14 screws directly into PLA+/PETG
//   "heat_set" = 3.20 mm hole for standard M2x4/M2x5 brass heat-set inserts
SCREW_BOSS_MODE   = "self_tap";

// Boolean overlap epsilon (prevents coplanar non-manifold faces in CSG)
EPS               = 0.05;

// ----------------------------------------------------------------------------
// 2. PRINT PROCESS & FDM TOLERANCES [CONFIRMED — 0.4 mm nozzle, 0.2 mm layers]
// ----------------------------------------------------------------------------
NOZZLE_D          = 0.40;  // [CONFIRMED] Standard FDM print shop nozzle
LAYER_H           = 0.20;  // [CONFIRMED] Standard layer height

TOL_FIT           = 0.30;  // [CONFIRMED] General FDM sliding/mating clearance
PCB_CLEAR_XY      = 0.40;  // [CONFIRMED] Per-side XY clearance around PCBs
LIP_CLEARANCE     = 0.30;  // [CONFIRMED] Radial clearance on shell alignment lip
LIP_H             = 1.20;  // [CONFIRMED] Alignment lip protrusion height
LIP_Z_CLEAR       = 0.30;  // [CONFIRMED] Extra Z groove depth so outer seam closes tight

WALL_T            = 2.40;  // [CONFIRMED] Nominal outer perimeter wall (6x 0.4mm nozzle)
BACK_FLOOR_T      = 2.20;  // [CONFIRMED] Solid flat back wall under LiPo bay
FRONT_FACE_T      = 2.00;  // [CONFIRMED] Nominal front faceplate thickness
EDGE_CHAMFER      = 1.60;  // [CONFIRMED] 45-deg pocket pebble bevel (support-free FDM)
OUTER_R           = 9.50;  // [CONFIRMED] Smooth pebble XY corner radius

// ----------------------------------------------------------------------------
// 3. CONFIRMED ERGONOMIC & HARDWARE-INDEPENDENT SPECS [CONFIRMED]
// ----------------------------------------------------------------------------
// Capacitive touch wall thinning (TTP223 behind PLA+/PETG wall)
TOUCH_WALL_T      = 1.20;  // [CONFIRMED] Minimum wall at dimple center (3x 0.4mm walls)
TOUCH_DIMPLE_D    = 0.35;  // [CONFIRMED] Exterior tactile dimple depth (subtle, support-free)
TOUCH_DIMPLE_W    = 10.5;  // [CONFIRMED] Tactile dimple span along Y
TOUCH_DIMPLE_H    = 6.5;   // [CONFIRMED] Tactile dimple span along Z

// Keyring split-ring lug on Top edge (+Y)
KEYRING_HOLE_D    = 5.50;  // [CONFIRMED] Clearance for standard keychain split ring
KEYRING_WALL      = 3.50;  // [CONFIRMED] Reinforced radial material around hole
KEYRING_THICK     = 5.50;  // [CONFIRMED] Lug Z thickness (prints flat on bed with Back Shell)
KEYRING_OFFSET_Y  = 4.00;  // [CONFIRMED] Hole center distance outside +Y shell wall

// M2 corner screws (4 corners)
SCREW_M2_CLEAR_D  = 2.30;  // [CONFIRMED] Back Shell M2 through-hole (FDM clearance)
SCREW_HEAD_D      = 4.40;  // [CONFIRMED] Counterbore for M2 SHCS / button-head screw
SCREW_HEAD_DEPTH  = 2.40;  // [CONFIRMED] Recessed head depth from Z=0
SCREW_PILOT_D     = 1.75;  // [CONFIRMED] Self-tapping M2 pilot hole in PLA+/PETG
SCREW_INSERT_D    = 3.20;  // [CONFIRMED] Standard M2 brass heat-set insert bore
SCREW_BOSS_OD     = (SCREW_BOSS_MODE == "heat_set") ? 6.00 : 5.60;

// LiPo safety cushion (Warning W1: smooth flat bay, zero sharp edges/ribs)
BATT_CUSHION_XY   = 1.50;  // [CONFIRMED] Generous protective foam/margin around each side
BATT_CUSHION_Z    = 1.50;  // [CONFIRMED] Bottom EVA foam + top Kapton/foam cushion
BATT_FENCE_T      = 1.60;  // [CONFIRMED] Smooth perimeter retention wall around LiPo bay
BATT_BAY_R        = 4.00;  // [CONFIRMED] Soft inner corner radius (matches LiPo pouch)

// ----------------------------------------------------------------------------
// 4. HARDWARE COMPONENT DIMENSIONS [ASSUMED — MEASURE BEFORE PRINT]
// ----------------------------------------------------------------------------

// --- 4a. 1.3" SH1106 I2C OLED Module (VCC-GND-SCL-SDA) ---
// NOTE: Standard 1.3" SH1106 glass is ~34.5mm wide along the 128px horizontal axis.
// Verify whether YOUR board's 35.4mm dimension is horizontal (X) or vertical (Y)!
OLED_PCB_W        = 35.40; // [ASSUMED — MEASURE BEFORE PRINT] Landscape X width
OLED_PCB_H        = 33.50; // [ASSUMED — MEASURE BEFORE PRINT] Portrait Y height
OLED_TOTAL_T      = 4.20;  // [ASSUMED — MEASURE BEFORE PRINT] Glass + PCB + rear SMDs
OLED_GLASS_W      = 34.50; // [ASSUMED — MEASURE BEFORE PRINT] Outer glass width
OLED_GLASS_H      = 23.00; // [ASSUMED — MEASURE BEFORE PRINT] Outer glass height
OLED_GLASS_T      = 1.50;  // [ASSUMED — MEASURE BEFORE PRINT] Glass thickness proud of PCB
OLED_ACTIVE_W     = 29.50; // [ASSUMED — MEASURE BEFORE PRINT] Visible 128px active width
OLED_ACTIVE_H     = 15.00; // [ASSUMED — MEASURE BEFORE PRINT] Visible 64px active height
OLED_WIN_MARGIN   = 0.50;  // [CONFIRMED] Viewing window margin per side around active area
OLED_WIN_OFFSET_Y = -1.50; // [ASSUMED — MEASURE BEFORE PRINT] Active center Y offset from PCB center
OLED_HOLE_DX      = 30.50; // [ASSUMED — MEASURE BEFORE PRINT] Mounting hole X spacing
OLED_HOLE_DY      = 28.50; // [ASSUMED — MEASURE BEFORE PRINT] Mounting hole Y spacing
OLED_PIN_SLOT_W   = 16.00; // [CONFIRMED] Top +Y wire exit slot for VCC-GND-SCL-SDA pads
OLED_FLEX_SLOT_W  = 18.00; // [CONFIRMED] Bottom -Y clearance notch for orange COF flex ribbon

// --- 4b. 800 mAh 1S LiPo Pouch Cell (typical 603048 / 603050 cell) ---
BATT_L            = 50.00; // [ASSUMED — MEASURE BEFORE PRINT] Cell length along X (incl. protection PCB)
BATT_W            = 30.00; // [ASSUMED — MEASURE BEFORE PRINT] Cell width along Y
BATT_T            = 6.50;  // [ASSUMED — MEASURE BEFORE PRINT] Cell thickness along Z

// --- 4c. ESP32-C3 Super Mini (16-pin Black) ---
MCU_W             = 18.00; // [ASSUMED — MEASURE BEFORE PRINT] Board width along X
MCU_L             = 22.50; // [ASSUMED — MEASURE BEFORE PRINT] Board length along Y
MCU_T             = 4.50;  // [ASSUMED — MEASURE BEFORE PRINT] Total height incl. USB-C port

// --- 4d. TP4056 Protected LiPo Charger Module (USB-C) ---
CHG_W             = 17.00; // [ASSUMED — MEASURE BEFORE PRINT] Board width along X
CHG_L             = 26.00; // [ASSUMED — MEASURE BEFORE PRINT] Board length along Y
CHG_T             = 4.00;  // [ASSUMED — MEASURE BEFORE PRINT] Total height incl. USB-C port

// --- 4e. USB-C Cutout Envelope (oversized to clear molded USB-C cable plugs) ---
USBC_CUT_W        = 12.00; // [ASSUMED — MEASURE BEFORE PRINT] Clears standard USB-C plug boot
USBC_CUT_H        = 6.40;  // [ASSUMED — MEASURE BEFORE PRINT] Vertical height from SPLIT_Z upward

// --- 4f. 2x TTP223 Capacitive Touch Modules (Left & Right walls) ---
TTP_L             = 15.00; // [ASSUMED — MEASURE BEFORE PRINT] Module length along Y
TTP_H             = 11.00; // [ASSUMED — MEASURE BEFORE PRINT] Module width/height along Z
TTP_T             = 2.50;  // [ASSUMED — MEASURE BEFORE PRINT] PCB + IC thickness along X

// --- 4g. MPU6050 GY-521 6-Axis IMU Module ---
MPU_W             = 21.00; // [ASSUMED — MEASURE BEFORE PRINT] Board length along X
MPU_L             = 16.00; // [ASSUMED — MEASURE BEFORE PRINT] Board width along Y
MPU_T             = 3.20;  // [ASSUMED — MEASURE BEFORE PRINT] PCB + sensor/header height
MPU_HOLE_DX       = 15.20; // [ASSUMED — MEASURE BEFORE PRINT] 2x M3 mounting hole pitch
MPU_HOLE_EDGE_Y   = 2.50;  // [ASSUMED — MEASURE BEFORE PRINT] Hole center distance from +Y PCB edge
MPU_PIN_D         = 2.60;  // [CONFIRMED] Guide pin diameter for 3.0mm GY-521 holes

// --- 4h. Mini Slide Switch (SS-12D00G3) ---
SW_BODY_W         = 9.00;  // [ASSUMED — MEASURE BEFORE PRINT] Switch metal body length along X
SW_BODY_D         = 4.50;  // [ASSUMED — MEASURE BEFORE PRINT] Switch body depth along Y
SW_BODY_H         = 3.50;  // [ASSUMED — MEASURE BEFORE PRINT] Switch body height along Z
SW_ACTUATOR_SLOT_W = 6.80; // [ASSUMED — MEASURE BEFORE PRINT] Travel slot width for slider knob
SW_ACTUATOR_SLOT_H = 3.80; // [ASSUMED — MEASURE BEFORE PRINT] Slider knob clearance height
SW_RECESS_W       = 11.50; // [CONFIRMED] Exterior recessed finger pocket width (prevents pocket flip)
SW_RECESS_DEPTH   = 1.40;  // [CONFIRMED] Exterior pocket recess depth into +Y wall

// ----------------------------------------------------------------------------
// 5. DERIVED ENCLOSURE ENVELOPE & INTERNAL LAYOUT [COMPUTED FROM ABOVE]
// ----------------------------------------------------------------------------
// Battery bay interior dimensions
BATT_BAY_X        = BATT_L + 2 * BATT_CUSHION_XY;   // 53.0 mm
BATT_BAY_Y        = BATT_W + 2 * BATT_CUSHION_XY;   // 33.0 mm
BATT_BAY_Z        = BATT_T + BATT_CUSHION_Z;        // 8.0 mm

// Wiring & mid-layer vertical clearance
MID_ELEC_Z        = max(MCU_T, max(CHG_T, MPU_T)) + 2.00; // 6.5 mm (PCBs + wire routing)
OLED_STACK_Z      = OLED_TOTAL_T + 0.60;                  // 4.8 mm (OLED + rear Kapton)

// Overall Outer Pebble Dimensions (74.0 x 54.0 x 24.0 mm with default assumptions)
CASE_W            = max(74.00, BATT_BAY_X + 2 * (WALL_T + TTP_T + 6.0));
CASE_H            = max(54.00, BATT_BAY_Y + 2 * (WALL_T + 8.1));
SPLIT_Z           = BACK_FLOOR_T + BATT_BAY_Z + 0.30;     // 10.50 mm (top of Back Shell)
CASE_D            = max(24.00, SPLIT_Z + MID_ELEC_Z + OLED_STACK_Z + FRONT_FACE_T);

// Interior cavity dimensions
INNER_W           = CASE_W - 2 * WALL_T;            // 69.2 mm
INNER_H           = CASE_H - 2 * WALL_T;            // 49.2 mm
INNER_R           = max(2.0, OUTER_R - WALL_T);     // 7.1 mm

// 4 Corner Screw Boss Positions (tucked cleanly into rounded corners, outside LiPo bay)
BOSS_X            = CASE_W / 2 - WALL_T - 4.80;     // +/- 29.8 mm
BOSS_Y            = CASE_H / 2 - WALL_T - 4.80;     // +/- 19.8 mm

// Electronics Layer Component Centers (X, Y) — zero overlap verified!
CHG_POS_X         = -13.50;                         // Bottom-Left (USB-C faces -Y)
CHG_POS_Y         = -INNER_H / 2 + CHG_L / 2;

MCU_POS_X         =  13.00;                         // Bottom-Right (USB-C faces -Y)
MCU_POS_Y         = -INNER_H / 2 + MCU_L / 2;

MPU_POS_X         =  -8.00;                         // Top-Left (2x holes outside LiPo bay)
MPU_POS_Y         =  INNER_H / 2 - MPU_L / 2 - 1.60;

SW_POS_X          =  17.00;                         // Top-Right (recessed switch on +Y wall)
SW_POS_Y          =  INNER_H / 2 - SW_BODY_D / 2;

// Touch Pocket Vertical Center (centered inside Front Shell side wall)
TOUCH_Z_CENTER    = (SPLIT_Z + (CASE_D - FRONT_FACE_T)) / 2; // 16.25 mm
TOUCH_POCKET_WALL = TOUCH_WALL_T + TOUCH_DIMPLE_D;           // 1.55 mm outside dimple, 1.20 mm at dimple center
