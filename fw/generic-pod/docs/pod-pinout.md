# Pod board pinout (10M08 M153)

Ball assignment for the pod board's FPGA, a MAX 10 **10M08SCM153C8G** (8 x 8 mm MBGA, 0.5 mm pitch, single
supply). The pin file is `prj/pins_pod_m153.tcl`. The build still targets the EK-10M08E144 dev kit, so nothing
sources that file yet; it was checked with a trial fit (below). It is a first pass: move pins as the board layout
and the level-translator choice (requirements §9 item 11) need.

## Placement and orientation

The FPGA sits in the middle of the pod, between the two rows of the 40-pin DIP plug, centred on the plug (between
pins 10/11 and 30/31). It is **not rotated**: ball A1, the package's pin-1 corner, points toward DIP pin 1.
Seen from the top of the pod (same view as the Z80's top, pin 1 top left):

```
             DIP 1  o  A11                  A10   o DIP 40
                    :   (bank 8 faces this end)   :
             DIP 9  o  D5    +--------------+  A2 o DIP 32
             DIP 10 o  D6    | A1           |  A1 o DIP 31
             DIP 11 o  +5V   |  10M08 M153  |  A0 o DIP 30
             DIP 12 o  D2    |              | GND o DIP 29
                    :        +--------------+     :
                    :   bank 3 (LVDS) -> cable    :
             DIP 20 o  /IORQ                 /RD  o DIP 21
```

- Left edge (banks 1A, 1B, 2) faces DIP pins 1–20: data bus and `/INT`, `/NMI`, `/HALT`, `/MREQ`, `/IORQ`.
- Right edge (banks 6, 5) faces pins 40–21: A0–A2 and the control outputs/inputs `/RFSH` … `/RD`.
- Top edge (bank 8) faces the pin 1/40 end: A3–A15. The DIP pins there are 10–24 mm away, so they enter
  from the top edge, ordered so no two straight-line routes cross.
- Bottom edge (bank 3) faces the pin 20/21 end and carries only the cable's LVDS pairs. The cable connector
  belongs at this end.

Each Z80 signal is on the free ball nearest its DIP pin. The assignment minimises total distance, with a
penalty for balls inside the second ring (they need a via). 36 of the 38 signals are on the outer two rings.
`/IORQ` (L4) and `/RD` (M12) are inner balls and need a via each in the depopulated channel.

Why not rotate: 90° and 270° save about 1.5 % of total trace length, but point bank 3 at a DIP column. The
LVDS pairs would then route sideways between DIP pins, and that edge's balls are lost to target signals.
180° moves A0–A15 onto inner balls.

## Banks and voltages

| Bank | VCCIO | Use |
|------|-------|-----|
| 1A, 1B, 2, 5, 6, 8 | 3.3 V | Target signals (through the +5 V level translators), oscillator |
| 3 | 2.5 V | LVDS only: link TX/RX and probe pairs |

MAX 10 has true LVDS transmitters only in bank 3 (`DIFFIO_TX_RX_B*`), and LVDS needs VCCIO 2.5 V, so the
board needs a 2.5 V rail for bank 3. The remaining bank 3 balls (`x` below) can only take 2.5 V signals.

## Ball map

Top view, not rotated (row A toward DIP pin 1/40, column 1 toward DIP pins 1–20). `o` = free 3.3 V I/O,
`x` = free bank 3 (2.5 V) I/O, `.` = power, ground or no ball.

```
        1       2       3       4       5       6       7       8       9       10      11      12      13      14      15
A       .       A15     A14     .       A12     .       A11     .       A10     .       A9      .       A7      A5      .
B       D4      .       .       A13     .       o       o       o       .       .       o       A8      A6      A4      A3
C       D3      CLK     .       .       .       .       .       o       .       .       .       .       .       o       A2
D       .       D5      .       .       .       nSTATUS o       CFGSEL  .       o       o       o       .       .       .
E       D6      o       .       .       .       CONFDN  o       nCONFIG o       o       o       .       .       o       A1
F       .       .       .       .       o       .       .       .       .       .       o       o       .       .       .
G       TMS     D2      .       .       o       .       JTAGEN  .       .       .       o       o       .       .       A0
H       .       .       o       TDO     TDI     .       .       .       .       .       o       o       o       .       .
J       TCK     D7      .       o       o       .       .       .       o       .       o       o       .       /RESET  /RFSH
K       .       D1      .       OSC     o       .       .       .       .       .       o       o       .       /WAIT   .
L       D0      .       .       /IORQ   o       x       x       x       x       x       o       .       .       .       /M1
M       .       .       .       x       x       .       x       x       x       .       x       /RD     .       /BUSACK .
N       /INT    .       .       .       .       .       .       x       .       .       .       .       .       /WR     /BUSREQ
P       /NMI    /HALT   x       x       .       TX-     TX+     RX+     PRB-    .       .       x       .       x       x
R       .       /MREQ   x       .       x       .       RX-     .       PRB+    .       x       .       x       x       .
```

## Target signals

The Z80 40-pin DIP pinout, with the FPGA ball for each signal. Pins 11 (+5 V) and 29 (GND) are not FPGA pins.
All target ports are `inout` (the pod must be able to drive or read every CPU pin); 3.3-V LVTTL.

| DIP | Z80 | Port | Ball | Bank | Note |
|-----|-----|------|------|------|------|
| 1 | A11 | `io_tgt_a[11]` | A7 | 8 | |
| 2 | A12 | `io_tgt_a[12]` | A5 | 8 | |
| 3 | A13 | `io_tgt_a[13]` | B4 | 8 | |
| 4 | A14 | `io_tgt_a[14]` | A3 | 8 | |
| 5 | A15 | `io_tgt_a[15]` | A2 | 8 | |
| 6 | CLK | `io_tgt_clk` | C2 | 1A | |
| 7 | D4 | `io_tgt_d[4]` | B1 | 1A | |
| 8 | D3 | `io_tgt_d[3]` | C1 | 1A | |
| 9 | D5 | `io_tgt_d[5]` | D2 | 1A | |
| 10 | D6 | `io_tgt_d[6]` | E1 | 1A | |
| 12 | D2 | `io_tgt_d[2]` | G2 | 1B | |
| 13 | D7 | `io_tgt_d[7]` | J2 | 1B | |
| 14 | D0 | `io_tgt_d[0]` | L1 | 1B | |
| 15 | D1 | `io_tgt_d[1]` | K2 | 1B | |
| 16 | /INT | `io_tgt_int_n` | N1 | 2 | |
| 17 | /NMI | `io_tgt_nmi_n` | P1 | 2 | |
| 18 | /HALT | `io_tgt_halt_n` | P2 | 2 | |
| 19 | /MREQ | `io_tgt_mreq_n` | R2 | 2 | |
| 20 | /IORQ | `io_tgt_iorq_n` | L4 | 2 | inner ball, via |
| 21 | /RD | `io_tgt_rd_n` | M12 | 5 | inner ball, via |
| 22 | /WR | `io_tgt_wr_n` | N14 | 5 | |
| 23 | /BUSACK | `io_tgt_busack_n` | M14 | 5 | |
| 24 | /WAIT | `io_tgt_wait_n` | K14 | 5 | |
| 25 | /BUSREQ | `io_tgt_busreq_n` | N15 | 5 | |
| 26 | /RESET | `io_tgt_reset_n` | J14 | 5 | |
| 27 | /M1 | `io_tgt_m1_n` | L15 | 5 | |
| 28 | /RFSH | `io_tgt_rfsh_n` | J15 | 6 | |
| 30 | A0 | `io_tgt_a[0]` | G15 | 6 | |
| 31 | A1 | `io_tgt_a[1]` | E15 | 6 | |
| 32 | A2 | `io_tgt_a[2]` | C15 | 6 | |
| 33 | A3 | `io_tgt_a[3]` | B15 | 8 | |
| 34 | A4 | `io_tgt_a[4]` | B14 | 8 | |
| 35 | A5 | `io_tgt_a[5]` | A14 | 8 | |
| 36 | A6 | `io_tgt_a[6]` | B13 | 8 | |
| 37 | A7 | `io_tgt_a[7]` | A13 | 8 | |
| 38 | A8 | `io_tgt_a[8]` | B12 | 8 | |
| 39 | A9 | `io_tgt_a[9]` | A11 | 8 | |
| 40 | A10 | `io_tgt_a[10]` | A9 | 8 | |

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

Quartus places the `n` ball of each LVDS pair from the `p` assignment. MAX 10 has no on-chip LVDS termination,
so each receive pair needs a 100 Ω resistor at the FPGA (and fail-safe bias, requirements §9 item 1).

## Free I/O

36 free 3.3 V balls (`o` in the map) and 22 free bank 3 balls (2.5 V). Still to be assigned from them:

- level-translator direction and output-enable controls (depends on the parts, §9 item 11), including an
  enable that keeps every target pin Hi-Z while target power is absent (§5);
- target +5 V sense and power-source select (§5);
- status LEDs, if any.

Free outer-ring 3.3 V balls are scarce (E2, B6, B7, B8, B11, C14, E14). Most free balls are inner, which suits
control signals that run to translators above and below the FPGA.

## Trial fit

A dummy top with these ports (every target pin a registered tri-state, `main_pll` from the oscillator, LVDS
in/out) compiled for 10M08SCM153C8G with `prj/pins_pod_m153.tcl`: no errors, banks 1A/1B/2/5/6/8 at 3.3 V
and bank 3 at 2.5 V. The PLL input is a dedicated pin, and the three LVDS pairs place as listed.
