# Firmware images (target build only). Each gets <name>.elf/.bin/.hex/.map in _build/target/
# and a flash-<name> target that programs it through the Nucleo's on-board probe:
#   MCD_PROBE=jlink   (default) probe running SEGGER J-Link OB firmware, JLinkExe
#   MCD_PROBE=stlink  probe running ST-LINK firmware, OpenOCD
# MCD_JLINK_SERIAL selects one J-Link when several are connected.
#   console  pod link bring-up tests, then the debug command line (main.c)
#   blinky    LED/console hello world, no link hardware needed (blinky.c)
# 'flash' programs console.

set(MCD_PROBE jlink CACHE STRING "Debug probe for flash targets: jlink or stlink")
set_property(CACHE MCD_PROBE PROPERTY STRINGS jlink stlink)
set(MCD_JLINK_SERIAL "" CACHE STRING "J-Link serial number (empty: the only one connected)")
set(MCD_JLINK_SPEED 4000 CACHE STRING "J-Link SWD speed in kHz")
if(NOT MCD_PROBE MATCHES "^(jlink|stlink)$")
    message(FATAL_ERROR "MCD_PROBE must be jlink or stlink, not '${MCD_PROBE}'")
endif()

find_program(OPENOCD openocd)
find_program(JLINKEXE JLinkExe PATHS /opt/SEGGER/JLink)

# flash-<name> through J-Link: reset, halt, program the .hex, reset and run.
function(add_flash_jlink NAME)
    set(script ${CMAKE_CURRENT_BINARY_DIR}/flash-${NAME}.jlink)
    file(GENERATE OUTPUT ${script} CONTENT
        "r\nh\nloadfile $<TARGET_FILE_DIR:${NAME}>/${NAME}.hex\nr\ng\nexit\n")
    set(select "")
    if(MCD_JLINK_SERIAL)
        set(select -SelectEmuBySN ${MCD_JLINK_SERIAL})
    endif()
    add_custom_target(flash-${NAME}
        COMMAND ${JLINKEXE} -NoGui 1 -ExitOnError 1 ${select} -device ${BSP_JLINK_DEVICE}
                -if SWD -speed ${MCD_JLINK_SPEED} -autoconnect 1 -CommandFile ${script}
        DEPENDS ${NAME}
        COMMENT "Programming ${NAME}.hex over J-Link"
        VERBATIM
    )
endfunction()

function(add_flash_openocd NAME)
    add_custom_target(flash-${NAME}
        COMMAND ${OPENOCD} -f ${BSP_OPENOCD_CFG}
                -c "program $<TARGET_FILE:${NAME}> verify reset exit"
        DEPENDS ${NAME}
        COMMENT "Programming ${NAME}.elf over ST-LINK"
        VERBATIM
    )
endfunction()

function(add_flash_missing NAME TOOL)
    add_custom_target(flash-${NAME}
        COMMAND ${CMAKE_COMMAND} -E echo
                "${TOOL} not found: install it, or copy ${NAME}.bin to the Nucleo's USB drive"
        COMMAND ${CMAKE_COMMAND} -E false
        DEPENDS ${NAME}
    )
endfunction()

function(add_firmware NAME)
    add_executable(${NAME} ${ARGN})
    if(COMMAND bsp_add_firmware)  # the board sets the image up itself (RP2350: Pico SDK)
        bsp_add_firmware(${NAME} ${ARGN})
        return()
    endif()
    set_target_properties(${NAME} PROPERTIES SUFFIX .elf LINK_DEPENDS ${BSP_LINKER_SCRIPT})
    target_link_libraries(${NAME} PRIVATE bsp bsp_vendor mcd_version mcd_warnings)
    target_link_options(${NAME} PRIVATE
        -T${BSP_LINKER_SCRIPT}
        -Wl,-Map=$<TARGET_FILE_DIR:${NAME}>/${NAME}.map
    )
    add_custom_command(TARGET ${NAME} POST_BUILD
        COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${NAME}> ${NAME}.bin
        COMMAND ${CMAKE_OBJCOPY} -O ihex $<TARGET_FILE:${NAME}> ${NAME}.hex
        COMMAND ${CMAKE_SIZE} $<TARGET_FILE:${NAME}>
        WORKING_DIRECTORY $<TARGET_FILE_DIR:${NAME}>
        VERBATIM
    )
    if(MCD_PROBE STREQUAL "jlink")
        if(JLINKEXE)
            add_flash_jlink(${NAME})
        else()
            add_flash_missing(${NAME} "JLinkExe (SEGGER J-Link software)")
        endif()
    elseif(OPENOCD)
        add_flash_openocd(${NAME})
    else()
        add_flash_missing(${NAME} openocd)
    endif()
