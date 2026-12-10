# Console case (mechanical), rev 0.1 draft

This is a parametric OpenSCAD case for the console board (`../hw/console.kicad_pcb`, rev 0.3,
122 × 236 mm). The first prototype prints in tiles on a 100 × 100 mm PLA printer. The same model
exports one-piece shells for a production process (JLC3DP: MJF nylon or SLA resin), or as a
master for injection-moulding quotes.

![assembly](img/case_front.png)

| File | Contents |
|------|----------|
| `console_board.scad` | Board data: key, hole, connector, LED and display positions. They were read from the `.kicad_pcb` with pcbnew and checked with the console/hw agent. Part heights marked ASSUMED still need measuring. |
| `console_case.scad` | The case. `part = assembly \| exploded \| top \| bottom \| top_tile \| bottom_tile \| tiles`, `TILE = 0..5`, plus the `SPLIT` and `DEBUG_WINDOW` options. |
| `build.sh` | Exports `stl/` (12 tiles and 2 one-piece shells, about 3 min) and `img/`. `./build.sh images` renders only the pictures. |
| `img/` | Preview renders: front, top, connectors, left side, exploded, tiles, bottom. |

## Design

The case is two shells, split at the PCB's underside. The PCB is the spine: every part screws to
it.

- **Top shell, hood:** a raised hood over the connector strip and the display. The top is
  17.1 mm above the PCB, and its 2 mm skin clears the BNC (about 14.6 mm tall).
  - **Display window:** 74.4 × 50.0 mm, with a 45° bezel. A frame inside presses on the glass
    border, so the module can't lift off its header socket.
  - **Status LEDs:** a Ø 1.9 mm hole and a tube over each of the five status LEDs. Push in
    1.75 mm clear PLA filament as light pipes. The LEDs are labelled PWR, LINK, CLK, TGT and SD.
- **Top shell, switch-plate deck:** a deck in front of the hood that is also the MX switch plate.
  - **Height:** the plate top is 5.0 mm above the PCB, to the MX spec. The deck is 3 mm thick and
    thins to 1.5 mm under each switch's clips.
  - **2u keys:** the 0 and ENTER keys get cut-outs for plate-mount Cherry stabilisers.
  - **Step wall:** a 2 mm wall between the hood and the F row, with 2.5 mm clearance to the F-row
    keycaps.
- **Bottom tray:** a 2 mm floor and 5 mm of space under the PCB for the THT leads. It has a
  standoff under each of the ten holes and four 10 mm recesses for rubber feet.
- **Screws:**

  | Holes | Screw | Fitting |
  |-------|-------|---------|
  | H1, H2 (under the hood) | M3 × 12 | From below, through the tray, into Ø 2.5 mm pilot holes in tall bosses |
  | H3–H10 (under the deck) | M3 × 10 ISO 7380 button head | From the top, through the deck, into Ø 2.5 mm pilots in the tray standoffs |

  - The H3–H10 heads sit flush in 2 mm counterbores. The four between the keys are hidden under
    the keycaps.
  - For heat-set inserts, set `M3_PILOT = 4.0`.
- **Openings:**

  | Opening | Location | Size |
  |---------|----------|------|
  | DC jack | Top edge | Ø 10.5 mm |
  | BNC | Top edge | Ø 16 mm. The jack sticks 3 mm out past the board edge, so the bayonet clears the wall. |
  | USB-C | Top edge | 12.5 × 7 mm, in a 1.5 mm recess so the receptacle face is 1 mm behind the outer surface |
  | Power switch | Left side | 9 × 5 mm slot |
  | microSD | Left side | 14 × 2.6 mm slot |
  | J2 (SWD) and J3 (UART) | Deck | Open window. Set `DEBUG_WINDOW = false` for a closed blister instead. |
  | RESET, USER | Deck | Printed flexure tongues, each with a nub over its TL3342 switch |
  | Serial box | Deck | Window onto the silkscreen write-in box |

