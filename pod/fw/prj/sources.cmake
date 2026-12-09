# Add each library's CMake file

include(${IP_DIR}/ip.cmake)

# T80pa (MiSTer Z80 core, VHDL) as a Verilog netlist: fetched, patched and converted with GHDL by
# scripts/fetch_t80.sh into ext/T80 (git-ignored; a no-op once done). Simulated and linted as a
# SIM_SOURCE of the modules that use it, and added to the Quartus file list here (not linted).
set(T80_VERILOG ${PROJECT_TOP_DIR}/ext/T80/T80pa.v)
execute_process(
    COMMAND ${SCRIPTS_DIR}/fetch_t80.sh
    RESULT_VARIABLE T80_FETCH_RESULT
)
if(NOT T80_FETCH_RESULT EQUAL 0)
    message(FATAL_ERROR "scripts/fetch_t80.sh failed (needs git, network on first run, ghdl)")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${SCRIPTS_DIR}/fetch_t80.sh)
set(GLOBAL_SOURCES ${GLOBAL_SOURCES} ${T80_VERILOG} CACHE INTERNAL "global project list of sources")

include(${MODULES_DIR}/debounce/debounce.cmake)
include(${MODULES_DIR}/uart_phy/uart_phy.cmake)
include(${MODULES_DIR}/msg_decoder/msg_decoder.cmake)
include(${MODULES_DIR}/msg_encoder/msg_encoder.cmake)
include(${MODULES_DIR}/pod_protocol/pod_protocol.cmake)
include(${MODULES_DIR}/tgt_clock/tgt_clock.cmake)
include(${MODULES_DIR}/tgt_xlat/tgt_xlat.cmake)
include(${MODULES_DIR}/tgt_power/tgt_power.cmake)
include(${MODULES_DIR}/pod_hk/pod_hk.cmake)
include(${MODULES_DIR}/tgt_sample/tgt_sample.cmake)
include(${MODULES_DIR}/z80_bus/z80_bus.cmake)
include(${MODULES_DIR}/pod_cmd/pod_cmd.cmake)
include(${MODULES_DIR}/pod_test/pod_test.cmake)
include(${MODULES_DIR}/pod_idle/pod_idle.cmake)
include(${MODULES_DIR}/pod_sig/pod_sig.cmake)
include(${MODULES_DIR}/pin_test/pin_test.cmake)
include(${MODULES_DIR}/cpu_z80/cpu_z80.cmake)
include(${MODULES_DIR}/run_ctl/run_ctl.cmake)
include(${MODULES_DIR}/pod_core/pod_core.cmake)
include(${MODULES_DIR}/spi_flash/spi_flash.cmake)
include(${MODULES_DIR}/reconfig_ctl/reconfig_ctl.cmake)
include(${MODULES_DIR}/fw_updater/fw_updater.cmake)
include(${MODULES_DIR}/pod_golden/pod_golden.cmake)
include(${PROJECT_TOP_DIR}/src/top.cmake)
include(${PROJECT_TOP_DIR}/src/top_pod.cmake)
include(${PROJECT_TOP_DIR}/src/quartus.cmake)
