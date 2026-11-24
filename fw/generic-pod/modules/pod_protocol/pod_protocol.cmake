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
# # sim/lint-only sources: submodules + behavioral models of the vendor IP (Verilator can't run the Quartus IP)
set(MODULE_SIM_SOURCES
    ${MODULES_DIR}/lvds_rxtx/src/lvds_rxtx.sv
    ${MODULES_DIR}/v8b10b/src/encoder_8b10b.v
    ${MODULES_DIR}/v8b10b/src/decoder_8b10b.v
    ${MODULES_DIR}/stream_decoder/src/stream_decoder.sv
    ${MODULES_DIR}/stream_encoder/src/stream_encoder.sv
    ${MODULES_DIR}/msg_decoder/src/msg_decoder.sv
    ${MODULES_DIR}/msg_encoder/src/msg_encoder.sv
    ${PROJECT_TOP_DIR}/sim/models/sim_softlvds.sv
    ${PROJECT_TOP_DIR}/sim/models/sim_dcfifo_mixed.sv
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
