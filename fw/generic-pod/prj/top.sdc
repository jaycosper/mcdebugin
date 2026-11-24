## Timing constraints for top (MAX 10 10M08SAE144C8GES, EK-10M08E144)

set_time_format -unit ns -decimal_places 3

#**************************************************************
# Clocks
#**************************************************************

# 50 MHz board oscillator
create_clock -name {i_clk} -period 20.000 -waveform {0.000 10.000} [get_ports {i_clk}]

# main_pll outputs (from the PLL's own settings):
#   clk[0] = 125 MHz sys_clk      -- system logic and soft-LVDS fast (DDR bit) clock
#   clk[1] =  25 MHz lvds frame   -- 8b10b symbol clock and soft-LVDS sync clock
# Both come from one PLL at an integer ratio, so they are related clocks: transfers between
# them (soft-LVDS serializer/deserializer, cross-clock FIFOs) are timed, not cut.
derive_pll_clocks
derive_clock_uncertainty

# Forwarded LVDS clock: sys_clk driven straight out to o_lvds_clk
create_generated_clock -name {lvds_fwd_clk} \
    -source [get_pins {u_clk|altpll_component|auto_generated|pll1|clk[0]}] \
    [get_ports {o_lvds_clk}]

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
# LVDS link data (intentionally unconstrained for now)
#**************************************************************

# o_lvds_tx (DDR, 250 Mbps) is launched by sys_clk and forwarded with lvds_fwd_clk; its
# set_output_delay depends on the main unit's receiver setup/hold, which is not yet defined.
# i_lvds_rx arrives with no clock of its own (phase relative to sys_clk is unknown), and
# lvds_rxtx word-aligns at runtime, so there is no meaningful set_input_delay yet.
# Both stay unconstrained (not false-pathed) so they remain visible in the unconstrained-paths
# report until the link's clocking scheme is specified.
