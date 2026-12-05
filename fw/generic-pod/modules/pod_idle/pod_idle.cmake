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
# # sim-only sources: tgt_clock drives the testbench
set(MODULE_SIM_SOURCES
    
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
set(MODULE_SIM_TESTBENCH  # covered end to end by tb_pod_core
)
# ###############################

create_module_targets(
    MODULE_NAME ${MODULE_NAME}
    MODULE_DIR ${CMAKE_CURRENT_LIST_DIR}
    TESTBENCH ${MODULE_SIM_TESTBENCH}
    SOURCES ${SOURCES}
    SIM_SOURCES ${MODULE_SIM_SOURCES}
)
