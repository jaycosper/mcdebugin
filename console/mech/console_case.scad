// McDebugin console case, rev 0.1 draft (2026-12-09).
//
// Two shells around the console PCB, parting line at the PCB's underside:
//   top    - raised display hood (top strip with the connectors + display), stepping down to a
//            switch-plate deck that holds the Cherry MX switches (plate top 5.0 mm above the PCB)
//   bottom - tray under the PCB with standoffs
// The PCB is the spine: every tile is screwed to it through the ten M3 holes (H1-H10).
//
// part = "assembly" | "exploded" | "top" | "bottom" | "top_tile" | "bottom_tile" | "tiles"
//   *_tile prints one tile (TILE = 0..5) in print orientation for a small printer;
//   "tiles" lays all twelve out for a picture. SPLIT = false gives one-piece shells
//   (JLC3DP / injection-moulding master).
//
// Board data (positions from the KiCad file, assumed part heights): console_board.scad.

include <console_board.scad>

part = "assembly";
TILE = 0;
SPLIT = true;
DEBUG_WINDOW = true;    // open window over J2 (SWD) / J3 (UART); false = closed blister
SHOW_DUMMIES = true;    // PCB, display, keycaps, connectors in assembly views

$fn = 48;
eps = 0.01;

// ---------------------------------------------------------------- case parameters
WALL = 2.0;             // side wall
GAP = 0.5;              // PCB edge to wall
OFF = WALL + GAP;
CH = 1.0;               // outer edge chamfer
SKIN = 2.0;             // hood top skin
PLATE_TOP = 5.0;        // MX spec: PCB top to plate top
PLATE_SKIN = 3.0;       // deck thickness (1.5 mm at the switch clips)
DECK_BOT = PLATE_TOP - PLATE_SKIN;
INNER_HI = max(DISP_TOP + 0.3, J7_H + 0.5);   // hood inner ceiling
TOP_HI = INNER_HI + SKIN;
BOT_GAP = 5.0;          // PCB underside to floor (THT leads)
FLOOR = 2.0;
Z_BOT = -PCB_T - BOT_GAP - FLOOR;            // case underside
STEP_Y = DISP_Y + DISP_H + 0.4;               // hood step wall, inner face (board y)
STEP_T = 2.0;                                 // step wall; F-row keycaps 2.5 mm away
STEP_Y_OUT = STEP_Y + STEP_T;

MX_CUT = 14.0;          // switch cut-out (add printer tolerance here if switches are tight)
CLIP_RELIEF = [6.0, 16.0];

// Seams for a 100 x 100 mm bed (board coordinates). Band 0 = hood, split at x 70 (between BNC
// and USB-C); bands 1-2 = deck, split at x 61.05 (between key columns 1 and 2).
SEAM_Y = [STEP_Y_OUT, 154.6];
SEAM_X = [70.0, KEY_X0 + 1.5 * U];

M3_CLEAR = 3.4;
M3_PILOT = 2.5;         // self-tapping into PLA; 4.0 for M3 heat-set inserts
BOSS_D = 6.5;           // fits the 7.1 mm free circle where four MX switches meet
HEAD_D = 6.2;           // ISO 7380 M3 button head (5.7) + clearance
HEAD_H = 2.0;
// H1/H2 are under the hood: screwed from below into tall bosses (M3x12).
// The rest are under the deck: screwed from the top into the tray (M3x10 button head,
// heads hidden under the keycaps / flush in the corners).
FROM_BELOW = ["H1", "H2"];

// ---------------------------------------------------------------- 2D helpers
module rrect(w, h, r) { translate([r, r]) offset(r = r) square([w - 2 * r, h - 2 * r]); }
module board2d(o = 0) { translate([-o, -o]) rrect(BW + 2 * o, BH + 2 * o, BR + o); }
module crect(c, s, r = 0.5) { translate(c - s / 2) rrect(s[0], s[1], r); }
// rectangle given in board coordinates (y down) as [x0, y0, x1, y1]
module brect(b, r = 0.5) { crect(bxy([(b[0] + b[2]) / 2, (b[1] + b[3]) / 2]),
                                 [b[2] - b[0], b[3] - b[1]], r); }
// band of board y [ya, yb] as a big 2D mask
module ymask(ya, yb) { translate([-50, BH - yb]) square([BW + 100, yb - ya]); }
module xmask(xa, xb) { translate([xa, -50]) square([xb - xa, BH + 100]); }

function from_below(n) = n == "H1" || n == "H2";

