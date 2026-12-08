# Pin assignments for the pod board: MAX 10 10M16SAU169C8G (11 x 11 mm U169 UBGA, 0.8 mm pitch).
# The 10M08SAU169C8G has the same package and can be used for test mode only (not enough logic for
# the T80 core); check Quartus Pin Planner's migration view before relying on that.
#
# Ball map and rationale: pod/docs/pod-pinout.md; parts and board decisions: pod/docs/pod-hardware.md.
# Sourced by prj/top.tcl for BOARD=pod (top level top_pod.sv).
#
# Orientation: not rotated. Ball A1 (package pin-1 corner) points toward Z80 DIP pin 1, so the FPGA's
# left edge (banks 1A/1B/2) faces DIP pins 1-20, its right edge (banks 6/5) faces pins 40-21, its top
# edge (bank 8) faces the pin 1/40 end and its bottom edge (bank 3) faces the pin 20/21 end, where the
# cable leaves. Each Z80 signal is on the free ball nearest its DIP pin; all of them are on the outer
# two ball rings (no via needed at 0.8 mm pitch).
#
# Banks 1B, 2, 5, 6, 8: VCCIO 3.3 V, target signals (through the level translators).
# Bank 1A: no user I/O. With the ADC in use (target supply on ANAIN1, ball D2), Quartus reserves every
# bank-1A ADC1IN ball (B1 C1 C2 D1 E1 E3 E4 F1) as analog input.
# Bank 3: VCCIO 2.5 V, LVDS only (true LVDS TX exists only in bank 3; MAX 10 LVDS needs VCCIO 2.5 V).
# Kept free: JTAG (G1 TMS, G2 TCK, F5 TDI, F6 TDO, E5 JTAGEN), config (E7 nCONFIG, C4 nSTATUS,
# C5 CONF_DONE, D7 CONFIG_SEL) and the optional DEV_CLRn (B9), DEV_OE (D8), CRC_ERROR (D6).

# ---- Target: Z80 40-pin DIP (pin 11 +5V and pin 29 GND are not FPGA pins) ----
set_location_assignment PIN_A7   -to {io_tgt_a[11]}      ;# DIP  1 A11     bank 8
set_location_assignment PIN_A6   -to {io_tgt_a[12]}      ;# DIP  2 A12     bank 8
set_location_assignment PIN_A5   -to {io_tgt_a[13]}      ;# DIP  3 A13     bank 8
set_location_assignment PIN_A4   -to {io_tgt_a[14]}      ;# DIP  4 A14     bank 8
set_location_assignment PIN_B4   -to {io_tgt_a[15]}      ;# DIP  5 A15     bank 8 (second ring)
set_location_assignment PIN_A3   -to {io_tgt_clk}        ;# DIP  6 CLK     bank 8
set_location_assignment PIN_A2   -to {io_tgt_d[4]}       ;# DIP  7 D4      bank 8
set_location_assignment PIN_B3   -to {io_tgt_d[3]}       ;# DIP  8 D3      bank 8 (second ring)
set_location_assignment PIN_B2   -to {io_tgt_d[5]}       ;# DIP  9 D5      bank 8 (second ring)
set_location_assignment PIN_H1   -to {io_tgt_d[6]}       ;# DIP 10 D6      bank 1B
set_location_assignment PIN_K1   -to {io_tgt_d[2]}       ;# DIP 12 D2      bank 2
set_location_assignment PIN_L1   -to {io_tgt_d[7]}       ;# DIP 13 D7      bank 2
set_location_assignment PIN_M1   -to {io_tgt_d[0]}       ;# DIP 14 D0      bank 2
set_location_assignment PIN_K2   -to {io_tgt_d[1]}       ;# DIP 15 D1      bank 2 (second ring)
set_location_assignment PIN_L2   -to {io_tgt_int_n}      ;# DIP 16 /INT    bank 2 (second ring)
set_location_assignment PIN_M2   -to {io_tgt_nmi_n}      ;# DIP 17 /NMI    bank 2 (second ring)
set_location_assignment PIN_N2   -to {io_tgt_halt_n}     ;# DIP 18 /HALT   bank 2
set_location_assignment PIN_M3   -to {io_tgt_mreq_n}     ;# DIP 19 /MREQ   bank 2 (second ring)
set_location_assignment PIN_N3   -to {io_tgt_iorq_n}     ;# DIP 20 /IORQ   bank 2
set_location_assignment PIN_L12  -to {io_tgt_rd_n}       ;# DIP 21 /RD     bank 5 (second ring)
set_location_assignment PIN_K12  -to {io_tgt_wr_n}       ;# DIP 22 /WR     bank 5 (second ring)
set_location_assignment PIN_J12  -to {io_tgt_busack_n}   ;# DIP 23 /BUSACK bank 5 (second ring)
set_location_assignment PIN_L13  -to {io_tgt_wait_n}     ;# DIP 24 /WAIT   bank 5
set_location_assignment PIN_K13  -to {io_tgt_busreq_n}   ;# DIP 25 /BUSREQ bank 5
set_location_assignment PIN_J13  -to {io_tgt_reset_n}    ;# DIP 26 /RESET  bank 5
set_location_assignment PIN_H13  -to {io_tgt_m1_n}       ;# DIP 27 /M1     bank 5
set_location_assignment PIN_G13  -to {io_tgt_rfsh_n}     ;# DIP 28 /RFSH   bank 5
set_location_assignment PIN_F13  -to {io_tgt_a[0]}       ;# DIP 30 A0      bank 6
set_location_assignment PIN_E13  -to {io_tgt_a[1]}       ;# DIP 31 A1      bank 6
set_location_assignment PIN_D13  -to {io_tgt_a[2]}       ;# DIP 32 A2      bank 6
set_location_assignment PIN_C13  -to {io_tgt_a[3]}       ;# DIP 33 A3      bank 6
set_location_assignment PIN_B13  -to {io_tgt_a[4]}       ;# DIP 34 A4      bank 6
set_location_assignment PIN_B12  -to {io_tgt_a[5]}       ;# DIP 35 A5      bank 6 (second ring)
set_location_assignment PIN_A12  -to {io_tgt_a[6]}       ;# DIP 36 A6      bank 6
set_location_assignment PIN_B11  -to {io_tgt_a[7]}       ;# DIP 37 A7      bank 6 (second ring)
set_location_assignment PIN_A11  -to {io_tgt_a[8]}       ;# DIP 38 A8      bank 8
set_location_assignment PIN_A10  -to {io_tgt_a[9]}       ;# DIP 39 A9      bank 8
set_location_assignment PIN_A9   -to {io_tgt_a[10]}      ;# DIP 40 A10     bank 8

