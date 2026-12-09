# Sources for the Efinity trial, relative to pod/fw/. Packages first. Keep in step with
# prj/sources.cmake (everything pod_core needs, plus tgt_power and pod_hk for the I2C ADC,
# minus debounce). T80pa as VHDL from scripts/fetch_t80.sh (Quartus and Verilator use its Verilog
# netlist ext/T80/T80pa.v).
inc/auto_version_pkg.sv
inc/protocol_pkg.sv
modules/uart_phy/src/uart_phy.sv
modules/msg_decoder/src/msg_decoder.sv
modules/msg_encoder/src/msg_encoder.sv
modules/pod_protocol/src/pod_protocol.sv
modules/tgt_clock/src/tgt_clock.sv
modules/tgt_xlat/src/tgt_xlat.sv
modules/tgt_sample/src/tgt_sample.sv
modules/z80_bus/src/z80_bus.sv
modules/pod_cmd/src/pod_cmd.sv
modules/pod_test/src/pod_test.sv
modules/pod_idle/src/pod_idle.sv
modules/pod_sig/src/pod_sig.sv
modules/pin_test/src/pin_test.sv
modules/run_ctl/src/run_ctl.sv
modules/cpu_z80/src/cpu_z80.sv
modules/tgt_power/src/tgt_power.sv
modules/pod_hk/src/pod_hk.sv
modules/pod_core/src/pod_core.sv
modules/reconfig_ctl/src/reconfig_ctl.sv
ext/T80/T80_ALU.vhd
ext/T80/T80_MCode.vhd
ext/T80/T80_Reg.vhd
ext/T80/T80.vhd
ext/T80/T80pa.vhd
efinix/src/top_efx.sv
