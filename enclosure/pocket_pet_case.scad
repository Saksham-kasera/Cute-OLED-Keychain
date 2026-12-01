// ============================================================================
// ESP32-C3 Pocket Pet Keychain (v1) — 2-Piece Printable Enclosure
// File: enclosure/pocket_pet_case.scad
// ============================================================================
// Usage:
//   1. Edit physical measurements in `case_params.scad` (verify all [ASSUMED]
//      values with calipers before exporting!).
//   2. Set `render_mode` in `case_params.scad` or via OpenSCAD CLI `-D`:
//        "assembly"  -> Closed/exploded preview (+ optional ghost hardware)
//        "front"     -> Front Shell oriented flat face-down on Z=0 (export STL)
//        "back"      -> Back Shell oriented flat back-down on Z=0 (export STL)
//        "print_bed" -> Both shells laid out side-by-side on Z=0
//   3. Press F6 (Render) -> File -> Export as STL.
//      Designed for 0.4mm FDM nozzle, 0.2mm layers, ZERO supports required.
// ============================================================================

include <case_params.scad>;

$fn = CURVE_FN;

// ============================================================================
// GEOMETRY HELPERS
// ============================================================================

// Centered 2D rounded rectangle (manifold-safe radius clamping)
module rrect_2d(w, h, r) {
    rc = min(r, min(w, h) / 2 - 0.01);
    if (rc <= 0.05) {
        square([w, h], center = true);
    } else {
        hull() {
            for (sx = [-1, 1], sy = [-1, 1]) {
                translate([sx * (w / 2 - rc), sy * (h / 2 - rc)])
                    circle(r = rc);
            }
        }
    }
}

// 3D 45-degree chamfered pocket pebble solid from Z = 0 to Z = d
module pebble_solid(w, h, d, r, ch) {
    ch_safe = min(ch, d / 3);
    hull() {
        // Bottom bevel face at Z = 0
        linear_extrude(height = 0.02)
            rrect_2d(w - 2 * ch_safe, h - 2 * ch_safe, max(0.5, r - ch_safe));
        // Full body waist
        translate([0, 0, ch_safe])
            linear_extrude(height = d - 2 * ch_safe)
                rrect_2d(w, h, r);
        // Top bevel face at Z = d
        translate([0, 0, d - 0.02])
            linear_extrude(height = 0.02)
                rrect_2d(w - 2 * ch_safe, h - 2 * ch_safe, max(0.5, r - ch_safe));
    }
}

// Horizontal slice of the outer pebble contour between z0 and z1
module pebble_slice(z0, z1) {
    intersection() {
        pebble_solid(CASE_W, CASE_H, CASE_D, OUTER_R, EDGE_CHAMFER);
        translate([0, 0, z0])
            linear_extrude(height = z1 - z0)
                square([CASE_W + 4, CASE_H + 4], center = true);
    }
}

// 4 corner screw boss XY positions
function boss_coords() = [
    [-BOSS_X, -BOSS_Y],
    [ BOSS_X, -BOSS_Y],
    [-BOSS_X,  BOSS_Y],
    [ BOSS_X,  BOSS_Y]
];

// Exact anchor point on inner corner arc (45-deg diagonal, safely embedded 0.8mm into 2.4mm wall)
function corner_gusset_pt(pt) = [
    sign(pt[0]) * (CASE_W / 2 - OUTER_R + (INNER_R - 0.2) * 0.7071),
    sign(pt[1]) * (CASE_H / 2 - OUTER_R + (INNER_R - 0.2) * 0.7071)
];

