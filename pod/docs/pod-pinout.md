# Pod board pinout (10M16 U169)

**Superseded for the pod board (2026-12-06):** the pod FPGA is now a Trion T20F169 (`pod-hardware.md`,
"T20F169 pod board"); its pin plan is `efinix/pins_t20f169.csv`. This map stays for the MAX 10
`BOARD=pod` build, which is still maintained.

Ball assignment for the pod board's FPGA, a MAX 10 **10M16SAU169C8G** (11 x 11 mm UBGA, 0.8 mm pitch, single
supply, with ADC). The 10M16 leaves room for the T80 core of emulation mode, which does not fit beside the pod
logic in a 10M08 (`pod-hardware.md` decision 1). Parts and board-level decisions are in `pod-hardware.md`. The pin
file is `prj/pins_pod_u169.tcl`, used by `make compile BOARD=pod` (top level `src/top_pod.sv`). It is a first
pass: move pins as the board layout needs.

The ball functions come from Quartus' device database (`advanced_device` package) and a Fitter `.pin` file for
this part. The 10M08SAU169C8G uses the same package and should take this map unchanged (check the migration
view in Quartus Pin Planner), but has room for test mode only.

**Bank 1A carries no user I/O.** The pod uses the on-chip ADC to measure the target supply (ANAIN1), and with the
ADC in the design Quartus reserves all eight bank-1A `ADC1IN` balls (B1, C1, C2, D1, E1, E3, E4, F1) as analog
inputs.

History: the first map (2026-12-02) was for the 10M08SAM153 (8 x 8 mm, 0.5 mm pitch). It moved to the 10M16 U169
on 2026-12-05, when test mode plus the T80 core (~8,200 LEs) turned out not to fit the 10M08's 8,064.

## Placement and orientation

The FPGA sits in the middle of the pod, between the two rows of the 40-pin DIP plug, centred on the plug (between
pins 10/11 and 30/31); 11 mm fits between the DIP rows (15.24 mm apart). It is **not rotated**: ball A1, the
package's pin-1 corner, points toward DIP pin 1. Seen from the top of the pod (same view as the Z80's top, pin 1
top left):

```
             DIP 1  o  A11                  A10   o DIP 40
                    :   (bank 8 faces this end)   :
             DIP 10 o  D6   +--------------+   A1 o DIP 31
             DIP 11 o  +5V  | A1           |   A0 o DIP 30
             DIP 12 o  D2   |  10M16 U169  |  GND o DIP 29
                    :       +--------------+      :
                    :   bank 3 (LVDS) -> cable    :
             DIP 20 o  /IORQ                 /RD  o DIP 21
```

- Left edge (banks 1A, 1B, 2) faces DIP pins 1–20: D0–D2, D6, D7, `/INT`, `/NMI`, `/HALT`, `/MREQ`, `/IORQ`.
  Bank 1A (upper left) is analog-only.
- Right edge (banks 6, 5) faces pins 40–21: A0–A7 and the control outputs/inputs `/RFSH` … `/RD`.
- Top edge (bank 8) faces the pin 1/40 end: A8–A15, CLK, D3–D5. The DIP pins there are 10–24 mm away, so they
  enter from the top edge.
- Bottom edge (bank 3) faces the pin 20/21 end and carries only the cable's LVDS pairs. The cable connector
  belongs at this end.

