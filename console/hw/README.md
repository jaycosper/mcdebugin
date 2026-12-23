# Console board (KiCad 10)

Schematic and first board placement of the McDebugin console without the Nucleo. Revision 0.4
is a draft (2026-12-21; rev 0.1 started 2026-12-06). Rev 0.4 replaces the STM32F429ZIT6 with an
RP2350B, after the WeAct RP2350B bench port passed (`../docs/hw-spec.md` §5). The board
(`console.kicad_pcb`) is placed around the RP2350B and autorouted (2026-12-22, see
[Board](#board)): DRC clean apart from four known library-footprint items at the edge. The firmware is in `../fw/`, and the hardware
decisions are in `../docs/hw-spec.md`. The pod board will go in `../../pod/hw/z80/`.

Open `console.kicad_pro` in KiCad 10. `kicad-cli` and KiCad's Python are inside the AppImage:

```sh
K=/mnt/shared-data/linux-programs/kicad/kicad-10.0.7-x86_64.AppImage
$K kicad-cli sch erc --severity-all console.kicad_sch     # 0 violations at rev 0.4
$K kicad-cli sch export pdf -o console.pdf console.kicad_sch
$K kicad-cli sch export bom -o bom.csv --group-by Value,Footprint console.kicad_sch
$K kicad-cli pcb drc --schematic-parity --refill-zones console.kicad_pcb
$K kicad-cli pcb render --side top -o console.png console.kicad_pcb
```

## Sheets

| Sheet | Contents |
|-------|----------|
| Power | 5 V DC jack, power switch, 2 A polyfuse, reverse-polarity P-FET, 5 V TVS, AP2112K-3.3, power LED |
| MCU | RP2350B (QFN-80), W25Q16JV 2 MB QSPI flash, core regulator inductor, decoupling, 12 MHz crystal, RESET and BOOTSEL, SWD (10-pin 1.27 mm), console UART header, USB header, user button, 4 status LEDs |
| Pod link | USB-C receptacle, SN65LVDS180 (link), SN65LVDS047 (probe level, 2 of 4 drivers), TPS2553 cable +5 V switch, CC Rp, 3 × TPD4E05U06 ESD |
| UI | Display header (AITRIP 3.5" ST7796S module, 9 pins), microSD (SPI mode) |
| Keypad | 26 keys (Cherry MX footprints), 5 × 6 matrix with a diode per key |
| Probe | BNC, 1 MΩ compensated divider with floating bias, TTL thresholds, two TLV3501 comparators |

The sheets are netlist-style. Every pin has a short wire to a net label, a power symbol or a
no-connect flag, and nets that cross sheets use global labels. The connectivity is complete and
ERC-checked, but the parts are not yet arranged to show signal flow. Tidy them in the editor.

## MCU pins

The pin map is the WeAct RP2350B bench port's (`hw-spec.md` §5,
`console/fw/bsp/weact_rp2350b/inc/bsp_pins.h`), so that BSP carries over; only card detect and
the SD LED are new.

| Function | GPIO |
|----------|------|
| Pod link: TX / RX (PIO0 UART, 10 Mbit/s), DE, RE_N | 2 / 3, 4, 5 |
| Pod power: load switch EN, FLT_N; CC1 / CC2 (ADC0 / ADC1) | 6, 7; 40 / 41 |
| Display: SPI1 SCK / MOSI, CS_N, DC, RST_N | 10 / 11, 9, 8, 14 |
| Console: UART0 TX / RX | 12 / 13 |
| microSD (SPI mode): SPI0 SCK / MOSI / MISO, CS_N; card detect | 18 / 19 / 16, 17; 15 |
| Status LEDs: pod link, target clock lock, target power, SD access | 25, 20, 21, 22 |
| User button (active low, as the WeAct KEY) | 23 |
| Keypad rows 0-4, columns 0-5 (pull-ups) | 26-30, 31-36 |
| Probe comparators PROBE_HI / PROBE_LO (PWM10 B / PWM11 B: edge counting; PIO) | 37 / 39 |
| Free | 0, 1, 24, 38, 42-47 (42-47 = ADC2-7) |
| SWD: SWDIO, SWCLK; RUN (reset) | dedicated pins |
| USB D+ / D- (27 Ω, to the USB header J8) | dedicated pins |
| 12 MHz crystal; QSPI flash | dedicated pins |

**Support circuit** (Raspberry Pi "Hardware design with RP2350", minimal board):
- **Core regulator:** VREG_LX → L1 (3.3 µH Abracon AOTA-B201610S3R3-101-T, a 2016 part with a
  polarity dot) → DVDD (1.1 V), sensed by VREG_FB. 4.7 µF on VREG_VIN and on DVDD; VREG_AVDD is
  filtered with 33 Ω and 4.7 µF. Raspberry Pi insists on their layout and inductor orientation for
  this circuit: copy the Pico 2 / minimal-board layout when placing it.
- **Decoupling:** 100 nF at every IOVDD (8), QSPI_IOVDD, USB_OTP_VDD, ADC_AVDD and DVDD (3) pin.
- **Crystal:** ABM8-272-T3, 12 MHz (the part Pico 2 is tuned for), 15 pF load capacitors, 1 kΩ
  in series with XOUT. 150 MHz from it gives the exact 10 Mbit/s pod link.
- **Flash:** W25Q16JVSSIQ (2 MB) on QSPI, chip select through a 0 Ω link; the 10 kΩ QSPI_SS
  pull-up is DNF, as on the minimal board.
  - **RP2354B option:** the RP2354B (2 MB flash inside, same QFN-80) fits the same footprint.
    Leave out the flash and the 0 Ω link; BOOTSEL still works.
- **BOOTSEL** (SW30): QSPI_SS to GND through 1 kΩ. Hold it and press RESET (SW2, on RUN) to get
  the USB mass-storage boot.
- **USB header** (J8, 1 × 4, 0.1"): VBUS (not connected), D-, D+, GND. It's inside the case, for
  UF2 loading and the USB serial console on the bench. Field updates come from the microSD.
- **Power-up:** GPIOs come up with pull-downs. LINK_DE and POD_PWR_EN have external pull-downs and
  LINK_RE_N a pull-up, so the link stays off until the firmware runs.

## Keypad

26 keys in a 5 × 6 row/column matrix (11 MCU pins). It is not charlieplexed: with 48 GPIOs
there is no need to save pins, and a plain matrix is simpler to scan.
- **Scanning:** the rows are driven low one at a time (output low; the others are inputs). The columns read through the
  MCU pull-ups.
- **Diodes:** each key has its own diode, so any number of keys can be held without ghost
  presses.

Matrix position (row, column), with hex digit n at (n / 4, n % 4):

| Row (GPIO) | Col 0 (31) | Col 1 (32) | Col 2 (33) | Col 3 (34) | Col 4 (35) | Col 5 (36) |
|-----------|-------------|-------------|-------------|-------------|-------------|-------------|
| 0 (26) | 0 | 1 | 2 | 3 | F1 | - |
| 1 (27) | 4 | 5 | 6 | 7 | F2 | - |
| 2 (28) | 8 | 9 | A | B | F3 | - |
| 3 (29) | C | D | E | F | F4 | - |
| 4 (30) | A1 | A2 | A3 | A4 | A5 | ENTER |

Front-panel layout (`docs/requirements.md` §4.3, sketch of 2026-12-07):

| | | | |
|----|----|----|----|
| F1 | F2 | F3 | F4 |
| D | E | F | A1 |
| A | B | C | A2 |
| 7 | 8 | 9 | A3 |
| 4 | 5 | 6 | A4 |
| 1 | 2 | 3 | ENTER |
| 0 | 0 | A5 | ENTER |

- The 0 key is double width and ENTER is two rows tall. Footprints: Cherry MX, 2u for 0 and 2u
  vertical for ENTER (standard stabilisers).
- A5 is NEXT (tab). A1-A4 are assigned from CLEAR, MORE, STATUS, RUN, STOP and LINK (open).

## Probe front end

BNC tip → 1 MΩ, with a compensation capacitor in parallel → node PROBE_X.
- **Floating bias:** PROBE_X is biased by 2.37 MΩ to 3.3 V and 1.74 MΩ to GND:
  - PROBE_X = 0.50 × Vtip + 0.70 V.
  - An open tip sits at 1.40 V, between the thresholds, so it reads as floating.
  - The input is about 2 MΩ, which is oscilloscope compatible.
  - A 5 V input gives 3.2 V at PROBE_X. A BAT54S clamps it to the rails.
- **Thresholds,** from a 15.8k / 6.04k / 11k divider:
  - VTH_H = 1.71 V, a tip voltage of 2.03 V (TTL high).
  - VTH_L = 1.11 V, a tip voltage of 0.81 V (TTL low).
- **Comparators:** two TLV3501s (4.5 ns, rail-to-rail input, 6 mV hysteresis; SHDN to GND =
  enabled, per SBOS321E) give:
  - **PROBE_HI:** the tip is above 2.0 V. It goes to the pod (signature analysis) and to GPIO37.
  - **PROBE_LO:** the tip is below 0.8 V. It goes to GPIO39.
  - Both low: floating or an invalid level. Pulsing and transition counts come from the
    PWM slices' edge counters on GPIO37/39 (channel B inputs), or PIO.
- **Trimming:** trim the compensation capacitors (22p across the 1M, 8.2p at the node) on the
  bench with a square wave, like a scope probe. The BAT54S adds about 10 pF at the node; a
  lower-capacitance clamp would help.
- **Not included:** pulse injection is not in v1. Thresholds for CMOS logic families could come
  from filtered PWM (the RP2350 has no DAC) instead of the divider.

## Design decisions in this draft (proposed)

- **USB-C pod cable** (`hw-spec.md` §1.8, `pod/docs/bench-bom.md` §B2):
  - Console → pod link on D+/D− (both rows).
  - Pod → console on RX1, with 100 Ω across it. RX2 is also terminated with 100 Ω.
  - Probe level on TX1 and TX2. Both are driven, so the plug works either way round.
  - VBUS comes from the load switch. SBU is not connected.
- **Probe drivers: SN65LVDS047** (quad LVDS driver, TSSOP-16; 2 of its 4 drivers used). It
  replaces the SN65LVDS1 that hw-spec §1.7 leaned towards.
  - Its enable is EN high AND EN_N low or open (SLLS416 truth table). EN is tied to LINK_DE and
    EN_N to GND.
  - So the probe drivers follow the link driver, and the firmware's power order (DE on, then the
    load switch; load switch off, then DE off) keeps every console → pod pair driven while the pod
    is powered.
  - When DE is low, the outputs are high-impedance. That avoids back-powering an unpowered pod; the
    SN65LVDS1 has no enable.
- **TPS2553 load switch** (SLVS841G):
  - Pin 1 IN, 2 GND, 3 EN (active high), 4 FAULT_N, 5 ILIM, 6 OUT.
  - R_ILIM is 24.9 kΩ, which gives 1.0 A typical (IOS = 23950 / (R − 0.977), in mA and kΩ). Set
    it from the pod power budget, which is still open.
  - It blocks reverse current (IREV 1 µA max).
  - It has no output discharge, so a 10 kΩ resistor bleeds VBUS when the switch is off.
  - EN has a 10 kΩ pull-down (pod off from reset); FAULT_N has a 10 kΩ pull-up.
- **CC:** 56 kΩ Rp to 3.3 V on each CC pin, read by the ADC. The thresholds are in
  `modules/pod_power`.
- **ESD:** TPD4E05U06 (0.5 pF) on all 10 high-speed lines and on CC1 and CC2. VBUS has no TVS
  yet.
- **Power input:** 5 V DC (requirements: < 10 W DC input, power switch, indicator; battery
  optional). The 3.3 V rail comes from an AP2112K-3.3 (600 mA).
- **Display** (decided 2026-12-07, `docs/requirements.md` §4.1): the AITRIP 3.5" 480 × 320 ST7796S SPI
  module on its 9-pin 0.1" header. Pins 1-9: GND, VCC (+5 V), SCL, SDA, RST, DC, CS, BL (on
  3.3 V, always on), SDA-0 (not connected). Touch is not used.
- **Status LEDs** (`docs/requirements.md` §4.2): unit power (hard-wired to 3.3 V), pod link, target
  clock lock, target power, SD access, on the bench port's green/blue/red pins (25/20/21) plus
  GPIO22.
- **MCU** (rev 0.4, 2026-12-21): RP2350B in place of the STM32F429ZIT6 (cost: about $1.5 with
  its flash, against $8-12). The bench port (pod link, display, microSD) passed on a WeAct
  RP2350B core board against the T20 kit pod. See [MCU pins](#mcu-pins).

## Board

`console.kicad_pcb`, 122 × 236 mm, 4 layers (In1 = GND plane, In2 = +3V3 plane), placed from the
front-panel sketch of 2026-12-07, MCU area re-placed for the RP2350B (rev 0.4), autorouted with
Freerouting 2.6 (1449 track segments, 319 vias, 6.4 m of track). DRC: 0 unconnected, schematic
parity clean; the four remaining items are in library footprints at the edge (the USB-C
receptacle's alignment-peg holes next to its own A12 and shell pads, the DC jack's silkscreen past
the edge).

| Area | Parts |
|------|-------|
| Top edge, left to right | DC jack (J1, opening up) with the power input parts, probe BNC (J7) with the probe front end beside it, pod link USB-C (J4) |
| Left side, top | power switch (SW1: E-Switch EG1224 right-angle slide, actuator past the edge) |
| Under the display | RP2350B (U2) with its regulator, flash and crystal (below), display header J5 at the module's left end; pod link circuit (LVDS, load switch, ESD) at the top right, below J4 |
| Right of the display | USB header J8 and BOOTSEL (SW30), reachable with the display fitted |
| Left of the display | status LEDs, top to bottom: power, link, target clock, target power, SD |
| Left edge | microSD (J6), beside the F row; the card sticks out of the edge |
| Below the display | keypad on the 19.05 mm key pitch, diode in the gap right of each switch; about 5 mm between the display outline and the F1-F4 keycaps for the case's display hood wall; the F1-F4 row is 23 mm above the next row (a 5 mm gap between the keycaps, like the F-key row of a keyboard) |
| Right of the keypad | SWD (J2), console UART (J3), RESET, USER |
| Holes | 4 corners, 4 between keys, 1 each side of the keypad |

- **Display:** the 95 × 59 mm module (outline on Dwgs.User) is centred on the board, directly
  above the keypad, which is centred the same way. It sits over the MCU area on its 9-pin header
  (use a socket on the board, about 8.5 mm, so the parts under it clear). Its own standoff holes
  are not on the board yet (positions to be measured).
- **Mounting holes:** ten M3, plated and on GND (schematic H1-H10, excluded from the BOM).
  Four in the corners. The keypad area has six: four where four keys meet (the gap between MX
  switches clears an M3 pad there) and one on each side of the keypad at mid-height, so key
  presses are carried to the case or standoffs. A switch plate would stiffen it further.
- **Edge connectors:** the board edge is set from the library drawings (BNC 3 mm past the top edge so the plug's bayonet sleeve reaches through the case wall; DC jack flush,
  USB-C flush, microSD card protruding, switch body 1.4 mm past the edge). Check them against
  the part drawings and the case.
- **RP2350B area** (`tools/place_mcu.py`): regulator at pins 61-65 in the Pico 2 arrangement (L1
  over VREG_LX, VREG_VIN and DVDD capacitors either side, returning to VREG_PGND), flash above the
  QSPI pins, crystal below XIN/XOUT, a 100 nF capacitor 3.6 mm straight out from each supply pin
  (closer blocks the QFN fan-out), nine GND vias (0.6/0.3 mm) in the exposed pad. Those vias are
  unplugged via-in-pad; order plugged vias if solder wicking under the QFN is a concern.
- **Routing** (`tools/autoroute.py`, Freerouting 2.6 run offline with telemetry off): In1 = GND and
  In2 = +3V3 planes (power layers), signals on F.Cu and B.Cu. Net classes: Default 0.2 mm /
  0.2 mm clearance, Power 0.6 mm (5 V input, +5V), Vbus 0.3 mm (VBUS_POD: the USB-C pads are
  0.3 mm wide; 0.3 mm of 1 oz outer copper carries 1 A with about 10 °C rise). VBUS pad B4 joins A9
  through a locked 0.2 mm track between the pad rows. The router necks tracks down to 0.1-0.15 mm
  where they enter fine-pitch pads, so the minimum track width is 0.1 mm (JLCPCB 4-layer: 0.09 mm).
  It doesn't know the 0.5 mm edge clearance: the run used temporary track/via keepouts along the
  edge and around J4's peg holes, removed afterwards.
- **Not yet reviewed by hand:** the LVDS pairs were routed as single nets (no length or gap
  matching; at 10 Mbit/s and about 20 mm this is not critical) and the regulator loop as the
  router left it. Look at both in the PCB editor before ordering.
- `tools/gen_pcb.py` made the placement; like the schematic generator, do not rerun it once the
  board has been edited.
- **Outline and silkscreen** (`tools/pcb_finish.py`, rerunnable, keeps the placement):
  - 3 mm rounded corners. JLCPCB mills the outline, so outside corners have no minimum radius;
    all pads stay at least 0.3 mm inside the arcs (the corner holes H3/H4 included).
  - Along the bottom edge: "McDebugin Console", the hardware revision from the schematic title
    block (rev 0.3), and a filled 9 x 6 mm silkscreen box to write a two-digit number on.
  - Every reference designator on F.Silkscreen at 1.0 mm / 0.15 mm stroke (JLCPCB's minimum),
    moved off copper, courtyards and other references. C6, C18 and C34 near the MCU are at
    0.8 mm (JLCPCB's absolute minimum), and C18 and C34 lie over a neighbour's body: the
    decoupling there is packed too tightly to label otherwise.
  - Key names (Value) inside each switch outline, under the stem.
  - Run it again after moving parts: `<kicad>.AppImage python3.11 tools/pcb_finish.py`, board
    closed in the GUI. DRC then shows no silkscreen errors; the two remaining edge errors are
    the USB-C receptacle (J4) and the DC jack (J1) sitting on the edge by design.

## To check before ordering

- **USB-C footprint:** confirm that the Amphenol 12401610E4-2A is a full 24-pin receptacle and
  that its pad names match the symbol (A1-A12, B1-B12, SH).
- **microSD:** confirm that the Hirose DM3AT footprint's pad numbers match `Micro_SD_Card_Det1`,
  and which way the detect switch works.
- **SN65LVDS180** (project symbol `lib/mcdebugin.kicad_sym`): its pinout comes from the hw-spec
  table and the datasheet. Check it again against SLLS301R.
- **Budgets:** the 3.3 V current (microSD write peaks) and the 5 V input (pod, display backlight).
- **L1 footprint:** `L_Changjiang_FTC201610S` is a stand-in 2016 footprint; check it against the
  AOTA-B201610S3R3-101-T drawing, and mark pin 1 (polarity dot) on the silkscreen.
- **Firmware for this board:** card detect (GPIO15) and the SD LED (GPIO22) are new; the rest is
  the `weact_rp2350b` BSP. The console self-update (boot ROM A/B partitions) must fit in 2 MB.
- **Probe:** trim the compensation, then check the thresholds and the response at 3.3 MHz with a
  square wave. The BNC footprint is now the TE 1478035 right-angle PCB jack (rev 0.2 had a dual
  isolated BNC *plug* footprint by mistake); confirm it against the chosen connector.
- **Keys:** the switch type.

## Files

- `console.kicad_pro`, `console.kicad_sch` (root), and the `power`, `mcu`, `pod_link`, `ui`,
  `keypad` and `probe` sheets; `console.kicad_pcb` (placed and routed).
- `lib/mcdebugin.kicad_sym`: project symbols that are not in KiCad's libraries (SN65LVDS180D,
  TPS2553DBV). `sym-lib-table` points at it.
- `tools/`: the bootstrap generators that wrote the schematic (rev 0.1-0.4) and the board:
  - `gen_schematic.py`: the netlist as Python. It embeds symbols from KiCad's libraries.
  - `make_lib.py`: the project symbols.
  - `kisexpr.py`: the s-expression reader and writer.
  - `gen_pcb.py`: the first placement, from the netlist (run with KiCad's Python; usage in the
    file).
  - `pcb_finish.py`: outline, title, reference and key-name silkscreen on the existing board
    (rerunnable).
  - `sync_pcb.py`: update the board from the schematic netlist, keeping the placement (matches
    parts by sheet, footprint, value and connections, since references get renumbered).
  - `place_mcu.py`: the rev 0.4 placement of the RP2350B area (rerunning moves those parts back).
  - `autoroute.py`: DSN export / SES import around a Freerouting run.

  The schematic is still exactly the generator's output (checked 2026-12-21: same netlist and
  placement), so rev 0.4 was made by editing `gen_schematic.py` and rerunning it. **Do not rerun
  it** once the schematic has been edited in KiCad: it rewrites the sheets and discards the edits.
