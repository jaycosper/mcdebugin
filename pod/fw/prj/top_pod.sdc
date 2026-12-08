## Timing constraints for top_pod (pod board, MAX 10 10M16SAU169C8G)
##
## Everything runs on sys_clk (125 MHz). The target bus is not synchronous to it: the target CLK
## is sampled like any other input and turned into clock enables (pod/docs/clocking.md). So target
## pins get no input/output delays. Their timing is fixed by construction instead: every first
## input flop and every output / output-enable / translator-control flop is an I/O-cell register
## (FAST_*_REGISTER in pins_pod_u169.tcl), giving a pin skew of well under a sys_clk period. The
## Fitter's "Input/Output register placement" report confirms the packing.

set_time_format -unit ns -decimal_places 3

#**************************************************************
# Clocks
#**************************************************************

# 50 MHz board oscillator into CLK1p
create_clock -name {i_osc_clk} -period 20.000 -waveform {0.000 10.000} [get_ports {i_osc_clk}]

# main_pll: clk[0] = 10 MHz ADC clock (counter C0 feeds the ADC hard block), clk[1] = 125 MHz
# sys_clk. The ADC control core's own constraints (ip/tgt_adc, via its .qip) cut the hard-block
# to fabric paths; nothing else crosses between the two.
derive_pll_clocks
derive_clock_uncertainty
set_clock_groups -asynchronous \
    -group [get_clocks {u_clk|altpll_component|auto_generated|pll1|clk[0]}] \
    -group [get_clocks {u_clk|altpll_component|auto_generated|pll1|clk[1]}]

#**************************************************************
# Reset
#**************************************************************

# PLL lock asynchronously clears the 2-flop reset synchronizer (released on sys_clk)
set_false_path -to [get_registers {rst_sync[*]}]

#**************************************************************
# Handheld cable: UART over LVDS (10 Mbit/s, asynchronous) and probe level
#**************************************************************

# i_link_rx and i_probe go through 2-flop synchronizers; o_link_tx bits last 100 ns.
set_false_path -from [get_ports {i_link_rx i_probe}]
set_false_path -to [get_ports {o_link_tx}]

#**************************************************************
# Target socket (asynchronous to sys_clk, I/O-cell registers)
#**************************************************************

set_false_path -from [get_ports {io_tgt_*}]
set_false_path -to [get_ports {io_tgt_*}]
set_false_path -to [get_ports {o_xlat_dir[*] o_xlat_oe_n[*] o_clk_dir}]

# Status LED
set_false_path -to [get_ports {o_led_n}]

#**************************************************************
# Multicycle paths
#**************************************************************

# T80pa (RUN mode, cpu_z80): its registers change only on ce_rise / ce_fall, which tgt_clock
# spaces >= pMIN_HALF_CYCLES = 5 sys_clk apart (pod/docs/clocking.md section 9), so paths inside the
# core get 5 cycles. Paths into and out of the core (enables, edge-tapped inputs, pins, status)
# stay single-cycle.
set_multicycle_path -setup 5 -from [get_registers {*u_cpu_z80|*u_t80|*}] -to [get_registers {*u_cpu_z80|*u_t80|*}]
set_multicycle_path -hold 4 -from [get_registers {*u_cpu_z80|*u_t80|*}] -to [get_registers {*u_cpu_z80|*u_t80|*}]
# cpu_z80's address register loads 2 clocks after an enable
set_multicycle_path -setup 2 -from [get_registers {*u_cpu_z80|*u_t80|*}] -to [get_registers {*u_cpu_z80|addr_q[*]}]
set_multicycle_path -hold 1 -from [get_registers {*u_cpu_z80|*u_t80|*}] -to [get_registers {*u_cpu_z80|addr_q[*]}]
