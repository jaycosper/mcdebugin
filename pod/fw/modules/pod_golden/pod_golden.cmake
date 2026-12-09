# ###############################
# #### User Defined Section #####
# ###############################
# module name
get_filename_component(MODULE_NAME ${CMAKE_CURRENT_LIST_FILE} NAME_WE)
# # module source files
set(SOURCES
    ${INCLUDE_DIR}/protocol_pkg.sv
    ${CMAKE_CURRENT_LIST_DIR}/src/${MODULE_NAME}.sv
)
# # sim/lint-only sources: submodules
set(MODULE_SIM_SOURCES
    ${MODULES_DIR}/uart_phy/src/uart_phy.sv
    ${MODULES_DIR}/msg_decoder/src/msg_decoder.sv
    ${MODULES_DIR}/msg_encoder/src/msg_encoder.sv
    ${MODULES_DIR}/pod_protocol/src/pod_protocol.sv
    ${MODULES_DIR}/fw_updater/src/fw_updater.sv
    ${MODULES_DIR}/spi_flash/src/spi_flash.sv
    ${MODULES_DIR}/reconfig_ctl/src/reconfig_ctl.sv
)
# # module-specific lint options
set(MODULE_SVLINT_OPTIONS )
# # module-specific lint options
set(MODULE_LINT_OPTIONS )
# # module-specific lint exceptions
set(MODULE_LINT_EXCEPTIONS )
# # module-specific format options
set(MODULE_FORMAT_OPTIONS )
# # module-specific simulation options
set(MODULE_SIM_OPTIONS )
# # module-specific testbench
set(MODULE_SIM_TESTBENCH
    ${CMAKE_CURRENT_LIST_DIR}/sim/tb_${MODULE_NAME}.sv
)
# ###############################

create_module_targets(
    MODULE_NAME ${MODULE_NAME}
    MODULE_DIR ${CMAKE_CURRENT_LIST_DIR}
    TESTBENCH ${MODULE_SIM_TESTBENCH}
    SOURCES ${SOURCES}
    SIM_SOURCES ${MODULE_SIM_SOURCES}
)
