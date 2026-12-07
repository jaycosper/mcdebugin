# Efinity constraints for top_efx on Trion (pod T20F169I4 and the T20 kit; efinix/README.md).
# The clock (i_sys_clk, 125 MHz from the Interface Designer PLL) and the I/O-cell register timing
# (set_input_delay / set_output_delay on every registered target pin) come from Efinity's
# generated interface/<name>.pt.sdc, which the project lists before this file.

# T80pa registers change only on CEN_p / CEN_n, which top_efx makes 8 sys_clk apart
set_multicycle_path -setup 8 -from [get_cells {u_t80/*}] -to [get_cells {u_t80/*}]
set_multicycle_path -hold 7 -from [get_cells {u_t80/*}] -to [get_cells {u_t80/*}]

# Unregistered pins: asynchronous inputs (synchronized in the core; the link UART is
# oversampled) and static or slow outputs. Translator DIR/OE_n come from fabric registers and are
# sequenced in whole sys_clk cycles (tgt_xlat), so pad skew does not matter at this level.
set_false_path -from [get_ports {i_link_rx i_probe i_pll_locked i_i2c_scl_in i_i2c_sda_in}]
set_false_path -to [get_ports {o_link_tx o_led_n o_i2c_scl_out o_i2c_scl_oe o_i2c_sda_out o_i2c_sda_oe}]
set_false_path -to [get_ports {o_xlat_dir_d o_xlat_oe_n_d o_xlat_dir_bus o_xlat_oe_n_bus o_xlat_oe_n_ctl}]
