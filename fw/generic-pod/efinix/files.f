# Sources for the Efinity trial, relative to fw/generic-pod/. Packages first. Keep in step with
# prj/sources.cmake (everything pod_core needs, minus the MAX 10-only tgt_power/ADC and debounce).
inc/auto_version_pkg.sv
inc/protocol_pkg.sv
modules/uart_phy/src/uart_phy.sv
modules/msg_decoder/src/msg_decoder.sv
modules/msg_encoder/src/msg_encoder.sv
modules/pod_protocol/src/pod_protocol.sv
modules/tgt_clock/src/tgt_clock.sv
modules/tgt_xlat/src/tgt_xlat.sv
modules/z80_bus/src/z80_bus.sv
modules/pod_cmd/src/pod_cmd.sv
modules/pod_test/src/pod_test.sv
modules/pod_idle/src/pod_idle.sv
modules/pod_sig/src/pod_sig.sv
modules/pin_test/src/pin_test.sv
modules/pod_core/src/pod_core.sv
efinix/_ext/T80/T80_ALU.vhd
efinix/_ext/T80/T80_MCode.vhd
efinix/_ext/T80/T80_Reg.vhd
efinix/_ext/T80/T80.vhd
efinix/_ext/T80/T80pa.vhd
efinix/src/top_efx.sv
