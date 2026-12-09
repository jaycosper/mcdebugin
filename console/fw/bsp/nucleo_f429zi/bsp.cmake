# Board support: ST Nucleo-F429ZI (STM32F429ZIT6, 2 MB flash, 192 KB SRAM + 64 KB CCM)
#
#   bsp_vendor  OBJECT library: CMSIS startup + system_stm32f4xx.c (vendor code, no -Werror)
#   bsp         OBJECT library: clocks, timebase, LEDs, console, CRC unit, pod link UART, pod power,
#               keypad scan
#   BSP_LINKER_SCRIPT, BSP_OPENOCD_CFG, BSP_JLINK_DEVICE for src/app.cmake
#
# OBJECT libraries so the strong interrupt handlers always override the startup file's weak ones.

include(${SCRIPTS_DIR}/cmsis.cmake)
target_compile_definitions(cmsis_f4 INTERFACE STM32F429xx)

set(BOARD_DIR ${CMAKE_CURRENT_LIST_DIR})

add_library(bsp_vendor OBJECT
    ${CMSIS_DEVICE_F4_DIR}/Source/Templates/gcc/startup_stm32f429xx.s
    ${CMSIS_DEVICE_F4_DIR}/Source/Templates/system_stm32f4xx.c
)
target_link_libraries(bsp_vendor PUBLIC cmsis_f4)
# SystemInit sets VTOR = 0x08000000. Required for the dual-bank field update: booted from Bank 2
# through the system bootloader (BFB2 = 1), VTOR stays 0 and every interrupt resets the chip.
target_compile_definitions(bsp_vendor PRIVATE USER_VECT_TAB_ADDRESS)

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
    ${BOARD_DIR}/src/sdio_hw.c
    ${BOARD_DIR}/src/syscalls.c
)
add_library(bsp OBJECT ${BSP_SOURCES})
target_include_directories(bsp PUBLIC ${BOARD_DIR}/inc)
target_link_libraries(bsp PUBLIC cmsis_f4 pod_client display pod_power fw_bank sd_card sd_spi PRIVATE mcd_warnings)

set(BSP_LINKER_SCRIPT ${BOARD_DIR}/STM32F429ZITX_FLASH.ld)
set(BSP_OPENOCD_CFG board/st_nucleo_f4.cfg)  # ST-LINK firmware on the on-board probe
set(BSP_JLINK_DEVICE STM32F429ZI)            # J-Link OB firmware on the on-board probe