// Regions where the mating alignment lip & groove must be interrupted
// (keeps Left/Right TTP223 walls full thickness and clears USB-C & Slide Switch)
module lip_keepout_mask(z0, h) {
    // Left & Right TTP223 touch wall zones
    for (sx = [-1, 1]) {
        translate([sx * (CASE_W / 2 - WALL_T / 2), 0, z0])
            linear_extrude(height = h)
                square([WALL_T + 4, TTP_L + 5.0], center = true);
    }
    // Bottom-Left TP4056 USB-C port zone
    translate([CHG_POS_X, -CASE_H / 2 + WALL_T / 2, z0])
        linear_extrude(height = h)
            square([USBC_CUT_W + 2.4, WALL_T + 4], center = true);
    // Bottom-Right ESP32-C3 Super Mini USB-C port zone
    translate([MCU_POS_X, -CASE_H / 2 + WALL_T / 2, z0])
        linear_extrude(height = h)
            square([USBC_CUT_W + 2.4, WALL_T + 4], center = true);
    // Top-Right Mini Slide Switch zone
    translate([SW_POS_X, CASE_H / 2 - WALL_T / 2, z0])
        linear_extrude(height = h)
            square([SW_RECESS_W + 2.4, WALL_T + 4], center = true);
}

// ============================================================================
// BACK SHELL (Z = 0 .. SPLIT_Z, plus alignment lip up to SPLIT_Z + LIP_H)
// Prints flat back-down on Z = 0 with ZERO supports.
// ============================================================================
module keyring_lug() {
    lug_cy = CASE_H / 2 + KEYRING_OFFSET_Y;
    lug_outer_r = KEYRING_HOLE_D / 2 + KEYRING_WALL;
    chamfer = 0.80;

    difference() {
        union() {
            // Reinforced lug body with top 45-deg edge chamfer (support-free)
            hull() {
                // Base flange seated cleanly inside +Y wall (no interior cavity intrusion)
                translate([0, CASE_H / 2 - 1.0, 0])
                    linear_extrude(height = KEYRING_THICK - chamfer)
                        square([lug_outer_r * 2 + 4.0, 2.0], center = true);
                translate([0, lug_cy, 0])
                    cylinder(r = lug_outer_r, h = KEYRING_THICK - chamfer);
                // Top chamfered cap
                translate([0, CASE_H / 2 - 1.0, KEYRING_THICK - 0.02])
                    linear_extrude(height = 0.02)
                        square([lug_outer_r * 2 + 2.4, 2.0], center = true);
                translate([0, lug_cy, KEYRING_THICK - 0.02])
                    cylinder(r = lug_outer_r - chamfer, h = 0.02);
            }
        }
        // 5.5 mm keyring split-ring hole with smooth entry chamfers
        translate([0, lug_cy, -EPS])
            cylinder(d = KEYRING_HOLE_D, h = KEYRING_THICK + 2 * EPS);
        // Top entry chamfer on hole
        translate([0, lug_cy, KEYRING_THICK - 0.7])
            cylinder(d1 = KEYRING_HOLE_D, d2 = KEYRING_HOLE_D + 1.4, h = 0.7 + EPS);
        // Bottom entry chamfer on hole (0.4 mm micro-chamfer prevents elephant foot)
        translate([0, lug_cy, -EPS])
            cylinder(d1 = KEYRING_HOLE_D + 0.8, d2 = KEYRING_HOLE_D, h = 0.4 + EPS);
    }
}

module back_shell() {
    fence_h       = BATT_BAY_Z - 0.40; // Smooth protective fence height (7.6 mm)
    fence_outer_x = BATT_BAY_X + 2 * BATT_FENCE_T;
    fence_outer_y = BATT_BAY_Y + 2 * BATT_FENCE_T;
    fence_outer_r = BATT_BAY_R + BATT_FENCE_T;

