# Board support: WeAct Studio RP2350B core board (RP2350B, Cortex-M33 at 150 MHz, 520 KB SRAM,
# 16 MB QSPI flash), bench port of the console firmware. Pins: inc/bsp_pins.h and
# console/docs/hw-spec.md §5.
#
#   bsp  INTERFACE library: the board sources compile into each firmware image, with the Pico SDK
#        libraries (the SDK's way: its code is built per executable). Project warnings are set on
#        the board sources only, so the SDK's own sources build with its flags.
#   bsp_add_firmware()  called by src/app.cmake's add_firmware(): links the SDK, enables the USB
#        and UART console, writes <name>.uf2/.bin/.hex/.map and adds flash-<name> (an installed
#        picotool; otherwise copy the .uf2 to the board in BOOTSEL mode).
#
# Not on this board yet: console self-update (flash_bank_hw.c refuses; the pod update works) and
# the hardware CRC (crc_hw.c is the software CRC).

set(BOARD_DIR ${CMAKE_CURRENT_LIST_DIR})

set(BSP_SOURCES
    ${BOARD_DIR}/src/board.c
    ${BOARD_DIR}/src/console.c
    ${BOARD_DIR}/src/crc_hw.c
    ${BOARD_DIR}/src/flash_bank_hw.c
    ${BOARD_DIR}/src/keypad_hw.c
    ${BOARD_DIR}/src/lcd_spi.c
    ${BOARD_DIR}/src/pod_power_hw.c
    ${BOARD_DIR}/src/pod_uart.c
    ${BOARD_DIR}/src/sd_spi_hw.c
)
get_target_property(MCD_WARNING_OPTIONS mcd_warnings INTERFACE_COMPILE_OPTIONS)
set_source_files_properties(${BSP_SOURCES} PROPERTIES COMPILE_OPTIONS "${MCD_WARNING_OPTIONS}")

add_library(bsp INTERFACE)
target_sources(bsp INTERFACE ${BSP_SOURCES})
target_include_directories(bsp INTERFACE ${BOARD_DIR}/inc)
target_link_libraries(bsp INTERFACE
    pico_stdlib hardware_pio hardware_dma hardware_spi hardware_adc hardware_watchdog
    pod_client display pod_power fw_bank sd_spi crc32_mpeg2)
pico_generate_pio_header(bsp ${BOARD_DIR}/src/pod_link.pio)

set(BSP_SD_SPI_ONLY ON)  # no SDIO peripheral: microSD in SPI mode (src/app.cmake)

find_program(PICOTOOL picotool)

function(bsp_add_firmware NAME)
    # project warnings on the application's own sources (not on the SDK sources that join them)
    set_source_files_properties(${ARGN} PROPERTIES COMPILE_OPTIONS "${MCD_WARNING_OPTIONS}")
    set_target_properties(${NAME} PROPERTIES SUFFIX .elf)
    target_link_libraries(${NAME} PRIVATE bsp mcd_version)
    pico_enable_stdio_usb(${NAME} 1)
    pico_enable_stdio_uart(${NAME} 1)
    # Wait (at most 2 s) at start-up for a terminal to open the USB serial port, so the banner and
    # the boot-time tests are not printed before anyone listens. Without USB the start is 2 s later.
    target_compile_definitions(${NAME} PRIVATE PICO_STDIO_USB_CONNECT_WAIT_TIMEOUT_MS=2000)
    pico_add_extra_outputs(${NAME})  # .uf2 .bin .hex .dis .map
    target_link_options(${NAME} PRIVATE -Wl,--print-memory-usage)
    # flash-<name>: an installed picotool (with USB; the one the SDK builds for UF2 output has none)
    # loads the UF2 and reboots a running image into BOOTSEL through its USB interface (-f); a
    # blank board needs BOOT held while plugging in. Without picotool: hold BOOT, plug in, copy
    # <name>.uf2 to the RP2350 drive.
    if(PICOTOOL)
        add_custom_target(flash-${NAME}
            COMMAND ${PICOTOOL} load -f -x $<TARGET_FILE_DIR:${NAME}>/${NAME}.uf2
            DEPENDS ${NAME}
            COMMENT "Loading ${NAME}.uf2 with picotool"
            VERBATIM)
    else()
        add_custom_target(flash-${NAME}
            COMMAND ${CMAKE_COMMAND} -E echo
                    "picotool not installed: hold BOOT, plug in the USB-C, copy $<TARGET_FILE_DIR:${NAME}>/${NAME}.uf2 to the RP2350 drive"
            COMMAND ${CMAKE_COMMAND} -E false
            DEPENDS ${NAME}
            VERBATIM)
    endif()
endfunction()
