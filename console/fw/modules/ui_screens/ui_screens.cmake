# ###############################
# #### User Defined Section #####
# ###############################
# module name
get_filename_component(MODULE_NAME ${CMAKE_CURRENT_LIST_FILE} NAME_WE)
# # module source files
set(SOURCES
    ${CMAKE_CURRENT_LIST_DIR}/src/${MODULE_NAME}.c
    ${CMAKE_CURRENT_LIST_DIR}/src/ui_logo.c
)
# # other modules this one uses (linked PUBLIC)
set(MODULE_DEPENDS ui_status display pod_cmd)
# # unit tests (host build only)
set(MODULE_TESTS
    ${CMAKE_CURRENT_LIST_DIR}/test/test_${MODULE_NAME}.c
)
# # extra libraries for the unit tests (mcd_test is always linked)
set(MODULE_TEST_DEPENDS fake_pod crc32_mpeg2)
# ###############################

create_module_targets(
    MODULE_NAME ${MODULE_NAME}
    MODULE_DIR ${CMAKE_CURRENT_LIST_DIR}
    SOURCES ${SOURCES}
    DEPENDS ${MODULE_DEPENDS}
    TESTS ${MODULE_TESTS}
    TEST_DEPENDS ${MODULE_TEST_DEPENDS}
)