    difference() {
        union() {
            // 1. Hollow Back Shell outer tub (Z = 0 .. SPLIT_Z)
            difference() {
                pebble_slice(0, SPLIT_Z);
                translate([0, 0, BACK_FLOOR_T])
                    linear_extrude(height = SPLIT_Z - BACK_FLOOR_T + EPS)
                        rrect_2d(INNER_W, INNER_H, INNER_R);
            }

            // 2. Reinforced Top Keyring Lug (Z = 0 .. KEYRING_THICK)
            keyring_lug();

            // 3. Smooth Cushioned LiPo Bay Perimeter Fence (Warning W1: zero sharp ribs inside!)
            //    Completely flat floor at Z = BACK_FLOOR_T; soft R=4mm inner corners;
            //    generous wire-exit relief notch on -X/-Y side toward TP4056 B+/B- pads.
            difference() {
                translate([0, 0, BACK_FLOOR_T - EPS])
                    linear_extrude(height = fence_h + EPS)
                        rrect_2d(fence_outer_x, fence_outer_y, fence_outer_r);
                // Smooth inner battery cavity
                translate([0, 0, BACK_FLOOR_T - 2 * EPS])
                    linear_extrude(height = fence_h + 3 * EPS)
                        rrect_2d(BATT_BAY_X, BATT_BAY_Y, BATT_BAY_R);
                // Smooth battery lead wire-exit relief channel toward TP4056 (Bottom-Left)
                translate([CHG_POS_X, -BATT_BAY_Y / 2 - BATT_FENCE_T / 2, BACK_FLOOR_T + 1.5])
                    linear_extrude(height = fence_h)
                        square([10.0, BATT_FENCE_T + 2.0], center = true);
            }

            // 4. Bottom Support Ledges & Side Guide Rails for TP4056 and ESP32-C3 Super Mini
            //    (Sits in bottom margin outside LiPo bay: Y = -INNER_H/2 .. -fence_outer_y/2)
            ledge_y0 = -INNER_H / 2;
            ledge_y1 = -fence_outer_y / 2 - 0.30;
            ledge_d  = max(2.0, ledge_y1 - ledge_y0);
            ledge_cy = (ledge_y0 + ledge_y1) / 2;

            // TP4056 support ledge + outer X guide ribs
            translate([CHG_POS_X, ledge_cy, BACK_FLOOR_T - EPS])
                linear_extrude(height = SPLIT_Z - BACK_FLOOR_T + EPS)
                    square([CHG_W + 2 * PCB_CLEAR_XY + 2.4, ledge_d], center = true);
            for (sx = [-1, 1]) {
                translate([CHG_POS_X + sx * (CHG_W / 2 + PCB_CLEAR_XY + 0.6), ledge_cy, SPLIT_Z - EPS])
                    linear_extrude(height = 1.2 + EPS)
                        square([1.2, ledge_d - 0.8], center = true);
            }

            // ESP32-C3 Super Mini support ledge + outer X guide ribs
            translate([MCU_POS_X, ledge_cy, BACK_FLOOR_T - EPS])
                linear_extrude(height = SPLIT_Z - BACK_FLOOR_T + EPS)
                    square([MCU_W + 2 * PCB_CLEAR_XY + 2.4, ledge_d], center = true);
            for (sx = [-1, 1]) {
                translate([MCU_POS_X + sx * (MCU_W / 2 + PCB_CLEAR_XY + 0.6), ledge_cy, SPLIT_Z - EPS])
                    linear_extrude(height = 1.2 + EPS)
                        square([1.2, ledge_d - 0.8], center = true);
            }

            // 5. MPU6050 GY-521 Mounting Posts + Alignment Pins (strictly outside LiPo bay!)
            mpu_hole_y = MPU_POS_Y + MPU_L / 2 - MPU_HOLE_EDGE_Y;
            for (sx = [-1, 1]) {
                hx = MPU_POS_X + sx * (MPU_HOLE_DX / 2);
                translate([hx, mpu_hole_y, BACK_FLOOR_T - EPS])
                    cylinder(d = 4.4, h = SPLIT_Z - BACK_FLOOR_T + 0.3 + EPS);
                // Guide pin slipping through GY-521 3.0 mm mounting holes
                translate([hx, mpu_hole_y, SPLIT_Z + 0.3 - EPS])
                    cylinder(d1 = MPU_PIN_D, d2 = MPU_PIN_D - 0.3, h = 2.4 + EPS);
            }

            // 6. Mini Slide Switch (SS-12D00G3) Backstop Cradle (strictly outside LiPo bay!)
            sw_ledge_y0 = INNER_H / 2 - SW_BODY_D - 1.60;
            sw_ledge_y1 = INNER_H / 2;
            sw_ledge_cy = (sw_ledge_y0 + sw_ledge_y1) / 2;
            // Base seat under switch up to SPLIT_Z
            translate([SW_POS_X, sw_ledge_cy, BACK_FLOOR_T - EPS])
                linear_extrude(height = SPLIT_Z - BACK_FLOOR_T + EPS)
                    square([SW_BODY_W + 2.8, sw_ledge_y1 - sw_ledge_y0], center = true);
            // Backstop rib preventing switch from pushing inward
            translate([SW_POS_X, INNER_H / 2 - SW_BODY_D - 0.80, SPLIT_Z - EPS])
                linear_extrude(height = SW_BODY_H + EPS)
                    square([SW_BODY_W + 2.8, 1.6], center = true);
            // Left/Right switch side retaining ears (0.3mm inset from Front Shell inner wall)
            for (sx = [-1, 1]) {
                translate([SW_POS_X + sx * (SW_BODY_W / 2 + 0.70), INNER_H / 2 - SW_BODY_D / 2 - 0.15, SPLIT_Z - EPS])
                    linear_extrude(height = SW_BODY_H + EPS)
                        square([1.4, SW_BODY_D - 0.30], center = true);
            }

            // 7. 4 Corner M2 Screw Boss Columns (blended cleanly into corner walls)
            for (pt = boss_coords()) {
                gp = corner_gusset_pt(pt);
                translate([pt[0], pt[1], BACK_FLOOR_T - EPS])
                    cylinder(d = SCREW_BOSS_OD, h = SPLIT_Z - BACK_FLOOR_T + EPS);
                // Gusset bridge anchored cleanly into rounded inner corner arc
                hull() {
                    translate([pt[0], pt[1], BACK_FLOOR_T - EPS])
                        cylinder(d = 3.6, h = SPLIT_Z - BACK_FLOOR_T + EPS);
                    translate([gp[0], gp[1], BACK_FLOOR_T - EPS])
                        cylinder(d = 2.0, h = SPLIT_Z - BACK_FLOOR_T + EPS);
                }
            }

            // 8. Interrupted Alignment Lip (Z = SPLIT_Z .. SPLIT_Z + LIP_H)
            //    Inset 1.40 mm from outer edge, 1.00 mm thick -> mates with Front Shell
            //    groove with 0.30 mm radial FDM clearance.
            difference() {
                translate([0, 0, SPLIT_Z - EPS])
                    linear_extrude(height = LIP_H + EPS)
                        difference() {
                            rrect_2d(CASE_W - 2 * 1.40, CASE_H - 2 * 1.40, max(1.0, OUTER_R - 1.40));
                            rrect_2d(INNER_W, INNER_H, INNER_R);
                        }
                lip_keepout_mask(SPLIT_Z - 2 * EPS, LIP_H + 4 * EPS);
            }
        }

        // --- SUBTRACTIONS ON BACK SHELL ---

        // A. 4x M2 Counterbored Through-Holes (with 45-deg self-supporting cone step!)
        for (pt = boss_coords()) {
            // Clearance shaft all the way through Back Shell
            translate([pt[0], pt[1], -EPS])
                cylinder(d = SCREW_M2_CLEAR_D, h = SPLIT_Z + 2 * EPS);
            // Recessed counterbore for M2 head
            translate([pt[0], pt[1], -EPS])
                cylinder(d = SCREW_HEAD_D, h = SCREW_HEAD_DEPTH + EPS);
            // 45-degree conical transition (prints cleanly without bridging sag!)
            cone_h = (SCREW_HEAD_D - SCREW_M2_CLEAR_D) / 2;
            translate([pt[0], pt[1], SCREW_HEAD_DEPTH - EPS])
                cylinder(d1 = SCREW_HEAD_D, d2 = SCREW_M2_CLEAR_D, h = cone_h + EPS);
        }

        // B. Subtle 0.4 mm debossed port-alignment chevrons on outer Back face
        //    (Strictly outside LiPo bay floor at Y = -21.5 mm; leaves 1.8 mm solid wall)
        for (px = [CHG_POS_X, MCU_POS_X]) {
            translate([px, -CASE_H / 2 + 5.0, -EPS])
                linear_extrude(height = 0.40 + EPS)
                    polygon(points = [[-2.0, 1.4], [2.0, 1.4], [0, -1.2]]);
        }
    }
}

