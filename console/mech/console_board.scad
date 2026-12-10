// McDebugin console board data for the case (console/hw/console.kicad_pcb, rev 0.3 draft,
// branch console-board working tree, 122 x 236 mm, read 2026-12-09 with pcbnew and confirmed by
// the console/hw agent: hood gap +3 mm, BNC 3 mm past the top edge).
//
// Coordinates here are KiCad board coordinates: origin at the board's top-left corner, x right,
// y DOWN (towards the keypad), mm. bxy() turns them into OpenSCAD coordinates (y up, origin at
// the board's bottom-left corner, z = 0 on the board's top copper).
//
// Values marked ASSUMED are not in the PCB file (part heights, display glass); measure them.

BW = 122.0;            // board width
BH = 236.0;            // board height
BR = 3.0;              // board corner radius
PCB_T = 1.6;

function bxy(p) = [p[0], BH - p[1]];

// --- Keypad: Cherry MX, 19.05 mm pitch. Centres from the footprint bounding boxes.
U = 19.05;
KEY_X0 = 32.475;       // column 0 centre
KEY_YF = 103.045;      // F row centre
KEY_Y1 = 126.055;     // row 1 (D E F A1) centre; rows 2..6 follow on the pitch
function key_c(c, r) = [KEY_X0 + c * U, r == 0 ? KEY_YF : KEY_Y1 + (r - 1) * U];
// [name, column, row, size]: size 1 = 1u, "h2" = 2u horizontal, "v2" = 2u vertical
KEYS = [
    ["F1", 0, 0, 1], ["F2", 1, 0, 1], ["F3", 2, 0, 1], ["F4", 3, 0, 1],
    ["D", 0, 1, 1], ["E", 1, 1, 1], ["F", 2, 1, 1], ["A1", 3, 1, 1],
    ["A", 0, 2, 1], ["B", 1, 2, 1], ["C", 2, 2, 1], ["A2", 3, 2, 1],
    ["7", 0, 3, 1], ["8", 1, 3, 1], ["9", 2, 3, 1], ["A3", 3, 3, 1],
    ["4", 0, 4, 1], ["5", 1, 4, 1], ["6", 2, 4, 1], ["A4", 3, 4, 1],
    ["1", 0, 5, 1], ["2", 1, 5, 1], ["3", 2, 5, 1],
    ["ENTER", 3, 5.5, "v2"],
    ["0", 0.5, 6, "h2"], ["A5", 2, 6, 1],
];

// --- Mounting holes, M3 plated (H1-H10)
HOLES = [
    ["H1", 4.05, 24.05], ["H2", 118.05, 32.05], ["H3", 4.05, 232.05], ["H4", 118.05, 232.05],
    ["H5", 12.9, 173.7], ["H6", 105.15, 173.7],
    ["H7", 42.0, 135.6], ["H8", 80.1, 135.6], ["H9", 42.0, 192.7], ["H10", 80.1, 192.7],
];

// --- Display module (AITRIP 3.5" ST7796S, 9-pin header J5 at its left end)
DISP_X = 13.5;  DISP_Y = 30.0;  DISP_W = 95.0;  DISP_H = 59.0;   // module PCB outline
DISP_SOCKET = 8.5;     // ASSUMED: female header height (module PCB underside above the board)
DISP_PCB_T = 1.6;
DISP_GLASS_T = 4.0;    // ASSUMED: LCD panel + backlight on the module PCB
DISP_TOP = DISP_SOCKET + DISP_PCB_T + DISP_GLASS_T;   // glass top above the board top
// Active area of a 3.5" 480x320 panel: 73.44 x 48.96 mm. Its offset inside the module is
// ASSUMED: centred in y, shifted right of the module centre (header on the left).
DISP_AA_W = 73.44;  DISP_AA_H = 48.96;
DISP_AA_DX = 3.0;      // ASSUMED: active-area centre minus module centre, x
DISP_AA_DY = 0.0;      // ASSUMED
DISP_GLASS_W = 85.0;  DISP_GLASS_H = 55.0;  // ASSUMED glass outline, same centre as the active area

// --- Status LEDs (0603, top side), top to bottom: PWR, LINK, CLK, TGT PWR, SD
LEDS = [["PWR", 7.05, 36.05], ["LINK", 7.05, 46.05], ["CLK", 7.05, 56.05],
        ["TGT", 7.05, 66.05], ["SD", 7.05, 76.05]];

// --- Edge connectors (top edge y = 0 unless noted). axis = connector axis position along the
// edge; z = axis height above the board top (ASSUMED from typical datasheets).
J1_X = 24.0;   J1_Z = 6.5;  J1_H = 11.0;     // DC barrel jack (CUI PJ-102AH class), face flush
J7_X = 58.05;  J7_Z = 7.6;  J7_H = 14.6;     // BNC TE 1478035, right angle, 3 mm past the edge
J4_X = 96.05;  J4_Z = 1.63; J4_H = 3.26;     // USB-C Amphenol 12401610E4-2A
// Left edge
SW1_Y = 12.0;  SW1_Z = 2.0;                  // EG1224 slide switch, actuator past the edge
SW1_FAB_Y = [5.05, 18.95];                   // F.Fab extent along the edge
J6_Y = 103.0;  J6_Z = 0.7;                   // microSD (DM3AT), card centre
J6_BOX = [0.0, 95.2, 17.8, 111.0];           // its body on the board (height unverified, ~1.5-2 mm)
// Right of the keypad (courtyards)
J2_BOX = [109.7, 129.3, 118.4, 136.8];       // SWD 2x5 1.27 mm (x0, y0, x1, y1)
J3_BOX = [112.2, 149.2, 115.9, 158.0];       // console UART 1x3 2.54 mm
SW2_XY = [114.05, 173.05];                   // RESET, TL3342
SW3_XY = [114.05, 193.05];                   // USER
TACT_H = 2.5;                                // ASSUMED: TL3342 actuator top (F160QG); no MPN yet
// Silkscreen along the bottom edge: title strip and the 9 x 6 mm write-in (serial) box
SERIAL_BOX = [104.2, 229.1, 113.3, 235.3];