// ---------------------------------------------------------------- top shell
module chamfer_block(z0, z1, top = true) {
    hull() {
        translate([0, 0, top ? z0 : z0 + CH]) linear_extrude(z1 - z0 - CH) board2d(OFF);
        translate([0, 0, top ? z1 - CH : z0]) linear_extrude(CH) board2d(OFF - CH);
    }
}

AA_C = bxy([DISP_X + DISP_W / 2 + DISP_AA_DX, DISP_Y + DISP_H / 2 + DISP_AA_DY]);
WIN = [DISP_AA_W + 1.0, DISP_AA_H + 1.0];

module top_body() {
    intersection() { chamfer_block(-PCB_T, PLATE_TOP); linear_extrude(50, center = true) ymask(STEP_Y, 999); }
    intersection() { chamfer_block(-PCB_T, TOP_HI); linear_extrude(50, center = true) ymask(-999, STEP_Y_OUT); }
}

module top_hollow() {
    translate([0, 0, -PCB_T - 1]) linear_extrude(DECK_BOT + PCB_T + 1) board2d(GAP);
    translate([0, 0, -PCB_T - 1]) linear_extrude(INNER_HI + PCB_T + 1)
        intersection() { board2d(GAP); ymask(-999, STEP_Y); }
}

module top_internals() {
    // screw bosses
    for (h = HOLES) let(p = bxy([h[1], h[2]]))
        translate([p[0], p[1], 0])
            cylinder(d = from_below(h[0]) ? 7.0 : BOSS_D, h = (from_below(h[0]) ? INNER_HI : DECK_BOT) + eps);
    // light-pipe tubes over the status LEDs (1.75 mm clear filament as the pipe)
    for (l = LEDS) let(p = bxy([l[1], l[2]]))
        translate([p[0], p[1], 1.0]) cylinder(d = 4.0, h = INNER_HI);
    // display hold-down frame on the glass border (add 0.5 mm foam if it rattles)
    translate([0, 0, DISP_TOP + 0.3]) linear_extrude(INNER_HI - DISP_TOP - 0.3 + eps)
        difference() { crect(AA_C, [DISP_GLASS_W, DISP_GLASS_H]); crect(AA_C, WIN + [2, 2]); }
    // closed blister over the debug headers
    if (!DEBUG_WINDOW)
        translate([0, 0, DECK_BOT]) linear_extrude(9.5) offset(r = WALL) dbg2d();
}

module dbg2d() {
    offset(r = 1.0) brect([min(J2_BOX[0], J3_BOX[0]), J2_BOX[1], max(J2_BOX[2], J3_BOX[2]), J3_BOX[3]]);
}

// MX switch cut-out with clip relief underneath; 2u keys get stabiliser cut-outs.
module key_cut(k) {
    p = bxy(key_c(k[1], k[2]));
    rot = k[3] == "v2" ? 90 : 0;
    translate([p[0], p[1], 0]) rotate([0, 0, rot]) {
        translate([0, 0, DECK_BOT - 1]) linear_extrude(PLATE_SKIN + 2) square(MX_CUT, center = true);
        translate([0, 0, DECK_BOT - 1]) linear_extrude(1 + PLATE_SKIN - 1.5)
            square(CLIP_RELIEF, center = true);
        if (k[3] != 1) {
            for (s = [-1, 1]) translate([s * 11.938, -0.5, DECK_BOT - 1])
                linear_extrude(PLATE_SKIN + 2) square([7.2, 15.0], center = true);
            // relief for the stabiliser bar under the plate
            translate([0, 0, DECK_BOT - 1]) linear_extrude(1 + PLATE_SKIN - 1.5)
                square([31, 16], center = true);
        }
    }
}

// Printed flexure over a TL3342 tact switch: U-slot tongue, thinned, with a nub.
TONGUE = [7.0, 11.0];
module flex_cut(c) {
    p = bxy(c);
    translate([p[0], p[1] - 2.5, 0]) {
        translate([0, 0, DECK_BOT - 1]) linear_extrude(PLATE_SKIN + 2) difference() {
            translate([0, -0.8 / 2]) square(TONGUE + [1.6, 0.8], center = true);
            translate([0, 0.8]) square(TONGUE + [0, 0.8], center = true);
        }
        translate([0, 0, DECK_BOT - 1]) linear_extrude(1 + 1.8) square(TONGUE, center = true);
    }
}
module flex_nub(c) {
    p = bxy(c);
    translate([p[0], p[1], TACT_H + 0.3]) cylinder(d = 3.0, h = DECK_BOT + 1.8 - TACT_H - 0.3 + eps);
}