// ============================================================================
// FRONT SHELL (Z = SPLIT_Z .. CASE_D)
// Prints flat face-down (Z = CASE_D on build plate) with ZERO supports.
// ============================================================================
module front_shell() {
    front_inner_z = CASE_D - FRONT_FACE_T;

    // OLED dimensions & offsets
    oled_win_w    = OLED_ACTIVE_W + 2 * OLED_WIN_MARGIN;
    oled_win_h    = OLED_ACTIVE_H + 2 * OLED_WIN_MARGIN;
    oled_cradle_w = OLED_PCB_W + 2 * PCB_CLEAR_XY;
    oled_cradle_h = OLED_PCB_H + 2 * PCB_CLEAR_XY;
    oled_wall_t   = 1.60;
    oled_wall_h   = OLED_TOTAL_T + 0.40; // Surrounds OLED PCB inside Front Shell
    glass_recess  = 0.60;                // Shallow recess inside 2.0mm front face (leaves 1.4mm bezel)
    bevel_depth   = 1.20;                // 45-deg exterior bezel chamfer (support-free!)

    // TTP223 pocket geometry (guaranteed >= TOUCH_WALL_T = 1.20 mm at dimple center!)
    ttp_slot_y    = TTP_L + 0.60;
    ttp_slot_x    = TTP_T + 0.40;
    ttp_outer_x   = CASE_W / 2 - TOUCH_POCKET_WALL;      // Pocket floor (1.55 mm from outer surface)
    ttp_inner_x   = ttp_outer_x - ttp_slot_x;            // Inner edge of TTP223 board
    ttp_rail_t    = 1.40;