set_instance_assignment -name IO_STANDARD "3.3-V LVTTL" -to io_tgt_*

# I/O-cell registers (top_pod.sv): the first flop after each sampled input and every target-bound
# output and output enable sit in the I/O cell, for a fixed, small pin-to-pin skew
# (pod/docs/clocking.md §7-§8). The Fitter report lists any register it could not pack.
foreach pin {io_tgt_d[*] io_tgt_wait_n io_tgt_int_n io_tgt_nmi_n io_tgt_reset_n io_tgt_busreq_n
             io_tgt_clk} {
    set_instance_assignment -name FAST_INPUT_REGISTER ON -to $pin
}
foreach pin {io_tgt_a[*] io_tgt_d[*] io_tgt_m1_n io_tgt_mreq_n io_tgt_iorq_n io_tgt_rd_n io_tgt_wr_n
             io_tgt_rfsh_n io_tgt_halt_n io_tgt_busack_n} {
    set_instance_assignment -name FAST_OUTPUT_REGISTER ON -to $pin
    set_instance_assignment -name FAST_OUTPUT_ENABLE_REGISTER ON -to $pin
}

# ---- Level translators: five SN74LVC245A (3.3 V, 5 V-tolerant TTL inputs) + one 74LVC1T45 for CLK ----
# 245A index: 0 = D0-D7, 1 = A0-A7, 2 = A8-A15, 3 = CPU outputs (/M1 /MREQ /IORQ /RD /WR /RFSH /HALT /BUSACK),
# 4 = CPU inputs (/WAIT /INT /NMI /BUSREQ /RESET). DIR = 1: A -> B (pod drives the target).
# OE_n = 1: both sides Hi-Z; each OE_n has an external pull-up so the translators stay off until configured.
# CLK goes through a 74LVC1T45 (VCCB = target +5 V): o_clk_dir = 1 drives the target CLK; pulled down (read).
set_location_assignment PIN_J1   -to {o_xlat_dir[0]}      ;# D0-D7, toggles every read/write
set_location_assignment PIN_J2   -to {o_xlat_oe_n[0]}
set_location_assignment PIN_C12  -to {o_xlat_dir[1]}      ;# A0-A7
set_location_assignment PIN_B10  -to {o_xlat_oe_n[1]}
set_location_assignment PIN_B6   -to {o_xlat_dir[2]}      ;# A8-A15
set_location_assignment PIN_A8   -to {o_xlat_oe_n[2]}
set_location_assignment PIN_G12  -to {o_xlat_dir[3]}      ;# CPU outputs
set_location_assignment PIN_F12  -to {o_xlat_oe_n[3]}
set_location_assignment PIN_E12  -to {o_xlat_dir[4]}      ;# CPU inputs
set_location_assignment PIN_D12  -to {o_xlat_oe_n[4]}
set_location_assignment PIN_B5   -to o_clk_dir            ;# 74LVC1T45 DIR (static), next to CLK
set_instance_assignment -name IO_STANDARD "3.3-V LVTTL" -to o_xlat_*
set_instance_assignment -name IO_STANDARD "3.3-V LVTTL" -to o_clk_dir
set_instance_assignment -name FAST_OUTPUT_REGISTER ON -to o_xlat_*

# ---- Status LED (active low) ----
set_location_assignment PIN_F8   -to o_led_n
set_instance_assignment -name IO_STANDARD "3.3-V LVTTL" -to o_led_n

# Target +5 V sense: divider into ANAIN1 (ball D2), dedicated ADC input, assigned by the ADC IP, not here.

# ---- Board clock: oscillator into dedicated clock input CLK1p (bank 2), feeds main_pll (PLL1) ----
set_location_assignment PIN_H4   -to i_osc_clk
set_instance_assignment -name IO_STANDARD "3.3-V LVTTL" -to i_osc_clk

# ---- Cable (bank 3, 2.5 V): assign the p ball; Quartus places the n ball of the pair ----
# External 100 ohm termination across each receive pair at the FPGA (no on-chip LVDS termination).
set_location_assignment PIN_M7   -to o_link_tx            ;# DIFFIO_TX_RX_B5p (n = N6), true LVDS TX
set_location_assignment PIN_N8   -to i_link_rx            ;# DIFFIO_RX_B6p    (n = N7)
set_location_assignment PIN_N9   -to i_probe              ;# DIFFIO_RX_B17p   (n = N10), probe level
set_instance_assignment -name IO_STANDARD LVDS -to o_link_tx
set_instance_assignment -name IO_STANDARD LVDS -to i_link_rx
set_instance_assignment -name IO_STANDARD LVDS -to i_probe