Each Z80 signal was put on the free ball nearest its DIP pin (minimum total distance, with penalties for balls
inside the second ring and for crossing to the other DIP row's side). **Every target signal is on the outer two
ball rings.** At 0.8 mm pitch these route out on the top layer with one trace between balls, so they need no
vias at the FPGA. Every FPGA target signal goes to a translator first, not to the DIP pin, so what matters for
layout is the FPGA-to-translator route.

## Banks and voltages

| Bank | VCCIO | Use |
|------|-------|-----|
| 1B, 2, 5, 6, 8 | 3.3 V | Target signals (through the level translators), oscillator, JTAG |
| 1A | 3.3 V | No user I/O: `ADC1IN` balls reserved by the ADC |
| 3 | 2.5 V | LVDS only: link TX/RX and probe pairs |

MAX 10 has true LVDS transmitters only in bank 3 (`DIFFIO_TX_RX_B*`), and LVDS needs VCCIO 2.5 V, so the board
needs a 2.5 V rail for bank 3. The remaining bank 3 balls (`x` below) can only take 2.5 V signals. Banks 4 and 7
are not bonded out in this package.

## Ball map

Top view, not rotated (row A toward DIP pin 1/40, column 1 toward DIP pins 1–20). `DIRn`/`OEn` = translator
controls (`o_xlat_dir[n]`/`o_xlat_oe_n[n]`), `CLKDIR` = `o_clk_dir`, `o` = free 3.3 V I/O, `x` = free bank 3 (2.5 V)
I/O, `an` = bank-1A `ADC1IN` ball (reserved by the ADC, no user I/O), `.` = power, ground or no ball.

```
    1       2       3       4       5       6       7       8       9       10      11      12      13
A   .       D4      CLK     A14     A13     A12     A11     OE2     A10     A9      A8      A6      .
B   an      D5      D3      A15     CLKDIR  DIR2    o       .       o       OE1     A7      A5      A4
C   an      an      .       nSTATUS CONFDN  .       .       .       o       o       o       DIR1    A3
D   an      ANAIN1  VREF    .       .       o       CFGSEL  o       o       .       o       OE4     A2
E   an      REFGND  an      an      JTAGEN  o       nCONFIG o       o       o       .       DIR4    A1
F   an      .       .       o       TDI     TDO     .       LED     o       o       .       OE3     A0
G   TMS     TCK     .       o       o       .       .       .       o       o       .       DIR3    /RFSH
H   D6      o       o       OSC     o       o       .       o       o       o       .       .       /M1
J   DIR0    OE0     .       .       x       x       x       x       o       o       .       /BUSACK /RESET
K   D2      D1      .       .       x       x       x       x       .       o       o       /WR     /BUSREQ
L   D7      /INT    o       x       x       .       .       .       .       x       x       /RD     /WAIT
M   D0      /NMI    /MREQ   x       x       .       TX+     x       x       x       x       x       x
N   .       /HALT   /IORQ   x       x       TX-     RX-     RX+     PRB+    PRB-    x       x       .
```

## Target signals

The Z80 40-pin DIP pinout, with the FPGA ball for each signal. Pins 11 (+5 V) and 29 (GND) are not FPGA pins.
All target ports are `inout` (the pod must be able to drive or read every CPU pin), 3.3-V LVTTL. Each runs through
one of five SN74LVC245A translators (U2–U6 in `pod-hardware.md`), except CLK, which has its own 74LVC1T45 (U7);
the translator column gives which.

| DIP | Z80 | Port | Ball | Bank | Translator | Note |
|-----|-----|------|------|------|------------|------|
| 1 | A11 | `io_tgt_a[11]` | A7 | 8 | U4 AH |  |
| 2 | A12 | `io_tgt_a[12]` | A6 | 8 | U4 AH |  |
| 3 | A13 | `io_tgt_a[13]` | A5 | 8 | U4 AH |  |
| 4 | A14 | `io_tgt_a[14]` | A4 | 8 | U4 AH |  |
| 5 | A15 | `io_tgt_a[15]` | B4 | 8 | U4 AH | second ring |
| 6 | CLK | `io_tgt_clk` | A3 | 8 | U7 1T45 |  |
| 7 | D4 | `io_tgt_d[4]` | A2 | 8 | U2 D |  |
| 8 | D3 | `io_tgt_d[3]` | B3 | 8 | U2 D | second ring |
| 9 | D5 | `io_tgt_d[5]` | B2 | 8 | U2 D | second ring |
| 10 | D6 | `io_tgt_d[6]` | H1 | 1B | U2 D | VREF ball |
| 12 | D2 | `io_tgt_d[2]` | K1 | 2 | U2 D |  |
| 13 | D7 | `io_tgt_d[7]` | L1 | 2 | U2 D | VREF ball |
| 14 | D0 | `io_tgt_d[0]` | M1 | 2 | U2 D |  |
| 15 | D1 | `io_tgt_d[1]` | K2 | 2 | U2 D | second ring |
| 16 | /INT | `io_tgt_int_n` | L2 | 2 | U6 IN | second ring |
| 17 | /NMI | `io_tgt_nmi_n` | M2 | 2 | U6 IN | second ring |
| 18 | /HALT | `io_tgt_halt_n` | N2 | 2 | U5 OUT |  |
| 19 | /MREQ | `io_tgt_mreq_n` | M3 | 2 | U5 OUT | second ring |
| 20 | /IORQ | `io_tgt_iorq_n` | N3 | 2 | U5 OUT |  |
| 21 | /RD | `io_tgt_rd_n` | L12 | 5 | U5 OUT | second ring |
| 22 | /WR | `io_tgt_wr_n` | K12 | 5 | U5 OUT | second ring |
| 23 | /BUSACK | `io_tgt_busack_n` | J12 | 5 | U5 OUT | second ring |
| 24 | /WAIT | `io_tgt_wait_n` | L13 | 5 | U6 IN |  |
| 25 | /BUSREQ | `io_tgt_busreq_n` | K13 | 5 | U6 IN | VREF ball |
| 26 | /RESET | `io_tgt_reset_n` | J13 | 5 | U6 IN |  |
| 27 | /M1 | `io_tgt_m1_n` | H13 | 5 | U5 OUT |  |
| 28 | /RFSH | `io_tgt_rfsh_n` | G13 | 5 | U5 OUT |  |
| 30 | A0 | `io_tgt_a[0]` | F13 | 6 | U3 AL |  |
| 31 | A1 | `io_tgt_a[1]` | E13 | 6 | U3 AL |  |
| 32 | A2 | `io_tgt_a[2]` | D13 | 6 | U3 AL | VREF ball |
| 33 | A3 | `io_tgt_a[3]` | C13 | 6 | U3 AL |  |
| 34 | A4 | `io_tgt_a[4]` | B13 | 6 | U3 AL |  |
| 35 | A5 | `io_tgt_a[5]` | B12 | 6 | U3 AL | second ring |
| 36 | A6 | `io_tgt_a[6]` | A12 | 6 | U3 AL |  |
| 37 | A7 | `io_tgt_a[7]` | B11 | 6 | U3 AL | second ring |
| 38 | A8 | `io_tgt_a[8]` | A11 | 8 | U4 AH |  |
| 39 | A9 | `io_tgt_a[9]` | A10 | 8 | U4 AH |  |
| 40 | A10 | `io_tgt_a[10]` | A9 | 8 | U4 AH |  |

Balls marked "VREF ball" are their bank's VREF pin. With no voltage-referenced standard in those banks they are
ordinary I/O.

## Other pins

| Function | Port | Ball(s) | Notes |
|----------|------|---------|-------|
| Board oscillator | `i_osc_clk` | H4 (CLK1p) | Dedicated clock input to PLL1 (`main_pll`, 50 MHz in, as on the dev kit). The 10M16 in U169 has one PLL; its counter C0 also clocks the ADC |
| Link TX (pod → handheld) | `o_link_tx` | M7 / N6 | True LVDS TX (`DIFFIO_TX_RX_B5`) |
| Link RX (handheld → pod) | `i_link_rx` | N8 / N7 | `DIFFIO_RX_B6`, external 100 Ω termination |
| Probe level (handheld → pod) | `i_probe` | N9 / N10 | `DIFFIO_RX_B17`, external 100 Ω termination |
| JTAG | – | G1 TMS, G2 TCK, F5 TDI, F6 TDO, E5 JTAGEN | Left dedicated; to the programming header |
| Configuration | – | E7 nCONFIG, C4 nSTATUS, C5 CONF_DONE, D7 CONFIG_SEL | Not used as I/O (pull-ups per the MAX 10 pin connection guidelines) |
| Optional functions | – | B9 DEV_CLRn, D8 DEV_OE, D6 CRC_ERROR | Free I/O (the options are off), left unassigned so they can be enabled |
| Translator controls | `o_xlat_dir[4:0]`, `o_xlat_oe_n[4:0]` | see below | One DIR and one OE_n per SN74LVC245A |
| CLK translator direction | `o_clk_dir` | B5 | 74LVC1T45 DIR (no OE); pulled down = read; next to CLK (A3) |
| Status LED | `o_led_n` | F8 | Active low; inner ball (via) |
| Target +5 V sense | – | D2 (ANAIN1), E2 REFGND, D3 ADC_VREF | Dedicated ADC input (SA devices only), 20 kΩ / 10 kΩ divider from DIP pin 11; channel set by the ADC IP (`ip/tgt_adc`), internal 3.3 V reference. Connect REFGND and ADC_VREF per the MAX 10 pin connection guidelines for an internal reference |

Quartus places the `n` ball of each LVDS pair from the `p` assignment. MAX 10 has no on-chip LVDS termination,
so each receive pair needs a 100 Ω resistor at the FPGA (and fail-safe bias, requirements §9 item 1).

## Translator controls

| Index | Translator | Signals | DIR ball | OE_n ball |
|-------|-----------|---------|----------|-----------|
| 0 | U2 | D0–D7 | J1 | J2 |
| 1 | U3 | A0–A7 | C12 | B10 |
| 2 | U4 | A8–A15 | B6 | A8 |
| 3 | U5 | CPU outputs: `/M1` `/MREQ` `/IORQ` `/RD` `/WR` `/RFSH` `/HALT` `/BUSACK` | G12 | F12 |
| 4 | U6 | CPU inputs: `/WAIT` `/INT` `/NMI` `/BUSREQ` `/RESET` (3 channels spare) | E12 | D12 |
| – | U7 (74LVC1T45) | CLK | B5 | – |

DIR = 1 drives A → B (FPGA → target); OE_n = 1 puts both sides of that translator in Hi-Z. Each pair sits next to
its group's balls. U5 and U6 have pins on both DIP rows. Their controls are on the right edge, where most of
their pins are, so place those two translators on that side.

## Free I/O

32 free 3.3 V balls (`o` in the map; 3 of them are the optional-function balls above) and 24 free bank 3 balls
(2.5 V). Bank 1A has none (ADC). Free clock-capable 3.3 V balls: H5 (CLK1n), G5/H6 (CLK0), G9/G10 (CLK2),
C9/C10 (CLK5).

## Fit and the ADC

`make compile BOARD=pod` (`top_pod`, 10M16SAU169C8G, with the ADC) fits with this pin file: 5,933 of 15,840 LEs
(37 %), 57 of 130 user pins, banks 1B/2/5/6/8 at 3.3 V and bank 3 at 2.5 V. The PLL input is a dedicated pin and
the three LVDS pairs place as listed. The Fitter pin tables show the I/O-cell registers packed on every target
pin that has one.

Quartus gives critical warning 16248 ("placed too close with ADC pins") for 12 pins near bank 1A: D3–D6, A12–A15,
CLK, `o_clk_dir`, DIR0 and DIR2. Switching I/O adds noise to ADC samples. That is accepted here:
- the ADC only monitors the target's DC supply, and `tgt_power` averages 16 samples;
- the power-good thresholds (4.25 / 4.5 V) need about 1 %, far above a few LSB of noise (1 LSB = 2.4 mV at the
  target).

Moving those signals to free inner balls would clear the warning, at the cost of vias.