module engrave(txt, c, size, z, ha = "center", rot = 0) {
    p = bxy(c);
    translate([p[0], p[1], z - 0.6]) rotate([0, 0, rot]) linear_extrude(1)
        text(txt, size = size, font = "Liberation Sans:style=Bold", halign = ha, valign = "center");
}

module top_cutouts() {
    // display window with a 45 degree bezel
    translate([AA_C[0], AA_C[1], 0]) {
        translate([0, 0, INNER_HI - 1]) linear_extrude(SKIN + 2) square(WIN, center = true);
        hull() {
            translate([0, 0, TOP_HI - 1.2]) linear_extrude(eps) square(WIN, center = true);
            translate([0, 0, TOP_HI + eps]) linear_extrude(eps) square(WIN + [2.4, 2.4], center = true);
        }
    }
    for (k = KEYS) key_cut(k);
    // LED light-pipe holes
    for (l = LEDS) let(p = bxy([l[1], l[2]]))
        translate([p[0], p[1], 0]) cylinder(d = 1.9, h = TOP_HI + 1);
    // screw holes
    for (h = HOLES) let(p = bxy([h[1], h[2]])) translate([p[0], p[1], 0]) {
        if (from_below(h[0])) {
            translate([0, 0, -1]) cylinder(d = M3_PILOT, h = 9);
        } else {
            translate([0, 0, -1]) cylinder(d = M3_CLEAR, h = PLATE_TOP + 2);
            translate([0, 0, PLATE_TOP - HEAD_H]) cylinder(d = HEAD_D, h = HEAD_H + 1);
        }
    }
    if (DEBUG_WINDOW) translate([0, 0, -1]) linear_extrude(PLATE_TOP + 2) dbg2d();
    else translate([0, 0, -1]) linear_extrude(DECK_BOT + 9.5 - WALL + 1) dbg2d();
    flex_cut(SW2_XY);
    flex_cut(SW3_XY);
    // microSD J6 (height unverified): 1.5 mm relief under the deck, up to 3.5 mm above the PCB
    translate([0, 0, DECK_BOT - 1]) linear_extrude(1 + 1.5) offset(r = 0.5) brect(J6_BOX);
    // window onto the silkscreen serial-number box
    translate([0, 0, -1]) linear_extrude(PLATE_TOP + 2) offset(r = 0.4) brect(SERIAL_BOX);
    // labels
    for (l = LEDS) engrave(l[0], [l[1] + 2.6, l[2]], 2.4, TOP_HI, "left");
    engrave("5V DC", [J1_X, 4.0], 3.0, TOP_HI);
    engrave("PROBE", [J7_X, 4.0], 3.0, TOP_HI);
    engrave("POD", [J4_X, 4.0], 3.0, TOP_HI);
    engrave("McDebugin", [39.0, 17.0], 6.5, TOP_HI);   // left of the hood seam at x 70
    engrave("RST", [SW2_XY[0], SW2_XY[1] - 9.5], 2.4, PLATE_TOP);
    engrave("USR", [SW3_XY[0], SW3_XY[1] - 9.5], 2.4, PLATE_TOP);
    engrave("PWR", [3.5, 23.5], 2.4, TOP_HI, "center", 90);
}

// Openings in the walls, cut through both shells.
module edge_cutouts() {
    // top edge (board y = 0): plug bodies have to reach the flush-mounted jacks
    translate([J1_X, BH - 3, J1_Z]) rotate([-90, 0, 0]) cylinder(d = 10.5, h = 10);
    translate([J7_X, BH - 3, J7_Z]) rotate([-90, 0, 0]) cylinder(d = 16.0, h = 10);
    translate([J4_X, BH - 3, J4_Z]) rotate([-90, 0, 0]) linear_extrude(10)
        crect([0, 0], [12.5, 7.0], 2.5);
    // USB-C: recess the outer face so the receptacle face is <= 1 mm behind it
    translate([J4_X, BH + 1.0, J4_Z]) rotate([-90, 0, 0]) linear_extrude(10)
        crect([0, 0], [18.0, 11.0], 3.0);
    // left edge: power switch, microSD
    p1 = bxy([0, SW1_Y]);
    translate([-10, p1[1] - 4.5, SW1_Z - 2.5]) cube([12, 9.0, 5.0]);
    p6 = bxy([0, J6_Y]);
    translate([-10, p6[1] - 7.0, J6_Z - 1.3]) cube([12, 14.0, 2.6]);
}