## Printing on a 100 × 100 mm bed

`SPLIT = true` divides each shell into six tiles: the hood band is split at x = 70 (between the
BNC and the USB-C), and the deck bands are split at x = 61.05 (between key columns) and at
board y = 154.6 (between key rows).

| Tile | Top shell (mm) | Bottom shell (mm) |
|------|----------------|-------------------|
| 0 hood left | 72.5 × 93.9 × 18.7 | 72.5 × 93.9 × 7.0 |
| 1 hood right | 54.5 × 93.9 × 18.7 | 54.5 × 93.9 × 7.0 |
| 2 / 3 deck middle | 63.5 × 63.2 × 6.6 | 63.5 × 63.2 × 7.0 |
| 4 / 5 deck bottom | 63.5 × 83.9 × 6.6 | 63.5 × 83.9 × 7.0 |

- **Orientation:** the top tiles are exported face down, so the visible surface is on the bed and
  each tile has a single top level. The bottom tiles print floor down. None of them needs
  supports. The microSD and switch slots are short bridges.
- **Settings:** PLA, 0.2 mm layers, 3 perimeters, 20 % infill. There is no room for a brim on the
  hood tiles (93.9 mm long).
- **Assembly:**
  1. Fit the switches into the deck tiles.
  2. Screw every tile to the PCB.
  3. Glue the seams with CA, or weld them with a 3D pen.
  Each tile has at least one screw into the PCB, so the board holds the tiles in line.
- **Fit:** print one deck tile first and check the switch fit (`MX_CUT`, 14.0 mm) and the clip
  relief before printing the rest.

## Manufacturing (later)

`SPLIT = false` gives one-piece shells (`stl/top_onepiece.stl`, `stl/bottom_onepiece.stl`,
127 × 241 mm).
- **Target (decided 2026-12-09):** JLC3DP (JLCPCB's 3D-printing service), MJF PA12 nylon.
- **Not yet adapted for MJF:**
  - the M3 pilots need checking for self-tapping into PA12, or a change to heat-set inserts;
  - the 1.5 mm clip webs may want 1.2 mm;
  - engraving depth should be at least 0.5 mm.
- **Injection moulding,** for volume later, would need draft angles, uniform walls and ribs.

## Decisions (user, 2026-12-09)

- **Tile seams:** glued (CA or 3D pen), with plain butt joints.
- **Debug headers:** J2 and J3 get an open window.
- **Feet:** flat, with rubber feet.
- **Production:** JLC3DP MJF nylon.

## Assumptions to verify (from the console/hw agent: typical values, no MPNs yet)

- **Display:** the 95 × 59 mm module outline is the user's measurement. These are not measured
  yet:
  - the active-area offset (`DISP_AA_DX` = +3 mm, assumed)
  - the glass outline (85 × 55 mm, assumed)
  - the socket height (8.5 mm), which puts the glass top at 14.1 mm above the PCB
  - the module's own mounting holes, which are unused for now
- **Part heights:** BNC 14.6 mm (axis 7.6 mm), DC jack 11 mm (axis 6.5 mm), USB-C 3.26 mm,
  TL3342 actuator 2.5 mm, EG1224 actuator centre 2 mm. The microSD J6 (Hirose DM3AT) is about
  1.5–2 mm tall, so the deck has a 1.5 mm relief over it (3.5 mm of clearance).
- **Board silkscreen:** the deck covers the "McDebugin Console HW rev 0.3" text. That is
  intended (decided 2026-12-09): the text only identifies the PCB. Only the serial-number box
  gets a window.
- **Board source:** positions match `console/hw/console.kicad_pcb` on branch console-board
  (PR #22), 122 × 236 mm, checked 2026-12-09.
- **2u stabiliser cut-outs:** standard Cherry plate-mount. Check them against the stabilisers
  you buy.
