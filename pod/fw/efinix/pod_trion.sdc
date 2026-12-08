# Efinity constraints for top_efx on Trion (pod T20F169I4 and the T20 kit; efinix/README.md).
# The clock (i_sys_clk, 125 MHz from the Interface Designer PLL) and the I/O-cell register timing
# (set_input_delay / set_output_delay on every registered target pin) come from Efinity's
# generated interface/<name>.pt.sdc, which the project lists before this file.

# T80pa (RUN mode) registers change only on ce_rise / ce_fall, >= pMIN_HALF_CYCLES = 5 sys_clk
# apart (tgt_clock lockout, pod/docs/clocking.md section 9): 5 cycles between them. Efinity flattens
# the design and names the core's output registers after the nets they drive in cpu_z80 and
# pod_core, so those names are listed too (not addr_q / c_addr and data_oe / c_data_oe, which load
# at other times).
set t80_regs [get_cells {u_pod_core/u_cpu_z80/u_t80/* u_pod_core/u_cpu_z80/mcycle* u_pod_core/u_cpu_z80/tstate* u_pod_core/u_cpu_z80/write* u_pod_core/u_cpu_z80/busak_n* u_pod_core/u_cpu_z80/t80_addr* u_pod_core/c_reg* u_pod_core/c_tstate* u_pod_core/c_m1_n* u_pod_core/c_mreq_n* u_pod_core/c_iorq_n* u_pod_core/c_rd_n* u_pod_core/c_wr_n* u_pod_core/c_rfsh_n* u_pod_core/c_halt_n* u_pod_core/c_core_busak_n* u_pod_core/c_data[*]}]
set_multicycle_path -setup 5 -from $t80_regs -to $t80_regs
set_multicycle_path -hold 4 -from $t80_regs -to $t80_regs
# cpu_z80's address register loads 2 clocks after an enable
set addr_regs [get_cells {u_pod_core/u_cpu_z80/addr_q* u_pod_core/c_addr*}]
set_multicycle_path -setup 2 -from $t80_regs -to $addr_regs
set_multicycle_path -hold 1 -from $t80_regs -to $addr_regs

# Unregistered pins: asynchronous inputs (synchronized in the core; the link UART is
# oversampled) and static or slow outputs. Translator DIR/OE_n come from fabric registers and are
# sequenced in whole sys_clk cycles (tgt_xlat), so pad skew does not matter at this level.
set_false_path -from [get_ports {i_link_rx i_probe i_pll_locked i_i2c_scl_in i_i2c_sda_in}]
set_false_path -to [get_ports {o_link_tx o_link_tx2 o_led_n o_i2c_scl_out o_i2c_scl_oe o_i2c_sda_out o_i2c_sda_oe}]
set_false_path -to [get_ports {o_xlat_dir_d o_xlat_oe_n_d o_xlat_dir_bus o_xlat_oe_n_bus o_xlat_oe_n_ctl}]