    // Front screw boss hole diameter
    boss_bore_d   = (SCREW_BOSS_MODE == "heat_set") ? SCREW_INSERT_D : SCREW_PILOT_D;

    difference() {
        union() {
            // 1. Hollow Front Shell outer cap (Z = SPLIT_Z .. CASE_D)
            difference() {
                pebble_slice(SPLIT_Z, CASE_D);
                translate([0, 0, SPLIT_Z - EPS])
                    linear_extrude(height = front_inner_z - SPLIT_Z + EPS)
                        rrect_2d(INNER_W, INNER_H, INNER_R);
            }

            // 2. 4 Corner M2 Screw Bosses (descend from front interior ceiling to SPLIT_Z)
            gusset_z0 = SPLIT_Z + LIP_H + LIP_Z_CLEAR;
            for (pt = boss_coords()) {
                gp = corner_gusset_pt(pt);
                translate([pt[0], pt[1], SPLIT_Z])
                    cylinder(d = SCREW_BOSS_OD, h = front_inner_z - SPLIT_Z + EPS);
                // Corner gusset bridge above the alignment lip groove (zero lip interference)
                hull() {
                    translate([pt[0], pt[1], gusset_z0])
                        cylinder(d = 3.6, h = front_inner_z - gusset_z0 + EPS);
                    translate([gp[0], gp[1], gusset_z0])
                        cylinder(d = 2.0, h = front_inner_z - gusset_z0 + EPS);
                }
            }

            // 3. 1.3" SH1106 OLED Mounting Cradle + 4x Standoffs + Alignment Pegs
            //    Perimeter cradle frame with +Y wire exit slot & -Y flex ribbon notch
            difference() {
                translate([0, 0, front_inner_z - oled_wall_h])
                    linear_extrude(height = oled_wall_h + EPS)
                        difference() {
                            rrect_2d(oled_cradle_w + 2 * oled_wall_t, oled_cradle_h + 2 * oled_wall_t, 2.5);
                            rrect_2d(oled_cradle_w, oled_cradle_h, 1.2);
                        }
                // +Y Top wire clearance slot for 4-pin VCC-GND-SCL-SDA solder wires
                translate([0, oled_cradle_h / 2 + oled_wall_t / 2, front_inner_z - oled_wall_h - EPS])
                    linear_extrude(height = oled_wall_h + 2 * EPS)
                        square([OLED_PIN_SLOT_W, oled_wall_t + 2.0], center = true);
                // -Y Bottom clearance slot for orange COF flex ribbon cable
                translate([0, -oled_cradle_h / 2 - oled_wall_t / 2, front_inner_z - oled_wall_h - EPS])
                    linear_extrude(height = oled_wall_h + 2 * EPS)
                        square([OLED_FLEX_SLOT_W, oled_wall_t + 2.0], center = true);
            }

            // 4x OLED Corner Standoff Shoulders + Alignment Pegs
            // (Shoulders support PCB at glass thickness; pegs align PCB without risking front-face screw pierce)
            oled_standoff_h = max(0.8, OLED_GLASS_T - glass_recess);
            for (sx = [-1, 1], sy = [-1, 1]) {
                ox = sx * (OLED_HOLE_DX / 2);
                oy = sy * (OLED_HOLE_DY / 2);
                // Standoff shoulder
                translate([ox, oy, front_inner_z - oled_standoff_h])
                    cylinder(d = 4.2, h = oled_standoff_h + EPS);
                // Alignment peg (slips through ~2.2mm OLED PCB corner holes)
                translate([ox, oy, front_inner_z - oled_standoff_h - 2.6])
                    cylinder(d1 = 1.5, d2 = 1.8, h = 2.6 + EPS);
            }

            // 4. Left & Right TTP223 Vertical Retainer C-Rails
            //    Prints straight up vertically when Front Shell is face-down (ZERO overhangs!)
            for (sx = [-1, 1]) {
                // Upper & lower Y end-stops framing the 15mm TTP223 module
                for (sy = [-1, 1]) {
                    // Side end-wall
                    translate([sx * ((ttp_outer_x + ttp_inner_x - ttp_rail_t) / 2),
                               sy * (ttp_slot_y / 2 + ttp_rail_t / 2),
                               SPLIT_Z + 0.40])
                        linear_extrude(height = front_inner_z - (SPLIT_Z + 0.40) + EPS)
                            square([ttp_slot_x + ttp_rail_t, ttp_rail_t], center = true);
                    // Inner lip gripping 1.6 mm of the TTP223 edge (leaves center open for wires!)
                    translate([sx * (ttp_inner_x - ttp_rail_t / 2),
                               sy * (ttp_slot_y / 2 - 0.80),
                               SPLIT_Z + 0.40])
                        linear_extrude(height = front_inner_z - (SPLIT_Z + 0.40) + EPS)
                            square([ttp_rail_t, 1.60 + ttp_rail_t], center = true);
                }
            }
        }

        // --- SUBTRACTIONS ON FRONT SHELL ---

        // A. Interrupted Lip Alignment Groove (HOLLOW RING ONLY — preserves all 4 screw bosses!)
        //    Outer skirt remains 1.10 mm thick; groove is 1.50 mm deep (0.30 mm deeper than LIP_H)
        //    with 0.30 mm radial clearance to the Back Shell raised lip.
        difference() {
            translate([0, 0, SPLIT_Z - EPS])
                linear_extrude(height = LIP_H + LIP_Z_CLEAR + EPS)
                    difference() {
                        rrect_2d(CASE_W - 2 * 1.10, CASE_H - 2 * 1.10, max(1.0, OUTER_R - 1.10));
                        rrect_2d(INNER_W - 0.10, INNER_H - 0.10, max(1.0, INNER_R - 0.05));
                    }
            lip_keepout_mask(SPLIT_Z - 2 * EPS, LIP_H + LIP_Z_CLEAR + 4 * EPS);
        }

        // B. OLED Active Viewing Window + 45-deg Exterior Bezel Chamfer + Interior Glass Pocket
        // Through-window opening
        translate([0, OLED_WIN_OFFSET_Y, front_inner_z - EPS])
            linear_extrude(height = FRONT_FACE_T + 2 * EPS)
                rrect_2d(oled_win_w, oled_win_h, 1.0);

        // 45-degree exterior bezel chamfer (wide viewing angles + 100% support-free FDM!)
        hull() {
            translate([0, OLED_WIN_OFFSET_Y, CASE_D - bevel_depth])
                linear_extrude(height = 0.02)
                    rrect_2d(oled_win_w, oled_win_h, 1.0);
            translate([0, OLED_WIN_OFFSET_Y, CASE_D + EPS])
                linear_extrude(height = 0.02)
                    rrect_2d(oled_win_w + 2 * bevel_depth, oled_win_h + 2 * bevel_depth, 1.0 + bevel_depth);
        }

        // Shallow interior glass pocket (recesses glass 0.60 mm behind 1.40 mm bezel)
        translate([0, OLED_WIN_OFFSET_Y, front_inner_z - EPS])
            linear_extrude(height = glass_recess + EPS)
                rrect_2d(OLED_GLASS_W + 0.40, OLED_GLASS_H + 0.40, 1.0);

        // C. Left & Right TTP223 Thinned Internal Wall Pockets + Exterior Tactile Dimples
        for (sx = [-1, 1]) {
            // Internal wall thinning pocket (cuts outer wall down to TOUCH_POCKET_WALL = 1.55 mm)
            pocket_depth = max(0.2, ttp_outer_x - INNER_W / 2);
            translate([sx * (INNER_W / 2 + pocket_depth / 2 - 0.5), 0, SPLIT_Z - EPS])
                linear_extrude(height = front_inner_z - SPLIT_Z + EPS)
                    square([pocket_depth + 1.0, ttp_slot_y], center = true);

            // Subtle exterior oval tactile dimple centered on TTP223 pad
            // Remaining wall at dimple center = TOUCH_POCKET_WALL - TOUCH_DIMPLE_D = TOUCH_WALL_T (1.20 mm!)
            translate([sx * (CASE_W / 2), 0, TOUCH_Z_CENTER])
                scale([TOUCH_DIMPLE_D, TOUCH_DIMPLE_W / 2, TOUCH_DIMPLE_H / 2])
                    sphere(r = 1.0);
        }

        // D. Bottom-Left (TP4056) & Bottom-Right (ESP32-C3 Super Mini) USB-C U-Notch Cutouts
        //    Open at SPLIT_Z -> 100% support-free when printed face-down!
        for (ux = [CHG_POS_X, MCU_POS_X]) {
            // Rounded-top U-slot through -Y wall
            translate([ux, -CASE_H / 2 + WALL_T / 2, SPLIT_Z - EPS])
                rotate([90, 0, 0])
                    linear_extrude(height = WALL_T + 4.0, center = true)
                        hull() {
                            // Bottom flat edge at SPLIT_Z (open to Back Shell mating face)
                            translate([0, 0.5])
                                square([USBC_CUT_W, 1.0], center = true);
                            // Rounded upper corners clearing USB-C plug boot
                            for (sx = [-1, 1]) {
                                translate([sx * (USBC_CUT_W / 2 - 2.0), USBC_CUT_H - 2.0])
                                    circle(r = 2.0);
                            }
                        }
        }

        // E. Top-Right Recessed Mini Slide Switch Pocket & Actuator U-Slot (SS-12D00G3)
        //    Open at SPLIT_Z -> 100% support-free; recessed 1.4 mm to prevent accidental pocket flip!
        // Exterior finger recess pocket
        translate([SW_POS_X, CASE_H / 2 - SW_RECESS_DEPTH / 2 + EPS, SPLIT_Z - EPS])
            linear_extrude(height = SW_ACTUATOR_SLOT_H + 1.60 + EPS)
                square([SW_RECESS_W, SW_RECESS_DEPTH + 2 * EPS], center = true);
        // Through-wall actuator slot
        translate([SW_POS_X, CASE_H / 2 - WALL_T / 2, SPLIT_Z - EPS])
            linear_extrude(height = SW_ACTUATOR_SLOT_H + EPS)
                square([SW_ACTUATOR_SLOT_W, WALL_T + 2.0], center = true);

        // F. 4x Corner M2 Screw Pilot / Heat-Set Insert Bores
        //    Stops 3.5 mm below outer front face (never dimples or pierces front face!)
        bore_h = (CASE_D - 3.50) - SPLIT_Z;
        for (pt = boss_coords()) {
            translate([pt[0], pt[1], SPLIT_Z - EPS])
                cylinder(d = boss_bore_d, h = bore_h + EPS);
            // Tiny 0.5 mm lead-in chamfer for easy screw/insert start
            translate([pt[0], pt[1], SPLIT_Z - EPS])
                cylinder(d1 = boss_bore_d + 0.8, d2 = boss_bore_d, h = 0.5 + EPS);
        }
    }
}