module top_shell() {
    union() {
        difference() {
            union() { difference() { top_body(); top_hollow(); } top_internals(); }
            top_cutouts();
            edge_cutouts();
        }
        flex_nub(SW2_XY);
        flex_nub(SW3_XY);
    }
}

// ---------------------------------------------------------------- bottom shell
module bottom_shell() {
    difference() {
        union() {
            difference() {
                chamfer_block(Z_BOT, -PCB_T, top = false);
                translate([0, 0, Z_BOT + FLOOR]) linear_extrude(BOT_GAP + 1) board2d(GAP);
            }
            for (h = HOLES) let(p = bxy([h[1], h[2]]))
                translate([p[0], p[1], Z_BOT]) cylinder(d = 7.0, h = FLOOR + BOT_GAP);
        }
        for (h = HOLES) let(p = bxy([h[1], h[2]])) translate([p[0], p[1], Z_BOT]) {
            if (from_below(h[0])) {
                translate([0, 0, -1]) cylinder(d = M3_CLEAR, h = 20);
                translate([0, 0, -1]) cylinder(d = HEAD_D + 0.3, h = 3 + 1);
            } else {
                translate([0, 0, 1.0]) cylinder(d = M3_PILOT, h = 20);
            }
        }
        // rubber feet (10 mm), 1 mm recesses
        for (f = [[14, 14], [BW - 14, 14], [14, BH - 40], [BW - 14, BH - 40]])
            translate([f[0], f[1], Z_BOT - 1]) cylinder(d = 10.5, h = 2);
        edge_cutouts();
        translate([BW / 2, BH / 2, Z_BOT - eps]) mirror([1, 0, 0]) linear_extrude(0.6)
            text("McDebugin console - case rev 0.1", size = 5, font = "Liberation Sans:style=Bold",
                 halign = "center", valign = "center");
    }
}

// ---------------------------------------------------------------- tiling
// Tile n: band = floor(n / 2), side = n % 2 (0 = left). Returns the 2D mask in SCAD coords.
function band_y(b) = b == 0 ? [-999, SEAM_Y[0]] : b == 1 ? [SEAM_Y[0], SEAM_Y[1]] : [SEAM_Y[1], 999];
module tile_mask(n) {
    b = floor(n / 2); s = n % 2; sx = b == 0 ? SEAM_X[0] : SEAM_X[1];
    intersection() { ymask(band_y(b)[0], band_y(b)[1]); xmask(s == 0 ? -50 : sx, s == 0 ? sx : BW + 50); }
}
module tile_of(n) { intersection() { children(); linear_extrude(200, center = true) tile_mask(n); } }

// Print orientation: top tiles flipped (show face on the bed), bottom tiles floor down.
module top_tile_print(n) {
    b = floor(n / 2);
    zt = b == 0 ? TOP_HI : PLATE_TOP;
    translate([0, 0, zt]) rotate([180, 0, 0]) tile_of(n) top_shell();
}
module bottom_tile_print(n) { translate([0, 0, -Z_BOT]) tile_of(n) bottom_shell(); }

// ---------------------------------------------------------------- dummies (pictures only)
function keycol(n) = n == "ENTER" ? [0.80, 0.18, 0.15]
    : (len(n) == 2 && n[0] == "F") ? [0.95, 0.55, 0.15]
    : (len(n) == 2 && n[0] == "A") ? [0.32, 0.33, 0.36] : [0.88, 0.87, 0.83];
