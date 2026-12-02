# Firmware image (target build only): links the modules, BSP and vendor startup.
#   handheld.elf / .bin / .hex in _build/target/
#   flash      program over the ST-LINK with OpenOCD

set(APP_NAME handheld)

add_executable(${APP_NAME} ${PROJECT_TOP_DIR}/src/main.c)
set_target_properties(${APP_NAME} PROPERTIES SUFFIX .elf)
target_link_libraries(${APP_NAME} PRIVATE
    bsp bsp_vendor pod_bringup pod_client pod_link crc32_mpeg2 mcd_version mcd_warnings)
target_link_options(${APP_NAME} PRIVATE
    -T${BSP_LINKER_SCRIPT}
    -Wl,-Map=$<TARGET_FILE_DIR:${APP_NAME}>/${APP_NAME}.map
)
set_target_properties(${APP_NAME} PROPERTIES LINK_DEPENDS ${BSP_LINKER_SCRIPT})

add_custom_command(TARGET ${APP_NAME} POST_BUILD
    COMMAND ${CMAKE_OBJCOPY} -O binary $<TARGET_FILE:${APP_NAME}> ${APP_NAME}.bin
    COMMAND ${CMAKE_OBJCOPY} -O ihex $<TARGET_FILE:${APP_NAME}> ${APP_NAME}.hex
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:${APP_NAME}>
    WORKING_DIRECTORY $<TARGET_FILE_DIR:${APP_NAME}>
    VERBATIM
)

find_program(OPENOCD openocd)
if(OPENOCD)
    add_custom_target(flash
        COMMAND ${OPENOCD} -f ${BSP_OPENOCD_CFG}
                -c "program $<TARGET_FILE:${APP_NAME}> verify reset exit"
        DEPENDS ${APP_NAME}
        COMMENT "Programming ${APP_NAME}.elf over ST-LINK"
        VERBATIM
    )
else()
    add_custom_target(flash
        COMMAND ${CMAKE_COMMAND} -E echo "openocd not found: install it, or copy handheld.bin to the Nucleo's USB drive"
        COMMAND ${CMAKE_COMMAND} -E false
    )
endif()
