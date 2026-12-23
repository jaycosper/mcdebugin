# Z80 pod board (KiCad 10)

Schematic and board of the McDebugin Z80 pod, the part that plugs into the target's Z80 socket.
Revision 0.1 is a draft started 2026-12-07; the board is a placement study, not routed (see
"Layout"). The FPGA firmware is in
`../../fw/`, and the hardware decisions are in `pod/docs/pod-hardware.md`
(section "T20F169 pod board"). The handheld end of the cable is `../../../console/hw/`.

Open `z80-pod.kicad_pro` in KiCad 10. `kicad-cli` is inside the AppImage:

```sh
K=/mnt/shared-data/linux-programs/kicad/kicad-10.0.7-x86_64.AppImage
$K kicad-cli sch erc --severity-all z80-pod.kicad_sch     # 0 violations at rev 0.1
$K kicad-cli sch export pdf -o z80-pod.pdf z80-pod.kicad_sch
$K kicad-cli sch export bom -o bom.csv --group-by Value,Footprint z80-pod.kicad_sch
```

## Sheets

| Sheet | Contents |
|-------|----------|
| Cable | USB-C receptacle, Rd on CC1/CC2, 100 Ω on the spare RX pair, 3 × TPD4E05U06 ESD |
| Power | TLV75712 (1.2 V) and TLV75733 (3.3 V) from cable VBUS, VCCA ferrite filter, TPS3808G33 on CRESET_N (`/MR` from the FPGA), decoupling |
| FPGA | Trion T20F169I4, W25Q16JV configuration flash, JTAG (Tag-Connect TC2050), 50 MHz oscillator, REF_RES, LED |
| Target | Z80 DIP-40 plug, 6 × SN74LVCR2245A (26 Ω series resistors built in), SN74LVC1T45 (CLK) with a 33 Ω series resistor, target-side pull-ups, VXL LDO, 74LVC1G07 `/RESET` driver |
| Housekeeping | TCA6408A I2C expander, ADS1015 target-voltage ADC with its divider, I2C pull-ups |

The sheets are netlist-style, like the handheld's: every pin has a short wire to a net label, a
power symbol or a no-connect flag, and nets that cross sheets use global labels. The connectivity
is complete and ERC-checked, but the parts are not arranged to show signal flow. Tidy them in the
editor.

Checked at revision 0.1:

- ERC: one warning, expected: the `/RESET` driver U17 (open drain) and the CPU-input translator's
  B pin share `T_RESET_N`. That B pin is always an input (DIR tied B→A).
- A netlist check: the FPGA ball of every target line, translator DIR/OE_n, the LED and I2C
  (46 signals) matches `pod/fw/efinix/pins_t20f169.csv` from the firmware build.

## Net names

| Pattern | Meaning |
|---------|---------|
| `A0_F`, `MREQ_N_F`, ... | FPGA side of a translator (3.3 V) |
| `X_CLK` | CLK translator target side, before its 33 Ω resistor |
| `T_A0`, ... | DIP pin (the target's Z80 socket) |
| `TGT_5V` | Target +5 V (DIP pin 11) |
| `VXL` | 3.3 V for the translators, regulated from `TGT_5V` |
| `VBUS` | Cable +5 V from the handheld |
| `+1V2`, `+1V2A`, `+3V3` | Pod supplies (`+1V2A` = filtered VCCA) |

## FPGA connections (T20 data sheet v6.0, AN 006 v6.6)

- **Supplies.**
  - VCC 1.2 V.
  - VCCA_TL/TR/BR 1.2 V through a ferrite bead.
  - Unused MIPI: VCC12A_MIPI_TX/RX and VCC25A_MIPI go to VCC (1.2 V), as table 66 requires.
    GNDA_MIPI goes to GND, and the MIPI signal balls are left open.
  - All VCCIO at 3.3 V.
  - So the pod needs only 1.2 V and 3.3 V. No 2.5 V rail.
- **Power-up order** (figure 28): VCC/VCCA first, then VCCIO. +1V2 starts from VBUS, and +1V2 drives
  the 3.3 V LDO's EN (TLV757P V_HI is 1 V minimum). CRESET_N is held low by a TPS3808G33 (3.07 V,
  open drain, CT 33 nF ≈ 190 ms) until +3V3 is up; R4 (1 kΩ) and the R5 pull-up stay, and the JTAG
  connector can also pull it low. Its `/MR` (SUP_MR_N, 10 kΩ pull-up R31) comes from FPGA ball J12:
  the updater pulls it for `FW_BOOT`, a full CRESET that clears the Trion's lock after a fallback
  (`pod/docs/fw-update.md` 5.4). Replaced the TPS3839K33 (no `/MR`) on 2026-12-22.