// ============================================================================
// GHOST HARDWARE VISUALIZATION (Preview-only in "assembly" mode; never in STL)
// ============================================================================
module ghost_hardware() {
    // 1. 800 mAh 1S LiPo Pouch (Silver)
    %color("Silver", 0.55)
        translate([0, 0, BACK_FLOOR_T + BATT_CUSHION_Z / 2 + BATT_T / 2])
            cube([BATT_L, BATT_W, BATT_T], center = true);

    // 2. TP4056 Charger Module (Blue)
    %color("RoyalBlue", 0.65)
        translate([CHG_POS_X, CHG_POS_Y, SPLIT_Z + CHG_T / 2])
            cube([CHG_W, CHG_L, CHG_T], center = true);

    // 3. ESP32-C3 Super Mini (Dark Slate)
    %color("DimGray", 0.70)
        translate([MCU_POS_X, MCU_POS_Y, SPLIT_Z + MCU_T / 2])
            cube([MCU_W, MCU_L, MCU_T], center = true);

    // 4. MPU6050 GY-521 IMU (Teal)
    %color("SteelBlue", 0.65)
        translate([MPU_POS_X, MPU_POS_Y, SPLIT_Z + 0.3 + MPU_T / 2])
            cube([MPU_W, MPU_L, MPU_T], center = true);

