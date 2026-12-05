#include "crc32_mpeg2.h"
#include "fake_pod.h"
#include "mcd_test.h"
#include "pod_bringup.h"

static fake_pod_t pod;
static pod_client_t client;
static pod_cmd_t cmd;

static void setup(void) {
    fake_pod_init(&pod);
    pod_client_config_t cfg = {.timeout_us = 2000, .max_attempts = 3};
    pod_client_init(&client, &pod.transport, crc32_mpeg2_words, &cfg);
    pod_cmd_init(&cmd, &client);
}

static uint32_t broken_crc(const uint32_t *w, size_t n) { return crc32_mpeg2_words(w, n) ^ 1u; }

static void test_crc_selftest(void) {
    TEST_ASSERT(pod_bringup_crc_selftest(crc32_mpeg2_words));
    TEST_ASSERT(!pod_bringup_crc_selftest(broken_crc));
}

static void test_echo_known(void) {
    setup();
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_bringup_echo_known(&cmd));
    TEST_ASSERT_EQ_U32(3u, pod.rx_good);
    TEST_ASSERT_EQ_INT((POD_MAX_PAYLOAD_WORDS + 2) * 4, pod.last_rx_bytes);  // full-size last
}

static void test_echo_known_detects_mismatch(void) {
    setup();
    pod.rewrite_response = 1;  // first non-empty echo
    pod.rewrite_xor = 0x80u;
    TEST_ASSERT_EQ_INT(POD_RES_MISMATCH, pod_bringup_echo_known(&cmd));
}

static void test_random_clean_link(void) {
    setup();
    uint32_t seed = 0x1234567u;
    pod_bringup_stats_t s = {0};
    pod_bringup_random(&cmd, 2000, &seed, &s);
    TEST_ASSERT_EQ_U32(2000u, s.rounds);
    TEST_ASSERT_EQ_U32(2000u, s.ok);
    TEST_ASSERT_EQ_U32(0u, s.mismatches + s.timeouts + s.other_errors);
}

static void test_random_lossy_link_recovers(void) {
    setup();
    uint32_t seed = 99;
    pod_bringup_stats_t s = {0};
    for (int i = 0; i < 50; i++) {
        pod.drop_commands = (i % 3 == 0);
        pod.corrupt_responses = (i % 5 == 0);
        pod_bringup_random(&cmd, 10, &seed, &s);
    }
    TEST_ASSERT_EQ_U32(500u, s.ok);
    TEST_ASSERT(client.stats.retries > 0);
}

static void test_faults_dropped_silently(void) {
    for (int f = 0; f < POD_FAULT_COUNT; f++) {
        setup();
        TEST_ASSERT_EQ_INT(POD_RES_OK, pod_bringup_fault(&cmd, (pod_fault_t)f, 100));
        TEST_ASSERT_EQ_U32(1u, pod.rx_good);  // only the follow-up echo
        TEST_ASSERT_EQ_U32(1u, pod.rx_crc_errors + pod.rx_dropped);
    }
}

// If the pod (wrongly) answered a bad message, the check reports it.
static uint32_t lenient_sends;
static bool lenient_send(void *ctx, const uint32_t *words, size_t nwords) {
    (void)nwords;
    lenient_sends++;
    fake_pod_inject_frame(ctx, words, 8);
    return true;
}

static void test_fault_answer_detected(void) {
    setup();
    pod_transport_t t = pod.transport;
    t.send = lenient_send;
    client.transport = &t;
    TEST_ASSERT_EQ_INT(POD_RES_MISMATCH, pod_bringup_fault(&cmd, POD_FAULT_BAD_CRC, 100));
    TEST_ASSERT_EQ_U32(1u, lenient_sends);
}

static void test_fault_str(void) {
    TEST_ASSERT(strcmp(pod_fault_str(POD_FAULT_TRUNCATED), "truncated") == 0);
    TEST_ASSERT(strcmp(pod_fault_str(POD_FAULT_COUNT), "?") == 0);
    setup();
    TEST_ASSERT_EQ_INT(POD_RES_ARG, pod_bringup_fault(&cmd, POD_FAULT_COUNT, 10));
}

static void test_commands_pass_on_dev_kit_model(void) {
    setup();
    pod_bringup_cmd_results_t r;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_bringup_commands(&cmd, &r));
    TEST_ASSERT_EQ_INT(POD_RES_OK, r.status);
    TEST_ASSERT_EQ_INT(POD_RES_OK, r.clock);
    TEST_ASSERT_EQ_INT(POD_RES_OK, r.read);
    TEST_ASSERT_EQ_INT(POD_RES_OK, r.unknown);
    TEST_ASSERT_EQ_INT(POD_RES_OK, r.rom_crc);
    TEST_ASSERT_EQ_U32(2u, r.test_status.passes);
    TEST_ASSERT_EQ_U32(2u, r.status_info.fw_minor);
    TEST_ASSERT_EQ_U32(125000000u, r.clock_info.tick_hz);
}

static void test_commands_detect_bad_read(void) {
    setup();
    pod.mem[5] = 0x00;  // something answered on the bus
    pod_bringup_cmd_results_t r;
    TEST_ASSERT_EQ_INT(POD_RES_MISMATCH, pod_bringup_commands(&cmd, &r));
    TEST_ASSERT_EQ_INT(POD_RES_OK, r.status);
    TEST_ASSERT_EQ_INT(POD_RES_MISMATCH, r.read);
}

static void test_commands_report_wrong_mode(void) {
    setup();
    pod.mode = POD_MODE_STOP;
    pod_bringup_cmd_results_t r;
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR, pod_bringup_commands(&cmd, &r));
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR, r.read);
    TEST_ASSERT_EQ_INT(POD_RES_OK, r.unknown);
}

static void test_commands_detect_unstable_rom(void) {
    setup();
    pod.flaky = true;
    pod.flaky_addr = 0x0042;
    pod_bringup_cmd_results_t r;
    TEST_ASSERT_EQ_INT(POD_RES_MISMATCH, pod_bringup_commands(&cmd, &r));
    TEST_ASSERT_EQ_INT(POD_RES_MISMATCH, r.rom_crc);
    TEST_ASSERT(r.test_status.crc_changed);
}

// A test that never finishes is stopped, so later bus commands are not refused as busy.
static void test_commands_rom_crc_timeout_stops_test(void) {
    setup();
    pod.test_cycles_per_us = 0;
    pod_bringup_cmd_results_t r;
    TEST_ASSERT_EQ_INT(POD_RES_TIMEOUT, pod_bringup_commands(&cmd, &r));
    TEST_ASSERT_EQ_INT(POD_RES_TIMEOUT, r.rom_crc);
    TEST_ASSERT(!pod.test.busy);
}

int main(void) {
    RUN_TEST(test_crc_selftest);
    RUN_TEST(test_echo_known);
    RUN_TEST(test_echo_known_detects_mismatch);
    RUN_TEST(test_random_clean_link);
    RUN_TEST(test_random_lossy_link_recovers);
    RUN_TEST(test_faults_dropped_silently);
    RUN_TEST(test_fault_answer_detected);
    RUN_TEST(test_fault_str);
    RUN_TEST(test_commands_pass_on_dev_kit_model);
    RUN_TEST(test_commands_detect_bad_read);
    RUN_TEST(test_commands_report_wrong_mode);
    RUN_TEST(test_commands_detect_unstable_rom);
    RUN_TEST(test_commands_rom_crc_timeout_stops_test);
    return TEST_REPORT();
}
