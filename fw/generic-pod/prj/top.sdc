## Timing constraints for top (MAX 10 10M08SAE144C8GES, EK-10M08E144)

set_time_format -unit ns -decimal_places 3

#**************************************************************
# Clocks
#**************************************************************

# 50 MHz board oscillator
create_clock -name {i_clk} -period 20.000 -waveform {0.000 10.000} [get_ports {i_clk}]

# main_pll outputs (from the PLL's own settings):
#   clk[0] = 125 MHz sys_clk      -- all logic, including the UART link
#   clk[1] =  25 MHz              -- unused since the link moved to UART
derive_pll_clocks
derive_clock_uncertainty

#**************************************************************
# Asynchronous I/O
#**************************************************************

# Reset only drives the PLL's asynchronous areset
set_false_path -from [get_ports {i_resetn}]

# Switches are synchronized (3 flops) and debounced in sys_clk domain
set_false_path -from [get_ports {i_switch[*]}]

# LEDs are human-visible status, no timing requirement
set_false_path -to [get_ports {o_leds[*]}]

#**************************************************************
# Link: UART over LVDS (10 Mbit/s, asynchronous)
#**************************************************************

# i_lvds_rx is asynchronous to sys_clk and goes through a 2-flop synchronizer in uart_phy, which
# samples each 100 ns bit at mid-bit. o_lvds_tx is a registered output whose bits last 100 ns;
# pin-to-pin skew of a few ns is irrelevant to the handheld's UART.
set_false_path -from [get_ports {i_lvds_rx}]
set_false_path -to [get_ports {o_lvds_tx}]
