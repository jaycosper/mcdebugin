# Z80 pod board (KiCad 10)

Schematic of the McDebugin Z80 pod, the part that plugs into the target's Z80 socket. Revision 0.1
is a draft started 2026-12-07; there is no PCB layout yet. The FPGA firmware is in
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
| Power | TLV75712 (1.2 V) and TLV75733 (3.3 V) from cable VBUS, VCCA ferrite filter, TPS3839K33 on CRESET_N, decoupling |
| FPGA | Trion T20F169I4, W25Q16JV configuration flash, JTAG (Tag-Connect TC2050), 50 MHz oscillator, REF_RES, LED |
| Target | Z80 DIP-40 plug, 6 × SN74LVC245A, SN74LVC1T45 (CLK), 33 Ω series arrays, target-side pull-ups, VXL LDO, 74LVC1G07 `/RESET` driver |
| Housekeeping | TCA6408A I2C expander, ADS1015 target-voltage ADC with its divider, I2C pull-ups |

The sheets are netlist-style, like the handheld's: every pin has a short wire to a net label, a
power symbol or a no-connect flag, and nets that cross sheets use global labels. The connectivity
is complete and ERC-checked, but the parts are not arranged to show signal flow. Tidy them in the
editor.

Checked at revision 0.1:

- ERC: 0 violations.
- A netlist trace: every target line from the DIP plug through its 33 Ω resistor and translator
  to the FPGA ball matches `pod/fw/efinix/pins_t20f169.csv` (38 lines). The translator
  DIR and OE_n balls also match.

## Net names

| Pattern | Meaning |
|---------|---------|
| `A0_F`, `MREQ_N_F`, ... | FPGA side of a translator (3.3 V) |
| `X_A0`, ... | Translator target side, before the 33 Ω resistor |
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
  the 3.3 V LDO's EN (TLV757P V_HI is 1 V minimum). CRESET_N is held low by a TPS3839K33 (2.93 V,
  200 ms delay) until +3V3 is up. The supervisor drives CRESET_N through 1 kΩ, so the JTAG
  connector can also pull it low.
- **Configuration: x1 active SPI.**
  - SS_N, TEST_N, CBUS0 and CBUS1 have 10 kΩ pull-ups. CBUS2 is not bonded on the F169.
  - CDI0 (J1) goes to flash DI and CDI1 (J2) to flash DO, as on Efinix's T20F169 kit (ETSB-00002).
  - Several configuration balls are user I/O after configuration:
    - **J2 (CDI1) is `/WR`.** The flash's DO is Hi-Z once SS_N is released (10 kΩ pull-up).
    - **G13 (CBUS1) is the `/RESET` input.** Its 10 kΩ pull-up stays.
    - **D1/D2 (CBSEL1/0) are `/WAIT` and `/INT`.** CBSEL only matters for multi-image bitstreams.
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
  DIP rows is the tight resource. The LVDS spacing rule then blocks the TX06 balls (K5/L5), so A10
  and A11 moved to side-bank balls J12/H13 (firmware PR "link TX2").
- **Translators:** SN74LVC245A in VQFN-20 (RGY).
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
- **Space.** All of this must fit between the DIP rows (about 13.5 mm wide):
  - the FPGA (9 × 9 mm);
  - seven translators;
  - the expander, ADC, flash, oscillator and LDOs;
  - the USB-C receptacle.

  Expect a double-sided board. The USB-C receptacle probably has to sit at the pin-1/40 or
  pin-20/21 end, or on a small riser.
- **Symbol and footprint.**
  - The FPGA symbol (T20F169I4, 10 units) uses KiCad's `TFBGA-169_9x9mm_Layout13x13_P0.65mm`
    footprint. Check the footprint against the Efinix F169 package drawing; SnapMagic's footprint
    (`BGA169C65P13X13_900X900X100N`, in the same download) is the alternative.
  - The 74HC245 symbol stands in for the SN74LVC245ARGY. The pin numbers are the same; check the
    RGY footprint's exposed pad.
- **USB-C receptacle footprint:** same open point as the handheld (Amphenol 12401610E4-2A pad names).
- **ADS1015 input:** the divider's source impedance is 6.7 kΩ. Check the gain error against the
  ADC's input impedance at ±2.048 V, and the current into AIN0 with the pod unpowered and the target
  on (limited by the 20 kΩ).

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

  **Do not rerun the generator** once the schematic has been edited in KiCad: it rewrites the
  sheets and discards the edits.

  ```sh
  python3 tools/import_fpga_sym.py && KICAD_SYMBOL_DIR=<kicad>/share/kicad/symbols python3 tools/gen_schematic.py
  ```
