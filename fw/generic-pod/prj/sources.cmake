# Add each library's CMake file

include(${IP_DIR}/ip.cmake)

include(${MODULES_DIR}/debounce/debounce.cmake)
include(${MODULES_DIR}/uart_phy/uart_phy.cmake)
include(${MODULES_DIR}/msg_decoder/msg_decoder.cmake)
include(${MODULES_DIR}/msg_encoder/msg_encoder.cmake)
include(${MODULES_DIR}/pod_protocol/pod_protocol.cmake)
include(${MODULES_DIR}/tgt_clock/tgt_clock.cmake)
include(${MODULES_DIR}/tgt_xlat/tgt_xlat.cmake)
include(${MODULES_DIR}/tgt_power/tgt_power.cmake)
include(${MODULES_DIR}/z80_bus/z80_bus.cmake)
include(${MODULES_DIR}/pod_cmd/pod_cmd.cmake)
include(${MODULES_DIR}/pod_test/pod_test.cmake)
include(${MODULES_DIR}/pod_core/pod_core.cmake)
include(${PROJECT_TOP_DIR}/src/top.cmake)
include(${PROJECT_TOP_DIR}/src/top_pod.cmake)
include(${PROJECT_TOP_DIR}/src/quartus.cmake)