    // 5. Mini Slide Switch SS-12D00G3 (Charcoal)
    %color("Black", 0.70)
        translate([SW_POS_X, SW_POS_Y, SPLIT_Z + SW_BODY_H / 2])
            cube([SW_BODY_W, SW_BODY_D, SW_BODY_H], center = true);

    // 6. Left & Right TTP223 Capacitive Touch Modules (Crimson)
    for (sx = [-1, 1]) {
        %color("Crimson", 0.65)
            translate([sx * (CASE_W / 2 - TOUCH_POCKET_WALL - TTP_T / 2 - 0.1), 0, TOUCH_Z_CENTER])
                cube([TTP_T, TTP_L, TTP_H], center = true);
    }

    // 7. 1.3" SH1106 OLED Module (Navy PCB + Cyan active glass)
    %color("MidnightBlue", 0.65)
        translate([0, 0, CASE_D - FRONT_FACE_T - OLED_TOTAL_T / 2])
            cube([OLED_PCB_W, OLED_PCB_H, OLED_TOTAL_T], center = true);
    %color("Cyan", 0.80)
        translate([0, OLED_WIN_OFFSET_Y, CASE_D - FRONT_FACE_T + 0.2])
            cube([OLED_ACTIVE_W, OLED_ACTIVE_H, 0.8], center = true);
}

// ============================================================================
// TOP-LEVEL RENDER DISPATCHER
// ============================================================================
if (render_mode == "assembly") {
    color("SlateGray", 0.90)
        back_shell();
    translate([0, 0, assembly_explode])
        color("LightSteelBlue", 0.82)
            front_shell();
    if (show_ghost_hw) {
        ghost_hardware();
    }
} else if (render_mode == "front") {
    // Oriented flat face-down on Z = 0 build plate (ZERO supports)
    translate([0, 0, CASE_D])
        rotate([180, 0, 0])
            front_shell();
} else if (render_mode == "back") {
    // Oriented flat back-down on Z = 0 build plate (ZERO supports)
    back_shell();
} else if (render_mode == "print_bed") {
    // Both shells side-by-side flat on Z = 0 (10 mm gap)
    gap = 10.0;
    translate([-(CASE_W / 2 + gap / 2), 0, 0])
        back_shell();
    translate([ (CASE_W / 2 + gap / 2), 0, CASE_D])
        rotate([180, 0, 0])
            front_shell();
} else {
    echo(str("ERROR: Unknown render_mode='", render_mode, "'. Use 'assembly', 'front', 'back', or 'print_bed'."));
}
