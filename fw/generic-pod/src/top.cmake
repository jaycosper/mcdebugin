# ###############################
# #### User Defined Section #####
# ###############################
# module name
set(MODULE_NAME top)
# # module source files
set(SOURCES
    ${INCLUDE_DIR}/protocol_pkg.sv
    ${CMAKE_CURRENT_LIST_DIR}/${MODULE_NAME}.sv
)
# # sim/lint-only sources: all submodules + vendor IP stand-ins (behavioral models, PLL black box)
set(MODULE_SIM_SOURCES
    ${MODULES_DIR}/debounce/src/debounce.sv
    ${MODULES_DIR}/pod_protocol/src/pod_protocol.sv
    ${MODULES_DIR}/lvds_rxtx/src/lvds_rxtx.sv
    ${MODULES_DIR}/v8b10b/src/encoder_8b10b.v
    ${MODULES_DIR}/v8b10b/src/decoder_8b10b.v
    ${MODULES_DIR}/stream_decoder/src/stream_decoder.sv
    ${MODULES_DIR}/stream_encoder/src/stream_encoder.sv
    ${MODULES_DIR}/msg_decoder/src/msg_decoder.sv
    ${MODULES_DIR}/msg_encoder/src/msg_encoder.sv
    ${PROJECT_TOP_DIR}/sim/models/sim_softlvds.sv
    ${PROJECT_TOP_DIR}/sim/models/sim_dcfifo_mixed.sv
    ${PROJECT_TOP_DIR}/ip/main_pll/main_pll_bb.v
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

# Quartus is only needed for synthesis/programming; sim and lint targets work without it.
find_package(Quartus)
if(Quartus_FOUND)
    include(${PROJECT_TOP_DIR}/scripts/quartus-flow.cmake)

    add_quartus_custom_flow(
        PROJECT      ${MODULE_NAME}
        TCL_SCRIPT   ${PROJECT_TOP_DIR}/prj/top.tcl
        SOURCES      ${GLOBAL_SOURCES}
        DEPENDS      ${PROJECT_DIR}/${MODULE_NAME}.sdc ${GLOBAL_IP}
        #PFG_CONFIG   flash_config.pfg          # ← add this line if you want POF
    )
else()
    message(WARNING "Quartus not found: synthesis/programming targets (compile, program) are unavailable")
endif()
