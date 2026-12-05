# Pod board pinout (10M08 M153)

Ball assignment for the pod board's FPGA, a MAX 10 **10M08SAM153C8G** (8 x 8 mm MBGA, 0.5 mm pitch, single
supply, with ADC; the 10M08SCM153C8G without ADC has the same user I/O balls). Parts and board-level decisions
are in `pod-hardware.md`. The pin file is `prj/pins_pod_m153.tcl`, used by `make compile BOARD=pod` (top level
`src/top_pod.sv`). It is a first pass: move pins as the board layout needs.

**Bank 1A carries no user I/O.** The pod uses the on-chip ADC to measure the target supply (ANAIN1), and with the
ADC in the design Quartus reserves all eight bank-1A `ADC1IN` balls (B1, C1, C2, D2, E1, E2, F5, G5) as analog
inputs. The first version of this map had D3–D6, CLK, DIR0 and the CLK translator direction there; they moved to
free balls in banks 2 and 8 (2026-12-05).

## Placement and orientation

The FPGA sits in the middle of the pod, between the two rows of the 40-pin DIP plug, centred on the plug (between
pins 10/11 and 30/31). It is **not rotated**: ball A1, the package's pin-1 corner, points toward DIP pin 1.
Seen from the top of the pod (same view as the Z80's top, pin 1 top left):

```
             DIP 1  o  A11                  A10   o DIP 40
                    :   (bank 8 faces this end)   :
             DIP 9  o  (D5) +--------------+  A2 o DIP 32
             DIP 10 o  (D6) | A1           |  A1 o DIP 31
             DIP 11 o  +5V   |  10M08 M153  |  A0 o DIP 30
             DIP 12 o  D2    |              | GND o DIP 29
                    :        +--------------+     :
                    :   bank 3 (LVDS) -> cable    :
             DIP 20 o  /IORQ                 /RD  o DIP 21
```

- Left edge (banks 1A, 1B, 2) faces DIP pins 1–20: D0–D2, D7, `/INT`, `/NMI`, `/HALT`, `/MREQ`, `/IORQ`. Bank 1A
  is analog-only (above), so D3–D6 are on inner bank-8 balls (C8, D7, E7, D10) and CLK on J4.
- Right edge (banks 6, 5) faces pins 40–21: A0–A2 and the control outputs/inputs `/RFSH` … `/RD`.
- Top edge (bank 8) faces the pin 1/40 end: A3–A15. The DIP pins there are 10–24 mm away, so they enter
  from the top edge, ordered so no two straight-line routes cross.
- Bottom edge (bank 3) faces the pin 20/21 end and carries only the cable's LVDS pairs. The cable connector
  belongs at this end.

Each Z80 signal was put on the free ball nearest its DIP pin (minimum total distance, with a penalty for balls
inside the second ring, which need a via). Every FPGA target signal goes to a translator first, not to the DIP
pin, so what matters for layout is the FPGA-to-translator route. Inner balls, each needing a via in the
depopulated channel: `/IORQ` (L4), `/RD` (M12), and since bank 1A became analog-only, CLK (J4) and D3–D6 (C8, D7,
E7, D10).

Why not rotate: 90° and 270° save about 1.5 % of total trace length, but point bank 3 at a DIP column. The
LVDS pairs would then route sideways between DIP pins, and that edge's balls are lost to target signals.
180° moves A0–A15 onto inner balls.

## Banks and voltages

| Bank | VCCIO | Use |
|------|-------|-----|
| 1B, 2, 5, 6, 8 | 3.3 V | Target signals (through the level translators), oscillator |
| 1A | 3.3 V | No user I/O: `ADC1IN` balls reserved by the ADC |
| 3 | 2.5 V | LVDS only: link TX/RX and probe pairs |

MAX 10 has true LVDS transmitters only in bank 3 (`DIFFIO_TX_RX_B*`), and LVDS needs VCCIO 2.5 V, so the
board needs a 2.5 V rail for bank 3. The remaining bank 3 balls (`x` below) can only take 2.5 V signals.

## Ball map

Top view, not rotated (row A toward DIP pin 1/40, column 1 toward DIP pins 1–20). `DIRn`/`OEn` = translator
controls (`o_xlat_dir[n]`/`o_xlat_oe_n[n]`), `CLKDIR` = `o_clk_dir`, `o` = free 3.3 V I/O, `x` = free bank 3 (2.5 V) I/O,
`an` = bank-1A `ADC1IN` ball (reserved by the ADC, no user I/O), `.` = power, ground or no ball.

```
        1       2       3       4       5       6       7       8       9       10      11      12      13      14      15
A       .       A15     A14     .       A12     .       A11     .       A10     .       A9      .       A7      A5      .
B       an      .       .       A13     .       DIR2    OE2     DIR0    .       .       LED     A8      A6      A4      A3
C       an      an      .       .       .       .       .       D3      .       .       .       .       .       DIR1    A2
D       .       an      .       ANAIN1  .       nSTATUS D4      CFGSEL  .       D6      o       o       .       .       .
E       an      an      .       REFGND  .       CONFDN  D5      nCONFIG o       o       o       .       .       OE1     A1
F       .       .       .       VREF    an      .       .       .       .       .       o       o       .       .       .
G       TMS     D2      .       .       an      .       JTAGEN  .       .       .       o       o       .       .       A0
H       .       .       OE0     TDO     TDI     .       .       .       .       .       o       o       o       .       .
J       TCK     D7      .       CLK     OE4     .       .       .       o       .       o       o       .       /RESET  /RFSH
K       .       D1      .       OSC     CLKDIR  .       .       .       .       .       OE3     o       .       /WAIT   .
L       D0      .       .       /IORQ   DIR4    x       x       x       x       x       DIR3    .       .       .       /M1
M       .       .       .       x       x       .       x       x       x       .       x       /RD     .       /BUSACK .
N       /INT    .       .       .       .       .       .       x       .       .       .       .       .       /WR     /BUSREQ
P       /NMI    /HALT   x       x       .       TX-     TX+     RX+     PRB-    .       .       x       .       x       x
R       .       /MREQ   x       .       x       .       RX-     .       PRB+    .       x       .       x       x       .
```

## Target signals

The Z80 40-pin DIP pinout, with the FPGA ball for each signal. Pins 11 (+5 V) and 29 (GND) are not FPGA pins.
All target ports are `inout` (the pod must be able to drive or read every CPU pin); 3.3-V LVTTL. Each runs through
one of five SN74LVC245A translators (U2–U6 in `pod-hardware.md`), except CLK, which has its own 74LVC1T45 (U7);
the translator column gives which.

| DIP | Z80 | Port | Ball | Bank | Translator | Note |
|-----|-----|------|------|------|------------|------|
| 1 | A11 | `io_tgt_a[11]` | A7 | 8 | U4 AH | |
| 2 | A12 | `io_tgt_a[12]` | A5 | 8 | U4 AH | |
| 3 | A13 | `io_tgt_a[13]` | B4 | 8 | U4 AH | |
| 4 | A14 | `io_tgt_a[14]` | A3 | 8 | U4 AH | |
| 5 | A15 | `io_tgt_a[15]` | A2 | 8 | U4 AH | |
| 6 | CLK | `io_tgt_clk` | J4 | 2 | U7 1T45 | inner ball (CLK0n), via |
| 7 | D4 | `io_tgt_d[4]` | D7 | 8 | U2 D | inner ball, via |
| 8 | D3 | `io_tgt_d[3]` | C8 | 8 | U2 D | inner ball, via |
| 9 | D5 | `io_tgt_d[5]` | E7 | 8 | U2 D | inner ball, via |
| 10 | D6 | `io_tgt_d[6]` | D10 | 8 | U2 D | inner ball, via |
| 12 | D2 | `io_tgt_d[2]` | G2 | 1B | U2 D | |
| 13 | D7 | `io_tgt_d[7]` | J2 | 1B | U2 D | |
| 14 | D0 | `io_tgt_d[0]` | L1 | 1B | U2 D | |
| 15 | D1 | `io_tgt_d[1]` | K2 | 1B | U2 D | |
| 16 | /INT | `io_tgt_int_n` | N1 | 2 | U6 IN | |
| 17 | /NMI | `io_tgt_nmi_n` | P1 | 2 | U6 IN | |
| 18 | /HALT | `io_tgt_halt_n` | P2 | 2 | U5 OUT | |
| 19 | /MREQ | `io_tgt_mreq_n` | R2 | 2 | U5 OUT | |
| 20 | /IORQ | `io_tgt_iorq_n` | L4 | 2 | U5 OUT | inner ball, via |
| 21 | /RD | `io_tgt_rd_n` | M12 | 5 | U5 OUT | inner ball, via |
| 22 | /WR | `io_tgt_wr_n` | N14 | 5 | U5 OUT | |
| 23 | /BUSACK | `io_tgt_busack_n` | M14 | 5 | U5 OUT | |
| 24 | /WAIT | `io_tgt_wait_n` | K14 | 5 | U6 IN | |
| 25 | /BUSREQ | `io_tgt_busreq_n` | N15 | 5 | U6 IN | |
| 26 | /RESET | `io_tgt_reset_n` | J14 | 5 | U6 IN | |
| 27 | /M1 | `io_tgt_m1_n` | L15 | 5 | U5 OUT | |
| 28 | /RFSH | `io_tgt_rfsh_n` | J15 | 6 | U5 OUT | |
| 30 | A0 | `io_tgt_a[0]` | G15 | 6 | U3 AL | |
| 31 | A1 | `io_tgt_a[1]` | E15 | 6 | U3 AL | |
| 32 | A2 | `io_tgt_a[2]` | C15 | 6 | U3 AL | |
| 33 | A3 | `io_tgt_a[3]` | B15 | 8 | U3 AL | |
| 34 | A4 | `io_tgt_a[4]` | B14 | 8 | U3 AL | |
| 35 | A5 | `io_tgt_a[5]` | A14 | 8 | U3 AL | |
| 36 | A6 | `io_tgt_a[6]` | B13 | 8 | U3 AL | |
| 37 | A7 | `io_tgt_a[7]` | A13 | 8 | U3 AL | |
| 38 | A8 | `io_tgt_a[8]` | B12 | 8 | U4 AH | |
| 39 | A9 | `io_tgt_a[9]` | A11 | 8 | U4 AH | |
| 40 | A10 | `io_tgt_a[10]` | A9 | 8 | U4 AH | |

`io_tgt_d[2]` (G2), `io_tgt_nmi_n` (P1), `io_tgt_m1_n` (L15), `io_tgt_a[1]` (E15) and `io_tgt_a[7]` (A13) are
on VREF balls; with no voltage-referenced standard in their banks these are ordinary I/O.

## Other pins

| Function | Port | Ball(s) | Notes |
|----------|------|---------|-------|
| Board oscillator | `i_osc_clk` | K4 (CLK1p) | Dedicated clock input to PLL_1 (`main_pll`, 50 MHz in, as on the dev kit) |
| Link TX (pod → handheld) | `o_link_tx` | P7 / P6 | True LVDS TX (`DIFFIO_TX_RX_B5`) |
| Link RX (handheld → pod) | `i_link_rx` | P8 / R7 | `DIFFIO_RX_B6`, external 100 Ω termination |
| Probe level (handheld → pod) | `i_probe` | R9 / P9 | `DIFFIO_RX_B8`, external 100 Ω termination |
| JTAG | – | G1 TMS, J1 TCK, H5 TDI, H4 TDO, G7 JTAGEN | Left dedicated; to the programming header |
| Configuration | – | E8 nCONFIG, D6 nSTATUS, E6 CONF_DONE, D8 CONFIG_SEL | Not used as I/O (pull-ups per the MAX 10 pin connection guidelines) |
| Translator controls | `o_xlat_dir[4:0]`, `o_xlat_oe_n[4:0]` | see below | One DIR and one OE_n per SN74LVC245A |
| CLK translator direction | `o_clk_dir` | K5 (CLK1n) | 74LVC1T45 DIR (no OE); pulled down = read; static, so it may sit beside the oscillator input |
| Status LED | `o_led_n` | B11 | Active low |
| Target +5 V sense | – | D4 (ANAIN1), E4 REFGND, F4 ADC_VREF | Dedicated ADC input (10M08SA only), 20 kΩ / 10 kΩ divider from DIP pin 11; channel set by the ADC IP (`ip/tgt_adc`), internal 3.3 V reference. Connect REFGND and ADC_VREF per the MAX 10 pin connection guidelines for an internal reference |

Quartus places the `n` ball of each LVDS pair from the `p` assignment. MAX 10 has no on-chip LVDS termination,
so each receive pair needs a 100 Ω resistor at the FPGA (and fail-safe bias, requirements §9 item 1).

## Translator controls

| Index | Translator | Signals | DIR ball | OE_n ball |
|-------|-----------|---------|----------|-----------|
| 0 | U2 | D0–D7 | B8 | H3 |
| 1 | U3 | A0–A7 | C14 | E14 |
| 2 | U4 | A8–A15 | B6 | B7 |
| 3 | U5 | CPU outputs: `/M1` `/MREQ` `/IORQ` `/RD` `/WR` `/RFSH` `/HALT` `/BUSACK` | L11 | K11 |
| 4 | U6 | CPU inputs: `/WAIT` `/INT` `/NMI` `/BUSREQ` `/RESET` (3 channels spare) | L5 | J5 |
| – | U7 (74LVC1T45) | CLK | K5 | – |

DIR = 1 drives A → B (FPGA → target); OE_n = 1 puts both sides of that translator in Hi-Z. Each pair sits next to
its group's balls. DIR0 toggles on every data-bus read/write; it is on B8 (second ring), next to D3–D6.

## Free I/O

16 free 3.3 V balls (`o` in the map, all inner: banks 8, 6 and 5) and 22 free bank 3 balls (2.5 V). Bank 1A has
none (ADC). No free clock-capable balls remain (J4 = CLK, K5 = `o_clk_dir`).

## Fit and the ADC

`make compile BOARD=pod` (`top_pod`, 10M08SAM153C8G, with the ADC) fits with this pin file, banks 1B/2/5/6/8 at
3.3 V and bank 3 at 2.5 V; the PLL input is a dedicated pin and the three LVDS pairs place as listed. The Fitter
pin tables show the I/O-cell registers packed on every target pin that has one.

Quartus gives critical warning 16248 ("placed too close with ADC pins") for most target pins: on an 8 × 8 mm
package nearly every ball is close to the ADC. Switching I/O adds noise to ADC samples. That is accepted here: the
ADC only monitors the target's DC supply, `tgt_power` averages 16 samples, and the power-good thresholds (4.25 /
4.5 V) need about 1 %, far above a few LSB of noise (1 LSB = 2.4 mV at the target).