- **Configuration: x1 active SPI.**
  - SS_N, TEST_N, CBUS0 and CBUS1 have 10 kΩ pull-ups. CBUS2 is not bonded on the F169.
  - CDI0 (J1) goes to flash DI and CDI1 (J2) to flash DO, as on Efinix's T20F169 kit (ETSB-00002).
  - Several configuration balls are user I/O after configuration:
    - **J2 (CDI1) carries D3** (pin plan, below). The flash's DO is Hi-Z once SS_N is released
      (10 kΩ pull-up), and the data translator is off during configuration.
    - G13 (CBUS1) and D1/D2 (CBSEL1/0) may carry target inputs; the current plan leaves them
      unused. CBUS1 keeps its 10 kΩ pull-up (net `CBUS1`, or the signal's net).
  - The CPU-input translator is off during configuration (OE_n pull-up), so nothing drives those
    balls then.
- **REF_RES:** 12 kΩ 1 % to GND, because bank 4 uses an LVDS TX.
- **JTAG:** ARM 10-pin layout on a TC2050-IDC-NL footprint.
  - TCK, TMS, TDI and TDO have 10 kΩ pull-ups, as on the Efinix kit.
  - Pin 10 is CRESET_N.
  - The flash is programmed through the FPGA (Efinity's SPI-active JTAG bridge), so there is no
    separate flash header.

## Design decisions in this draft (proposed)

- **USB-C cable,** matching `console/hw` revision 0.1. Pod-hardware decision 10 lists it as the
  option under evaluation.
  - The handheld drives the link on D+/D−.
  - The probe arrives on RX1 with the plug either way round, because the handheld drives both
    of its TX pairs.
  - The pod drives TX1 and TX2 with the same link data.
  - CC1 and CC2 each have Rd 5.1 kΩ.
- **Second link TX from the FPGA instead of a 1:2 LVDS buffer.** Bank-4 pair TX08 (N6/M6),
  `o_link_tx2`, carries the same data as K6/L6, so no buffer IC is needed; board space between the
  DIP rows is the tight resource. The LVDS spacing rule then blocks the TX06 balls (K5/L5).
- **Pin plan chosen for routing** (`tools/assign_pins.py`, 2026-12-09):
  - Within each translator, any channel may carry any of its signals (they share DIR and OE_n).
    The script picks the channel order with the shortest total B-pin to DIP-pin length:
    `tools/xlat_channels.json`.
  - The FPGA balls of the 46 signals it handles (target lines, translator DIR/OE_n, LED, I2C) are
    chosen the same way (ball to translator pin, minimum total length), within the firmware
    planner's rules: bank-4 LVDS spacing, at most 16 outputs per bank-4 sub-bank, strap balls for
    target inputs only, CLK on a side bank. They are written to
    `pod/fw/efinix/pin_plan_t20f169.json`; `make_peri.py` checks the plan against the same rules
    (its pools: `tools/t20f169_pools.json`, from `make_peri.py --dump-pools`), and the build
    writes `pins_t20f169.csv`.
  - Minimum total length means no crossing straight lines. Ball to pin went from 732 to 594 mm.
- **Translators:** SN74LVCR2245A in VQFN-20 (RGY): the SN74LVC245A's pinout with an equivalent
  26 Ω series resistor on every output, so the ten 33 Ω arrays went (`pod-hardware.md` decision 5).
  - **Not stocked at LCSC:** source it from Mouser or DigiKey through JLCPCB's Global Sourcing, or
    consign it (`pod-hardware.md` decision 5).
  - The bus group is three parts: A0–A7, A8–A15, and `/MREQ /IORQ /RD /WR`.
  - The control group (`/M1 /RFSH /HALT /BUSACK`) has its own part with its own OE_n.
  - The CPU inputs have one part with DIR tied B→A.
  - Spare channels connect A and B to GND through a net tie (copper only), so ERC stays clean.
- **Flash:** W25Q16JV (16 Mbit) in USON-8 2 × 3 mm. The T20 bitstream is about 5 Mbit.
- **Expander RESET_N from CDONE:** the expander is held in reset until the FPGA has configured.

## To check before layout

- **Power budget.** The 1.2 V LDO drops 3.8 V from VBUS. Run Efinity's power estimator; if the
  core takes more than about 80 mA, use a buck converter. The handheld's load switch limit
  (TPS2553, 1 A) must cover the pod.
- **Symbol and footprint.**
  - The FPGA symbol (T20F169I4, 10 units) uses KiCad's `TFBGA-169_9x9mm_Layout13x13_P0.65mm`
    footprint. Check the footprint against the Efinix F169 package drawing; SnapMagic's footprint
    (`BGA169C65P13X13_900X900X100N`, in the same download) is the alternative.
  - The 74HC245 symbol stands in for the SN74LVCR2245ARGY. The pin numbers are the same; check the
    RGY footprint's exposed pad.
- **USB-C receptacle footprint:** same open point as the handheld (Amphenol 12401610E4-2A pad names).
- **ADS1015 input:** the divider's source impedance is 6.7 kΩ. Check the gain error against the
  ADC's input impedance at ±2.048 V, and the current into AIN0 with the pod unpowered and the target
  on (limited by the 20 kΩ).

## Layout (placed, fanned out, autorouted; not finished)

`z80-pod.kicad_pcb`, made by scripts from the schematic netlist: `tools/place_pcb.py` (placement),
`tools/fanout_bga.py` (FPGA fan-out) and `tools/autoroute.py` (Freerouting). Everything fits
between the DIP rows, on both sides; **7 connections are still unrouted** (below).

**Not yet in the PCB (schematic 2026-12-22):** the supervisor change. U6 TPS3839 (SOT-23) becomes a
TPS3808G33 (SOT-23-6), C50 (CT, 33 nF), C51 (100 nF) and R31 (`/MR` pull-up) are new, and net
SUP_MR_N runs from U6 pin 3 to FPGA ball J12. Bring it in with the next layout pass (the parked
`pod-fpga-shift` work); no other reference changed.

- **Board:** 18.0 × 57.0 mm, 6 layers. This is the DIP-40 footprint plus about 7 mm at the
  pin-20/21 end, where the USB-C receptacle overhangs. The receptacle's front sits at the board
  edge; check this against the Amphenol drawing.
- **DIP plug:** `lib/pod.pretty/Z80_Plug_DIP-40_W15.24mm`, made by the script. It has the
  DIP-40 pads, a top courtyard on the pads only, and a bottom courtyard on the two pin strips'
  bodies (±1.5 mm), so parts can sit between the rows on both sides.
- **Top side:**
  - the FPGA, centred;
  - the translators next to their DIP pins: U11 (A8–A15) and U10 (A0–A7) at the pin-1/40 end,
    and U9 (D0–D7), U12, U13 and U14 toward the pin-20/21 end;
  - the CLK translator U15 near pin 6;
  - the pull-up resistor arrays (the translators' series resistors are built in).
- **Bottom side:**
  - the FPGA decoupling, under the BGA;
  - the cable ESD parts, LDOs and supervisor, at the USB-C end;
  - the VXL LDO, near pin 11;
  - the flash, oscillator, expander, ADC and `/RESET` driver;
  - the Tag-Connect TC2050 pads at the pin-1/40 end. Program the board while it is unplugged.
  - Bottom parts are low (at most about 1 mm) and must clear the target's socket under the pin
    strips' plastic bodies (about 2.5 mm).
- **Rules (in the project):**
  - 0.1 mm track and clearance (0.09 mm where the router necks down), copper to board edge
    0.3 mm;
  - vias 0.35/0.15 mm for signals and LVDS, 0.45/0.2 mm for power. Two 0.35 mm vias on the
    0.65 mm grid leave 0.3 mm: one 0.1 mm track. The 0.1 mm ring keeps the hole 0.2 mm from other
    copper at 0.1 mm clearance (JLCPCB's hole clearance).
  - JLCPCB (1.6 mm multilayer): 0.09 mm track and space, vias from 0.25/0.15 mm. **A 0.15 mm drill
    costs extra** (any via under 0.45/0.2 mm does); there is no via small enough for a 0.65 mm
    BGA at the standard price. Filled and capped via-in-pad is the default on 6-layer boards.
- **FPGA fan-out** (`tools/fanout_bga.py`): every ball with a net, except the outer ring, has a
  locked 0.35/0.15 mm via in its pad (82). Decoupling parts under the BGA moved where their pads
  touch only vias of their own nets (16 moved up to 5.3 mm); a part that cannot move gets
  dog-bones instead (one ball now).
- **Stack-up:** JLCPCB JLC06161H-3313 (1.6 mm; 0.1 mm 3313 prepreg under each outer layer).
  - Layers: F.Cu signal / In1 GND / In2 signal / In3 signal / In4 +3V3 with a +1V2 island under
    the FPGA / B.Cu signal.
  - In2 and In3 are 0.11 mm apart (2116 prepreg): route them crosswise.
- **How the board became routable** (Freerouting 2.6.0, one hour each, unrouted of ~450):

  | Change | Unrouted |
  |--------|----------|
  | 4 layers, 0.45/0.2 mm vias | 144–320 (no convergence) |
  | 6 layers | 123 |
  | + BGA fan-out (via in pad) | 74, then 48 with 0.35/0.15 mm vias |
  | + pin plan (`assign_pins.py`) and SN74LVCR2245A (no series arrays) | **7** |

  The last step did most of it: the translator nets no longer cross, and a stage of 72 resistor
  pins is gone.
- **DRC** (2026-12-09): the board matches the schematic; no courtyard or copper clearance errors.
  - 8 unconnected items, 7 nets: `LINK_TX_P/N`, `PROBE_N`, `VBUS`, `CBUS1`, `+1V2` (mostly at
    the USB-C receptacle J1 and the FPGA).
  - `LINK_TX2_P` on In3 passes 0.18 mm from J1's alignment hole (0.2 mm needed).
  - 52 dangling track ends and 4 dangling vias left by the router (KiCad: Tools > Cleanup Tracks
    and Vias).

Next steps:

- Finish by hand: the 7 connections and the hole clearance above, then clean up.
- **Route the LVDS pairs by hand as 100 Ω differential pairs** (link RX/TX, TX2, probe):
  Freerouting routed them as pairs but not to an impedance. Width and gap from JLCPCB's
  calculator for JLC06161H-3313, on F.Cu or B.Cu over the adjacent plane.
- Check the 50 MHz clock and the +1V2A filter routing.
- Silkscreen: the reference designators are on the fab layers (there is no room for them).
  Silkscreen keeps the outlines and pin-1 marks, plus two markings from `tools/silk_marks.py`: a
  filled arrow and "PIN 1" pointing at the plug's pin 1 (for the Z80 socket), and a large "Z80"
  above the FPGA. The script checks them against pads, holes and the board edge.
- 3D clearance: check the bottom parts against a real socket and pin strip.

Like the generator, these scripts are a bootstrap. Once the board has been edited in KiCad, do
not rerun them (each rewrites the board). The whole flow, from pod/hw/z80:

```sh
K=<kicad AppImage>
# 1. FPGA ball rules from the firmware (Efinity Python; only after make_peri.py's pools change)
#    (cd ../../fw/efinix && python3 make_peri.py --dump-pools ../../hw/z80/tools/t20f169_pools.json)
# 2. translator channels and FPGA balls from the placed board -> xlat_channels.json, pin plan
$K python3.11 tools/assign_pins.py
# 3. schematic, netlist, placement, fan-out, routing
KICAD_SYMBOL_DIR=<kicad>/share/kicad/symbols python3 tools/gen_schematic.py
$K kicad-cli sch export netlist --format kicadsexpr -o /tmp/pod.net z80-pod.kicad_sch
$K python3.11 tools/place_pcb.py /tmp/pod.net
$K python3.11 tools/fanout_bga.py
FREEROUTING=<freerouting>/bin/freerouting $K python3.11 tools/autoroute.py 60
$K python3.11 tools/silk_marks.py     # any time after placement; reruns replace the markings
```

After step 2, rebuild the firmware (`efinix/run.sh`, both designs): the pin plan changes the
FPGA's balls.

## Files

- `z80-pod.kicad_pro`, `z80-pod.kicad_sch` (root), and the sheets `cable`, `power`, `fpga`,
  `target` and `housekeeping`.
- FPGA symbol: SnapMagic's T20F169C3 symbol, renamed T20F169I4 (all T20F169 grades share one
  ball map; Efinity has a single T20F169 device). Units: 1 supplies, 2–4 bank 1 (4 = configuration
  and JTAG), 5 and 9 bank 3, 6 and 10 bank 4 (LVDS), 7 and 8 MIPI (unused, no-connect).
  - SnapMagic's license allows the symbol inside a schematic but not redistributing the model
    files, and this repository is public. So the schematic carries its own embedded copy (KiCad
    needs nothing else to open, edit or check it), while the download (`T20F169C3/`) and the
    converted library (`lib/snapmagic/T20F169I4.kicad_sym`, which `sym-lib-table` points at) are
    git-ignored.
  - To get the library on another machine, download the T20F169C3 KiCad model from
    <https://www.snapeda.com/parts/T20F169C3/Efinix/view-part/> into `T20F169C3/` and run
    `python3 tools/import_fpga_sym.py`. It checks every pin against `lib/T20F169_balls.csv`
    (the ball map from Efinity 2026.2) and renames the part.
- `tools/`: the bootstrap generator that wrote revision 0.1:
  - `gen_schematic.py`: the netlist as Python. Its sheet code is copied from the handheld's
    generator.
  - `import_fpga_sym.py`: imports the FPGA symbol (above).
  - `kisexpr.py`: the s-expression reader and writer, a copy of the handheld's.
  - `place_pcb.py`: board placement; `fanout_bga.py`: FPGA fan-out; `autoroute.py`: local
    Freerouting; `silk_marks.py`: pin-1 arrow and "Z80" silkscreen (above). `route_freerouting.py` is the same through Freerouting's web API.
  - `assign_pins.py`: translator channels and FPGA balls for routing, with `pod_pins.py` (signal
    names shared with the generator), `t20f169_pools.json` (the firmware's ball rules) and
    `xlat_channels.json` (its output).
- `z80-pod.kicad_pcb`; `lib/pod.pretty/` (the DIP plug footprint), and `fp-lib-table`, which
  points at it. `z80-pod.kicad_dru`: JLCPCB's limits as custom DRC rules. `z80-pod-top.png`,
  `z80-pod-bottom.png`: 3D renders of the routed board.

  **Do not rerun the generator** once the schematic has been edited in KiCad: it rewrites the
  sheets and discards the edits.

  ```sh
  python3 tools/import_fpga_sym.py && KICAD_SYMBOL_DIR=<kicad>/share/kicad/symbols python3 tools/gen_schematic.py
  ```
