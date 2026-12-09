# Efinity constraints for top_golden (the updater image; pod/docs/fw-update.md). The clock comes
# from the generated interface/<name>_golden.pt.sdc, listed first.

# Unregistered pins: the link UART is oversampled; the translator controls are constant.
set_false_path -from [get_ports {i_link_rx i_pll_locked i_rc_error}]
set_false_path -to [get_ports {o_link_tx o_link_tx2 o_led_n}]
set_false_path -to [get_ports {o_xlat_dir_d o_xlat_oe_n_d o_xlat_dir_bus o_xlat_oe_n_bus o_xlat_oe_n_ctl}]
# Flash at sys_clk / 4 (31.25 MHz): SS_N, SCK and MOSI change on whole sys_clk edges two clocks
# apart, and MISO is sampled a full SCK period after the flash launched it (spi_flash).
set_false_path -to [get_ports {o_fl_ss_n o_fl_sck o_fl_mosi}]
set_false_path -from [get_ports {i_fl_miso}]
