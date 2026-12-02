# Host-only test support libraries
#   mcd_test  minimal assertion harness (test/support/mcd_test.h), linked into every unit test
#   fake_pod  pod link model behind a pod_transport_t (test/support/fake_pod.h)

add_library(mcd_test STATIC ${TEST_DIR}/support/mcd_test.c)
target_include_directories(mcd_test PUBLIC ${TEST_DIR}/support)
target_link_libraries(mcd_test PRIVATE mcd_warnings)

add_library(fake_pod STATIC ${TEST_DIR}/support/fake_pod.c)
target_include_directories(fake_pod PUBLIC ${TEST_DIR}/support)
target_link_libraries(fake_pod PUBLIC pod_client crc32_mpeg2 PRIVATE mcd_warnings)
