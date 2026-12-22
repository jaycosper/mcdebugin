cmake_minimum_required(VERSION 3.22)

# Two build trees from this one file (the Makefile drives both):
#   _build/host    native compiler, unit tests (MCD_PLATFORM=host)
#   _build/target  arm-none-eabi via scripts/toolchain-arm-none-eabi.cmake (MCD_PLATFORM from
#                  the toolchain file: nucleo_f429zi): firmware image
#   _build/weact_rp2350b  MCD_PLATFORM=weact_rp2350b: the Pico SDK supplies the toolchain
#                  (scripts/pico-sdk.cmake, set up before project())
# Console firmware version (fw update packages, pod/docs/fw-update.md §4): raise it for a release.
if(MCD_PLATFORM MATCHES "rp2350")
    include(${CMAKE_CURRENT_LIST_DIR}/scripts/pico-sdk.cmake)
endif()
project(mcdebugin_console VERSION 0.1.1 LANGUAGES C)
if(COMMAND pico_sdk_init)
    enable_language(CXX)  # the SDK's build needs it (pioasm, picotool are host tools)
    enable_language(ASM)
    pico_sdk_init()
endif()

set(PROJECT_TOP_DIR ${CMAKE_CURRENT_LIST_DIR})
set(MODULES_DIR ${PROJECT_TOP_DIR}/modules)
set(PROJECT_DIR ${PROJECT_TOP_DIR}/prj)
set(SCRIPTS_DIR ${PROJECT_TOP_DIR}/scripts)
set(BSP_DIR ${PROJECT_TOP_DIR}/bsp)
set(TEST_DIR ${PROJECT_TOP_DIR}/test)

if(NOT MCD_PLATFORM)
    set(MCD_PLATFORM host)
endif()
set(MCD_PLATFORM ${MCD_PLATFORM} CACHE STRING "host or a board directory under bsp/")
message(STATUS "Platform: ${MCD_PLATFORM}")

if(MCD_PLATFORM STREQUAL "host")
    set(MCD_BUILD_TESTS ON)
    enable_testing()
else()
    set(MCD_BUILD_TESTS OFF)
    enable_language(ASM)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
if(COMMAND pico_sdk_init)
    set(CMAKE_C_EXTENSIONS ON)  # the Pico SDK uses GNU C (asm); -Wpedantic still flags our code
else()
    set(CMAKE_C_EXTENSIONS OFF)
endif()
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(${SCRIPTS_DIR}/compiler-options.cmake)
include(${SCRIPTS_DIR}/tools.cmake)
include(${SCRIPTS_DIR}/generic-module.cmake)
include(${SCRIPTS_DIR}/version.cmake)

# Aggregate targets, filled from the module list below
add_custom_target(format)
add_custom_target(format-check)
add_custom_target(lint)
add_custom_target(unit-tests)

# Protocol constants shared with the pod (owned by the FPGA side; include, don't edit)
set(SHARED_DIR ${PROJECT_TOP_DIR}/../../protocol)
add_library(pod_defs INTERFACE)
target_include_directories(pod_defs INTERFACE ${SHARED_DIR})

# Modules (platform independent)
include(${PROJECT_DIR}/sources.cmake)

if(MCD_BUILD_TESTS)
    include(${TEST_DIR}/test.cmake)
else()
    include(${BSP_DIR}/${MCD_PLATFORM}/bsp.cmake)
    include(${PROJECT_TOP_DIR}/src/app.cmake)
endif()

# Non-module code is formatted from every build tree, so 'make format' covers the BSP and app too
if(CLANG_FORMAT)
    file(GLOB_RECURSE OTHER_FORMAT_FILES
        ${BSP_DIR}/*.c ${BSP_DIR}/*.h ${PROJECT_TOP_DIR}/src/*.c ${PROJECT_TOP_DIR}/src/*.h
        ${TEST_DIR}/support/*.c ${TEST_DIR}/support/*.h)
    add_custom_target(format-other
        COMMAND ${CLANG_FORMAT} -i --style=file ${OTHER_FORMAT_FILES} VERBATIM)
    add_custom_target(format-check-other
        COMMAND ${CLANG_FORMAT} --dry-run --Werror --style=file ${OTHER_FORMAT_FILES} VERBATIM)
    add_dependencies(format format-other)
    add_dependencies(format-check format-check-other)
endif()

get_property(GLOBAL_MODULES GLOBAL PROPERTY MCD_MODULES)
foreach(MODULE ${GLOBAL_MODULES})
    add_dependencies(format format-${MODULE})
    add_dependencies(format-check format-check-${MODULE})
    add_dependencies(lint lint-${MODULE})
    if(MCD_BUILD_TESTS)
        add_dependencies(unit-tests test_${MODULE})
    endif()
endforeach()
