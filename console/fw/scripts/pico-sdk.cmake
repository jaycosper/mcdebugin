# Raspberry Pi Pico SDK for the RP2350 boards (bsp/weact_rp2350b). Included by CMakeLists.txt
# BEFORE project(): the SDK supplies the toolchain (arm-none-eabi-gcc, Cortex-M33).
#
# The SDK is cloned once into console/fw/.deps/pico_sdk-src (git-ignored, like CMSIS), with the
# TinyUSB submodule for the USB console. Offline: set PICO_SDK_PATH (cache or environment) to an
# existing checkout that has lib/tinyusb. picotool (UF2 output, 'make flash') is fetched and built
# by the SDK on the first build if it is not installed; it needs libusb-1.0-dev.

set(MCD_PICO_SDK_TAG 2.3.1)

if(NOT PICO_SDK_PATH AND DEFINED ENV{PICO_SDK_PATH})
    set(PICO_SDK_PATH $ENV{PICO_SDK_PATH})
endif()
if(NOT PICO_SDK_PATH)
    set(PICO_SDK_PATH ${CMAKE_CURRENT_LIST_DIR}/../.deps/pico_sdk-src)
    if(NOT EXISTS ${PICO_SDK_PATH}/pico_sdk_init.cmake)
        message(STATUS "Fetching the Pico SDK ${MCD_PICO_SDK_TAG} into ${PICO_SDK_PATH}")
        execute_process(
            COMMAND git clone --quiet --depth 1 --branch ${MCD_PICO_SDK_TAG}
                    https://github.com/raspberrypi/pico-sdk.git ${PICO_SDK_PATH}
            RESULT_VARIABLE clone_result)
        if(NOT clone_result EQUAL 0)
            message(FATAL_ERROR "Could not clone the Pico SDK (set PICO_SDK_PATH for offline use)")
        endif()
        execute_process(
            COMMAND git -C ${PICO_SDK_PATH} submodule update --quiet --init --depth 1 lib/tinyusb
            RESULT_VARIABLE sub_result)
        if(NOT sub_result EQUAL 0)
            message(FATAL_ERROR "Could not fetch the Pico SDK's TinyUSB submodule")
        endif()
    endif()
endif()
get_filename_component(PICO_SDK_PATH ${PICO_SDK_PATH} ABSOLUTE)
set(PICO_SDK_PATH ${PICO_SDK_PATH} CACHE PATH "Raspberry Pi Pico SDK" FORCE)

set(PICO_PLATFORM rp2350-arm-s CACHE STRING "Pico SDK platform")
set(PICO_BOARD weact_studio_rp2350b_core CACHE STRING "Pico SDK board header")

include(${PICO_SDK_PATH}/pico_sdk_init.cmake)
