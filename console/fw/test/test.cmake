# Host-only test support libraries
#   mcd_test  minimal assertion harness (test/support/mcd_test.h), linked into every unit test
#   fake_pod  pod link model behind a pod_transport_t (test/support/fake_pod.h)

add_library(mcd_test STATIC ${TEST_DIR}/support/mcd_test.c)
target_include_directories(mcd_test PUBLIC ${TEST_DIR}/support)
target_link_libraries(mcd_test PRIVATE mcd_warnings)

add_library(fake_pod STATIC ${TEST_DIR}/support/fake_pod.c)
target_include_directories(fake_pod PUBLIC ${TEST_DIR}/support)
target_link_libraries(fake_pod PUBLIC pod_client crc32_mpeg2 PRIVATE mcd_warnings)

# Host simulator: the command line against the demo fake pod ("make sim", src/pod_sim.c)
add_executable(pod_sim ${PROJECT_TOP_DIR}/src/pod_sim.c ${PROJECT_TOP_DIR}/src/demo_pod.c)
target_include_directories(pod_sim PRIVATE ${PROJECT_TOP_DIR}/src)
target_link_libraries(pod_sim PRIVATE cli keypad ui_screens ui_status display fake_pod crc32_mpeg2 fw_update
                      mcd_version mcd_warnings)
add_dependencies(unit-tests pod_sim)  # built (and so compile-checked) with the tests
