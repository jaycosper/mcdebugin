# ###############################
# #### User Defined Section #####
# ###############################
# module name
set(MODULE_NAME top_pod)
# # module source files
set(SOURCES
    ${INCLUDE_DIR}/auto_version_pkg.sv
    ${INCLUDE_DIR}/protocol_pkg.sv
    ${CMAKE_CURRENT_LIST_DIR}/${MODULE_NAME}.sv
)
# # sim/lint-only sources: all submodules + vendor IP stand-ins (behavioral models, PLL black box)
set(MODULE_SIM_SOURCES
    ${MODULES_DIR}/pod_protocol/src/pod_protocol.sv
    ${MODULES_DIR}/uart_phy/src/uart_phy.sv
    ${MODULES_DIR}/msg_decoder/src/msg_decoder.sv
    ${MODULES_DIR}/msg_encoder/src/msg_encoder.sv
    ${MODULES_DIR}/tgt_clock/src/tgt_clock.sv
    ${MODULES_DIR}/tgt_xlat/src/tgt_xlat.sv
    ${MODULES_DIR}/tgt_power/src/tgt_power.sv
    ${MODULES_DIR}/tgt_sample/src/tgt_sample.sv
    ${MODULES_DIR}/z80_bus/src/z80_bus.sv
    ${MODULES_DIR}/run_ctl/src/run_ctl.sv
    ${MODULES_DIR}/cpu_z80/src/cpu_z80.sv
    ${T80_VERILOG}
    ${MODULES_DIR}/pod_cmd/src/pod_cmd.sv
    ${MODULES_DIR}/pod_test/src/pod_test.sv
    ${MODULES_DIR}/pod_idle/src/pod_idle.sv
    ${MODULES_DIR}/pod_sig/src/pod_sig.sv
    ${MODULES_DIR}/pin_test/src/pin_test.sv
    ${MODULES_DIR}/pod_core/src/pod_core.sv
    ${PROJECT_TOP_DIR}/ip/main_pll/main_pll_bb.v
    ${PROJECT_TOP_DIR}/ip/tgt_adc/tgt_adc_bb.v
)
# # module-specific lint options
set(MODULE_SVLINT_OPTIONS -i ${CMAKE_CURRENT_LIST_DIR}/../inc)
# # module-specific lint options
set(MODULE_LINT_OPTIONS )
# # module-specific lint exceptions
set(MODULE_LINT_EXCEPTIONS )
# # module-specific format options
set(MODULE_FORMAT_OPTIONS )
# # module-specific testbench
set(MODULE_SIM_TESTBENCH
)
# ###############################

create_module_targets(
    MODULE_NAME ${MODULE_NAME}
    MODULE_DIR ${CMAKE_CURRENT_LIST_DIR}
    TESTBENCH ${MODULE_SIM_TESTBENCH}
    SOURCES ${SOURCES}
    SIM_SOURCES ${MODULE_SIM_SOURCES}
)