module keycap(k) {
    p = bxy(key_c(k[1], k[2]));
    sz = k[3] == "h2" ? [37.1, 18.0] : k[3] == "v2" ? [18.0, 37.1] : [18.0, 18.0];
    tz = sz - [5.5, 5.5];
    zb = PLATE_TOP + 4.0;
    // MX switch body (below and above the plate)
    color([0.12, 0.12, 0.13]) translate([p[0], p[1], 0]) {
        linear_extrude(PLATE_TOP) square(13.9, center = true);
        translate([0, 0, PLATE_TOP]) linear_extrude(4.2, scale = 0.75) square(15.0, center = true);
    }
    translate([p[0], p[1], zb]) {
        color(keycol(k[0])) hull() {
            linear_extrude(eps) crect([0, 0], sz, 1.0);
            translate([0, 0, 7.5]) linear_extrude(eps) crect([0, 0], tz, 1.5);
        }
        color(keycol(k[0]) == [0.88, 0.87, 0.83] ? [0.15, 0.15, 0.15] : [1, 1, 1])
            translate([0, 0, 7.5]) linear_extrude(0.3)
                text(k[0], size = len(k[0]) > 2 ? 3.2 : 5, font = "Liberation Sans:style=Bold",
                     halign = "center", valign = "center");
    }
}
module dummies() {
    color([0.1, 0.45, 0.2]) translate([0, 0, -PCB_T]) linear_extrude(PCB_T) board2d();
    // display module + screen showing the menu
    dc = bxy([DISP_X + DISP_W / 2, DISP_Y + DISP_H / 2]);
    color([0.1, 0.1, 0.12]) translate([dc[0], dc[1], DISP_SOCKET]) linear_extrude(DISP_PCB_T)
        square([DISP_W, DISP_H], center = true);
    color([0.05, 0.05, 0.07]) translate([AA_C[0], AA_C[1], DISP_SOCKET + DISP_PCB_T])
        linear_extrude(DISP_GLASS_T - 0.05) square([DISP_GLASS_W, DISP_GLASS_H], center = true);
    translate([AA_C[0], AA_C[1], DISP_TOP - 0.04]) {
        color([0.06, 0.12, 0.25]) linear_extrude(0.05) square([DISP_AA_W, DISP_AA_H], center = true);
        color([1.0, 0.8, 0.2]) translate([0, 9, 0]) linear_extrude(0.06)
            text("McDebugin", size = 7, font = "Liberation Sans:style=Bold Italic", halign = "center");
        color([0.7, 0.9, 1.0]) translate([0, -2, 0]) linear_extrude(0.06)
            text("Z80  LINK OK  5.02V", size = 3.2, font = "Liberation Mono:style=Bold", halign = "center");
        color([0.3, 0.8, 0.4]) for (i = [0 : 3]) translate([-27.5 + i * 18.3, -19, 0]) linear_extrude(0.06)
            crect([0, 0], [16, 6], 1);
    }
    for (k = KEYS) keycap(k);
    // connectors
    color([0.75, 0.75, 0.78]) translate([J7_X, BH - 6, J7_Z]) rotate([-90, 0, 0]) cylinder(d = 9.6, h = 6.5);
    color([0.75, 0.75, 0.78]) translate([J7_X - 7, BH - 22, 0]) cube([14, 16, J7_H]);
    color([0.12, 0.12, 0.12]) translate([J1_X - 4.5, BH - 14, 0]) cube([9, 14, J1_H]);
    color([0.75, 0.75, 0.78]) translate([J4_X, BH - 7.5, J4_Z]) rotate([-90, 0, 0]) linear_extrude(7.5)
        crect([0, 0], [8.94, 3.26], 1.6);
    // power switch actuator and status LEDs
    p1 = bxy([0, SW1_Y]);
    color([0.1, 0.1, 0.1]) translate([-7.5, p1[1] - 1.5, SW1_Z - 1.5]) cube([8, 3, 3]);
    for (l = LEDS) let(p = bxy([l[1], l[2]]))
        color(l[0] == "SD" ? [1, 0.8, 0.1] : [0.2, 1, 0.3]) translate([p[0], p[1], 0])
            cylinder(d = 1.75, h = TOP_HI + 0.2);
}

// ---------------------------------------------------------------- views
CASE_COL = [0.86, 0.86, 0.84];
BOT_COL = [0.25, 0.27, 0.30];

module top_parts() { if (SPLIT) for (n = [0 : 5]) tile_of(n) top_shell(); else top_shell(); }

if (part == "assembly") {
    color(CASE_COL) top_shell();
    color(BOT_COL) bottom_shell();
    if (SHOW_DUMMIES) dummies();
} else if (part == "exploded") {
    color(CASE_COL) translate([0, 0, 55]) top_shell();
    color(BOT_COL) translate([0, 0, -25]) bottom_shell();
    if (SHOW_DUMMIES) dummies();
} else if (part == "top") {
    top_shell();
} else if (part == "bottom") {
    bottom_shell();
} else if (part == "top_tile") {
    top_tile_print(TILE);
} else if (part == "bottom_tile") {
    bottom_tile_print(TILE);
} else if (part == "tiles") {
    // the twelve printed tiles, pulled apart by 12 mm at the seams; bottom shell to the right
    for (n = [0 : 5]) let(b = floor(n / 2), s = n % 2) {
        color(CASE_COL) translate([s * 12, -b * 12, 0]) tile_of(n) top_shell();
        color(BOT_COL) translate([BW + 40 + s * 12, -b * 12, -Z_BOT]) tile_of(n) bottom_shell();
    }
}
