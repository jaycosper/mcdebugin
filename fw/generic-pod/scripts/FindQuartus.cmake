include(FindPackageHandleStandardArgs)

# Quartus can be a native install or run from a container image.
#   QUARTUS_MODE = AUTO      : native if found, otherwise container (if the engine and image exist)
#                  NATIVE    : native install only
#                  CONTAINER : container only
# Sets QUARTUS_SH_EXECUTABLE, QUARTUS_PGM_EXECUTABLE, QUARTUS_PFG_EXECUTABLE as command lists
# usable directly in add_custom_command/add_custom_target COMMAND, plus QUARTUS_FLAVOR.
set(QUARTUS_MODE "AUTO" CACHE STRING "Quartus install to use: AUTO, NATIVE, or CONTAINER")
set_property(CACHE QUARTUS_MODE PROPERTY STRINGS AUTO NATIVE CONTAINER)
set(QUARTUS_IMAGE "chriz2600/quartus-lite:23.1.1" CACHE STRING "Quartus container image")
set(CONTAINER_ENGINE "docker" CACHE STRING "Container engine for Quartus (docker or podman)")
set(QUARTUS_LICENSE "$ENV{QUARTUS_LICENSE}" CACHE STRING
    "Container mode: license file or port@server (default: LM_LICENSE_FILE at build time)")
string(TOUPPER "${QUARTUS_MODE}" _quartus_mode)

set(QUARTUS_SH_EXECUTABLE "")
set(QUARTUS_PGM_EXECUTABLE "")
set(QUARTUS_PFG_EXECUTABLE "")
set(QUARTUS_FLAVOR "")

if(_quartus_mode STREQUAL "AUTO" OR _quartus_mode STREQUAL "NATIVE")
    set(QUARTUS_HINTS
        /opt/altera/*/quartus/bin
        /opt/intelFPGA/*/quartus/bin
        $ENV{QUARTUS_ROOTDIR}/../quartus/bin
    )
    find_program(QUARTUS_NATIVE_SH NAMES quartus_sh PATHS ${QUARTUS_HINTS})
    find_program(QUARTUS_NATIVE_PGM NAMES quartus_pgm PATHS ${QUARTUS_HINTS})
    find_program(QUARTUS_NATIVE_PFG NAMES quartus_pfg PATHS ${QUARTUS_HINTS})
    mark_as_advanced(QUARTUS_NATIVE_SH QUARTUS_NATIVE_PGM QUARTUS_NATIVE_PFG)
    if(QUARTUS_NATIVE_SH)
        set(QUARTUS_SH_EXECUTABLE ${QUARTUS_NATIVE_SH})
        set(QUARTUS_PGM_EXECUTABLE ${QUARTUS_NATIVE_PGM})
        set(QUARTUS_PFG_EXECUTABLE ${QUARTUS_NATIVE_PFG})
        set(QUARTUS_FLAVOR "native (${QUARTUS_NATIVE_SH})")
    endif()
endif()

if(NOT QUARTUS_SH_EXECUTABLE AND (_quartus_mode STREQUAL "AUTO" OR _quartus_mode STREQUAL "CONTAINER"))
    find_program(QUARTUS_CONTAINER_ENGINE_EXECUTABLE NAMES ${CONTAINER_ENGINE})
    mark_as_advanced(QUARTUS_CONTAINER_ENGINE_EXECUTABLE)
    if(QUARTUS_CONTAINER_ENGINE_EXECUTABLE)
        # Only use an image that is already present; a multi-GB pull should be deliberate
        execute_process(
            COMMAND ${QUARTUS_CONTAINER_ENGINE_EXECUTABLE} image inspect ${QUARTUS_IMAGE}
            RESULT_VARIABLE _quartus_image_rc
            OUTPUT_QUIET ERROR_QUIET
        )
        if(_quartus_image_rc EQUAL 0)
            set(_quartus_wrapper
                ${CMAKE_CURRENT_LIST_DIR}/quartus-container.sh
                --engine ${QUARTUS_CONTAINER_ENGINE_EXECUTABLE}
                --image ${QUARTUS_IMAGE}
                --mount ${PROJECT_TOP_DIR}
            )
            if(QUARTUS_LICENSE)
                list(APPEND _quartus_wrapper --license ${QUARTUS_LICENSE})
            endif()
            list(APPEND _quartus_wrapper --)
            set(QUARTUS_SH_EXECUTABLE ${_quartus_wrapper} quartus_sh)
            set(QUARTUS_PGM_EXECUTABLE ${_quartus_wrapper} quartus_pgm)
            set(QUARTUS_PFG_EXECUTABLE ${_quartus_wrapper} quartus_pfg)
            set(QUARTUS_FLAVOR "container (${CONTAINER_ENGINE} ${QUARTUS_IMAGE})")
        elseif(_quartus_mode STREQUAL "CONTAINER")
            message(WARNING "Quartus image '${QUARTUS_IMAGE}' not found; run: ${CONTAINER_ENGINE} pull ${QUARTUS_IMAGE}")
        endif()
    elseif(_quartus_mode STREQUAL "CONTAINER")
        message(WARNING "Container engine '${CONTAINER_ENGINE}' not found")
    endif()
endif()

find_package_handle_standard_args(Quartus
    REQUIRED_VARS QUARTUS_FLAVOR QUARTUS_SH_EXECUTABLE
    HANDLE_COMPONENTS
)
