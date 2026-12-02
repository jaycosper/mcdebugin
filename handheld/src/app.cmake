# Firmware images (target build only). Each gets <name>.elf/.bin/.hex/.map in _build/target/
# and a flash-<name> target (OpenOCD over the Nucleo's ST-LINK).
#   handheld  pod link bring-up tests, then the debug command line (main.c)
#   blinky    LED/console hello world, no link hardware needed (blinky.c)
# 'flash' programs handheld.

find_program(OPENOCD openocd)

function(add_firmware NAME)
    add_executable(${NAME} ${ARGN})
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
    if(OPENOCD)
        add_custom_target(flash-${NAME}
            COMMAND ${OPENOCD} -f ${BSP_OPENOCD_CFG}
                    -c "program $<TARGET_FILE:${NAME}> verify reset exit"
            DEPENDS ${NAME}
            COMMENT "Programming ${NAME}.elf over ST-LINK"
            VERBATIM
        )
    else()
        add_custom_target(flash-${NAME}
            COMMAND ${CMAKE_COMMAND} -E echo
                    "openocd not found: install it, or copy ${NAME}.bin to the Nucleo's USB drive"
            COMMAND ${CMAKE_COMMAND} -E false
            DEPENDS ${NAME}
        )
    endif()
endfunction()

add_firmware(handheld ${PROJECT_TOP_DIR}/src/main.c)
target_link_libraries(handheld PRIVATE cli pod_bringup pod_cmd pod_client pod_msg crc32_mpeg2)

add_firmware(blinky ${PROJECT_TOP_DIR}/src/blinky.c)

add_custom_target(flash)
add_dependencies(flash flash-handheld)
