# Console board (KiCad 10)

Schematic and first board placement of the McDebugin console without the Nucleo. Revision 0.3
is a draft (2026-12-07; rev 0.1 started 2026-12-06). The board is placed but not routed (see
[Board](#board-placement-only)). The firmware is in `../fw/`, and the hardware
decisions are in `../docs/hw-spec.md`. The pod board will go in `../../pod/hw/z80/`.

Open `console.kicad_pro` in KiCad 10. `kicad-cli` and KiCad's Python are inside the AppImage:

```sh
K=/mnt/shared-data/linux-programs/kicad/kicad-10.0.7-x86_64.AppImage
$K kicad-cli sch erc --severity-all console.kicad_sch     # 0 violations at rev 0.3
$K kicad-cli sch export pdf -o console.pdf console.kicad_sch
$K kicad-cli sch export bom -o bom.csv --group-by Value,Footprint console.kicad_sch
$K kicad-cli pcb drc --schematic-parity --refill-zones console.kicad_pcb
$K kicad-cli pcb render --side top -o console.png console.kicad_pcb
```

## Sheets

| Sheet | Contents |
|-------|----------|
| Power | 5 V DC jack, power switch, 2 A polyfuse, reverse-polarity P-FET, 5 V TVS, AP2112K-3.3, power LED |
| MCU | STM32F429ZIT6 (LQFP-144, the Nucleo-F429ZI's part), decoupling, 8 MHz crystal, reset, BOOT0, SWD (10-pin 1.27 mm), console UART header, user button, 4 status LEDs |
| Pod link | USB-C receptacle, SN65LVDS180 (link), SN65LVDS047 (probe level, 2 of 4 drivers), TPS2553 cable +5 V switch, CC Rp, 3 × TPD4E05U06 ESD |
| UI | Display header (AITRIP 3.5" ST7796S module, 9 pins), microSD (SDIO) |
| Keypad | 26 keys (Cherry MX footprints), 5 × 6 matrix with a diode per key |
| Probe | BNC, 1 MΩ compensated divider with floating bias, TTL thresholds, two TLV3501 comparators |

The sheets are netlist-style. Every pin has a short wire to a net label, a power symbol or a
no-connect flag, and nets that cross sheets use global labels. The connectivity is complete and
ERC-checked, but the parts are not yet arranged to show signal flow. Tidy them in the editor.

## MCU pins

The pin map keeps the Nucleo bench pins (`hw-spec.md` §1.5, §1.8, §2.2), so
`console/fw/bsp/nucleo_f429zi` carries over.

| Function | Pins |
|----------|------|
| Pod link: USART6 TX / RX, DE, RE_N | PG14 / PG9, PF15, PF14 |
| Pod power: load switch EN, FLT_N; CC1 / CC2 (ADC1_IN3 / IN10) | PE13, PE11; PA3 / PC0 |
| Display: SPI1 SCK / MOSI, CS_N, DC, RST_N | PA5 / PB5, PD14, PD15, PF12 |
| Console: USART3 TX / RX | PD8 / PD9 |
| Status LEDs: pod link, target clock lock, target power (Nucleo LD1-3 pins), SD access | PB0, PB7, PB14, PG2 |
| User button (active high) | PC13 |
| SWD: SWDIO, SWCLK, SWO, NRST | PA13, PA14, PB3 |
| HSE 8 MHz crystal | PH0 / PH1 |
| **New:** microSD SDIO D0-D3, CLK, CMD; card detect | PC8-PC11, PC12, PD2; PD3 |
| **New:** keypad rows 0-4 (outputs), columns 0-4 (inputs, pull-ups) | PE2-PE6, PF0-PF4 |
| **New:** probe comparators PROBE_HI / PROBE_LO (TIM5_CH1 / CH2) | PA0 / PA1 |

The other I/O pins have no-connect flags and are free.

## Keypad

26 keys in a 5 × 6 row/column matrix (11 MCU pins). It is not charlieplexed: with 144 pins
there is no need to save pins, and a plain matrix is simpler to scan.
- **Scanning:** the rows are driven low one at a time (open-drain). The columns read through the
  MCU pull-ups.
- **Diodes:** each key has its own diode, so any number of keys can be held without ghost
  presses.

Matrix position (row, column), with hex digit n at (n / 4, n % 4):

| Row (pin) | Col 0 (PF0) | Col 1 (PF1) | Col 2 (PF2) | Col 3 (PF3) | Col 4 (PF4) | Col 5 (PF5) |
|-----------|-------------|-------------|-------------|-------------|-------------|-------------|
| 0 (PE2) | 0 | 1 | 2 | 3 | F1 | - |
| 1 (PE3) | 4 | 5 | 6 | 7 | F2 | - |
| 2 (PE4) | 8 | 9 | A | B | F3 | - |
| 3 (PE5) | C | D | E | F | F4 | - |
| 4 (PE6) | A1 | A2 | A3 | A4 | A5 | ENTER |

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
  - **PROBE_HI:** the tip is above 2.0 V. It goes to the pod (signature analysis) and to PA0.
  - **PROBE_LO:** the tip is below 0.8 V. It goes to PA1.
  - Both low: floating or an invalid level. Pulsing and transition counts come from TIM5
    capture/count on PA0/PA1.
- **Trimming:** trim the compensation capacitors (22p across the 1M, 8.2p at the node) on the
  bench with a square wave, like a scope probe. The BAT54S adds about 10 pF at the node; a
  lower-capacitance clamp would help.
- **Not included:** pulse injection is not in v1. Thresholds for CMOS logic families could come
  from the MCU DAC (PA4) instead of the divider.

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
  clock lock, target power, SD access. The firmware's LED roles change from the Nucleo's
  green/blue/red when the board BSP is written.
- **Clock:** an 8 MHz crystal (NX3225GD, CL 8 pF, 10 pF load capacitors). The firmware still runs
  from HSI and needs HSE crystal mode added.

## Board (placement only)

`console.kicad_pcb`, 122 × 236 mm, 4 layers (In1 = GND plane, In2 = +3V3 plane), placed from the
front-panel sketch of 2026-12-07. **No tracks yet.** DRC: no errors apart from the 370 unrouted
connections and two inside the USB-C library footprint (its alignment-peg holes next to its own
shell pads); schematic parity clean.

| Area | Parts |
|------|-------|
| Top edge, left to right | DC jack (J1, opening up) with the power input parts, probe BNC (J7) with the probe front end beside it, pod link USB-C (J4) |
| Left side, top | power switch (SW1: E-Switch EG1224 right-angle slide, actuator past the edge) |
| Under the display | MCU and its decoupling, display header J5 at the module's left end; pod link circuit (LVDS, load switch, ESD) at the top right, below J4 |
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
- **Routing:** KiCad has no autorouter. Route by hand, or install Java and Freerouting (export
  Specctra DSN from the PCB editor, route, import the SES).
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

## To check before routing

- **USB-C footprint:** confirm that the Amphenol 12401610E4-2A is a full 24-pin receptacle and
  that its pad names match the symbol (A1-A12, B1-B12, SH).
- **microSD:** confirm that the Hirose DM3AT footprint's pad numbers match `Micro_SD_Card_Det1`,
  and which way the detect switch works.
- **SN65LVDS180** (project symbol `lib/mcdebugin.kicad_sym`): its pinout comes from the hw-spec
  table and the datasheet. Check it again against SLLS301R.
- **Budgets:** the 3.3 V current (microSD write peaks) and the 5 V input (pod, display backlight).
- **MCU:** the final part. The pin map only uses features that the F42x/F43x parts share.
- **Probe:** trim the compensation, then check the thresholds and the response at 3.3 MHz with a
  square wave. The BNC footprint is now the TE 1478035 right-angle PCB jack (rev 0.2 had a dual
  isolated BNC *plug* footprint by mistake); confirm it against the chosen connector.
- **Keys:** the switch type.

## Files

- `console.kicad_pro`, `console.kicad_sch` (root), and the `power`, `mcu`, `pod_link`, `ui`,
  `keypad` and `probe` sheets; `console.kicad_pcb` (placement only).
- `lib/mcdebugin.kicad_sym`: project symbols that are not in KiCad's libraries (SN65LVDS180D,
  TPS2553DBV). `sym-lib-table` points at it.
- `tools/`: the bootstrap generators that wrote the schematic (rev 0.1-0.3) and the placement:
  - `gen_schematic.py`: the netlist as Python. It embeds symbols from KiCad's libraries.
  - `make_lib.py`: the project symbols.
  - `kisexpr.py`: the s-expression reader and writer.
  - `gen_pcb.py`: the first placement, from the netlist (run with KiCad's Python; usage in the
    file).
  - `pcb_finish.py`: outline, title, reference and key-name silkscreen on the existing board
    (rerunnable).

  The generator is a record of how this revision was made. **Do not rerun it** once the schematic
  has been edited in KiCad: it rewrites the sheets and discards the edits.