endfunction()

# Display panel (console/docs/display.md): src/screen_<MCD_DISPLAY>.c, plus the driver module it uses.
#   st7796   3.5" 480 x 320 ST7796S TFT on the SPI display bus (default)
#   none     no panel: draws into RAM only
set(MCD_DISPLAY st7796 CACHE STRING "Display panel: st7796 or none")
set_property(CACHE MCD_DISPLAY PROPERTY STRINGS st7796 none)
set(MCD_DISPLAY_LIBS_st7796 st7796)
set(MCD_DISPLAY_LIBS_none )
if(NOT EXISTS ${PROJECT_TOP_DIR}/src/screen_${MCD_DISPLAY}.c)
    message(FATAL_ERROR "MCD_DISPLAY=${MCD_DISPLAY}: no src/screen_${MCD_DISPLAY}.c")
endif()
message(STATUS "Display: ${MCD_DISPLAY}")

# Pod power mode at boot (console/docs/hw-spec.md §1.8): on (bench: no CC wiring) or auto (USB-C pod
# detect on CC). "power on|off|auto" changes it at run time.
set(MCD_POD_POWER on CACHE STRING "Pod power mode at boot: on or auto")
set_property(CACHE MCD_POD_POWER PROPERTY STRINGS on auto)
if(NOT MCD_POD_POWER MATCHES "^(on|auto)$")
    message(FATAL_ERROR "MCD_POD_POWER=${MCD_POD_POWER}: use on or auto")
endif()
message(STATUS "Pod power at boot: ${MCD_POD_POWER}")

# The console image also carries the fake pod (test/support/fake_pod.c) for "pod fake".
add_firmware(console ${PROJECT_TOP_DIR}/src/main.c ${PROJECT_TOP_DIR}/src/demo_pod.c
             ${PROJECT_TOP_DIR}/src/screen_${MCD_DISPLAY}.c ${TEST_DIR}/support/fake_pod.c)
target_include_directories(console PRIVATE ${PROJECT_TOP_DIR}/src ${TEST_DIR}/support)
# microSD bus: sdio (the console: 4-bit SD bus) or spi (bench only: SPI-only microSD modules on
# SPI2, console/docs/hw-spec.md §3.3).
set(MCD_SD_BUS sdio CACHE STRING "microSD bus: sdio or spi (bench)")
if(BSP_SD_SPI_ONLY)  # no SDIO peripheral on this board
    set(MCD_SD_BUS spi CACHE STRING "microSD bus: sdio or spi (bench)" FORCE)
endif()
set_property(CACHE MCD_SD_BUS PROPERTY STRINGS sdio spi)
if(NOT MCD_SD_BUS MATCHES "^(sdio|spi)$")
    message(FATAL_ERROR "MCD_SD_BUS=${MCD_SD_BUS}: use sdio or spi")
endif()
message(STATUS "microSD bus: ${MCD_SD_BUS}")
if(MCD_SD_BUS STREQUAL "spi")
    target_compile_definitions(console PRIVATE MCD_SD_SPI=1)
endif()

# Bench test of the update rollback only: an image that never confirms its first boot (hangs
# without kicking the watchdog). Never ship a package built with this.
option(MCD_TEST_NO_CONFIRM "bench: trial boot hangs instead of confirming (rollback test)" OFF)
if(MCD_TEST_NO_CONFIRM)
    message(WARNING "MCD_TEST_NO_CONFIRM: this image never confirms an update (rollback test)")
    target_compile_definitions(console PRIVATE MCD_TEST_NO_CONFIRM=1)
endif()

string(TOUPPER ${MCD_POD_POWER} MCD_POD_POWER_UPPER)
target_compile_definitions(console PRIVATE MCD_POD_POWER_BOOT=POD_POWER_MODE_${MCD_POD_POWER_UPPER})
target_link_libraries(console PRIVATE cli pod_bringup pod_cmd pod_client pod_msg crc32_mpeg2
                      fat_ro fw_update keypad pod_fwup pod_power ui_screens ui_status display ${MCD_DISPLAY_LIBS_${MCD_DISPLAY}})

add_firmware(blinky ${PROJECT_TOP_DIR}/src/blinky.c)

add_custom_target(flash)
add_dependencies(flash flash-console)
