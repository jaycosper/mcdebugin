# Add each module's CMake file. A module is not built, tested, formatted or linted until it is
# listed here. Order does not matter (dependencies are resolved by target name).

include(${MODULES_DIR}/crc32_mpeg2/crc32_mpeg2.cmake)
include(${MODULES_DIR}/pod_msg/pod_msg.cmake)
include(${MODULES_DIR}/pod_client/pod_client.cmake)
include(${MODULES_DIR}/pod_cmd/pod_cmd.cmake)
include(${MODULES_DIR}/pod_bringup/pod_bringup.cmake)
include(${MODULES_DIR}/pod_power/pod_power.cmake)
include(${MODULES_DIR}/cli/cli.cmake)
include(${MODULES_DIR}/display/display.cmake)
include(${MODULES_DIR}/ui_status/ui_status.cmake)
include(${MODULES_DIR}/st7796/st7796.cmake)
include(${MODULES_DIR}/ui_screens/ui_screens.cmake)
include(${MODULES_DIR}/fw_pkg/fw_pkg.cmake)
include(${MODULES_DIR}/pod_fwup/pod_fwup.cmake)
include(${MODULES_DIR}/fw_bank/fw_bank.cmake)
include(${MODULES_DIR}/fw_update/fw_update.cmake)
