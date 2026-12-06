# Efinity trial constraints (top_efx). sys_clk comes from the Interface Designer PLL; if the PLL
# output is named differently there, rename the clock pin here.
create_clock -name sys_clk -period 8.000 [get_ports {i_sys_clk}]

# T80pa registers change only on CEN_p / CEN_n, which top_efx makes 8 sys_clk apart
set_multicycle_path -setup 8 -from [get_cells {u_t80/*}] -to [get_cells {u_t80/*}]
set_multicycle_path -hold 7 -from [get_cells {u_t80/*}] -to [get_cells {u_t80/*}]

# Target pins are asynchronous to sys_clk (sampled and turned into enables); the link UART is
# oversampled. No I/O timing for the trial.
set_false_path -from [get_ports {i_tgt_* i_link_rx i_probe i_tgt_pwr_comp i_pll_locked}]
set_false_path -to [get_ports {o_*}]
