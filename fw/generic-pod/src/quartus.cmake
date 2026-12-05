# Quartus project for the selected board (BOARD, cached; make compile BOARD=pod):
#   devkit - EK-10M08E144 dev kit, top level top.sv, prj/top.sdc (default)
#   pod    - pod board (10M08SAM153), top level top_pod.sv, prj/top_pod.sdc, prj/pins_pod_m153.tcl
# Both build as the Quartus project "top" (output_files/top.sof); prj/top.tcl picks the device,
# top-level entity, pins and SDC. Included last, so GLOBAL_SOURCES holds every module.
set(BOARD devkit CACHE STRING "Target board: devkit or pod")
set_property(CACHE BOARD PROPERTY STRINGS devkit pod)
if(BOARD STREQUAL "devkit")
    set(BOARD_SDC ${PROJECT_DIR}/top.sdc)
    set(BOARD_DEPENDS )  # pins are in top.tcl
elseif(BOARD STREQUAL "pod")
    set(BOARD_SDC ${PROJECT_DIR}/top_pod.sdc)
    set(BOARD_DEPENDS ${PROJECT_DIR}/pins_pod_m153.tcl)
    # the ADC core only for the pod (its .qip/.sdc would only produce warnings on the dev kit)
    list(APPEND GLOBAL_IP ${TGT_ADC_QIP})
else()
    message(FATAL_ERROR "BOARD must be devkit or pod, not '${BOARD}'")
endif()
message(STATUS "Quartus board: ${BOARD}")

# Quartus is only needed for synthesis/programming; sim and lint targets work without it.
find_package(Quartus)
if(Quartus_FOUND)
    include(${PROJECT_TOP_DIR}/scripts/quartus-flow.cmake)

    add_quartus_custom_flow(
        PROJECT      top
        TCL_SCRIPT   ${PROJECT_TOP_DIR}/prj/top.tcl
        TCL_ARGS     --board ${BOARD}
        TCL_DEPENDS  ${BOARD_DEPENDS}
        SOURCES      ${GLOBAL_SOURCES}
        DEPENDS      ${BOARD_SDC} ${GLOBAL_IP}
        #PFG_CONFIG   flash_config.pfg          # ← add this line if you want POF
    )
else()
    message(WARNING "Quartus not found: synthesis/programming targets (compile, program) are unavailable")
endif()
