#include "crc32_mpeg2.h"
#include "fake_pod.h"
#include "mcd_test.h"
#include "pod_client.h"

static fake_pod_t pod;
static pod_client_t client;
static pod_response_t rsp;

static void setup(uint8_t attempts) {
    fake_pod_init(&pod);
    pod_client_config_t cfg = {.timeout_us = 2000, .max_attempts = attempts};
    pod_client_init(&client, &pod.transport, crc32_mpeg2_words, &cfg);
    memset(&rsp, 0, sizeof rsp);
}

static void test_echo_vector_bytes_on_wire(void) {
    setup(3);
    static const uint8_t wire[] = {0x01, 0x00, 0x00, 0xA5, 0x92, 0x6D, 0x52, 0x2F};
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_client_transact(&client, 0x01, NULL, 0, &rsp));
    TEST_ASSERT_EQ_INT(sizeof wire, pod.last_rx_bytes);
    TEST_ASSERT_EQ_MEM(wire, pod.last_rx, sizeof wire);  // first command uses tag 0
    TEST_ASSERT_EQ_U32(0x01u, rsp.code);                 // GET_STATUS answers with 4 words
    TEST_ASSERT_EQ_U32(0u, rsp.tag);
    TEST_ASSERT_EQ_U32(4u, rsp.len_words);
}

static void test_echo_payload(void) {
    setup(3);
    const uint32_t payload[] = {0x12345678u, 0xDEADBEEFu, 0x00000000u, 0xFFFFFFFFu};
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_client_transact(&client, POD_CMD_ECHO, payload, 4, &rsp));
    TEST_ASSERT_EQ_U32(POD_CMD_ECHO, rsp.code);
    TEST_ASSERT_EQ_U32(4u, rsp.len_words);
    TEST_ASSERT_EQ_MEM(payload, rsp.payload, sizeof payload);
    TEST_ASSERT_EQ_U32(1u, client.stats.ok);
    TEST_ASSERT_EQ_U32(1u, client.stats.sends);
    TEST_ASSERT_EQ_U32(0u, client.stats.retries);
}

static void test_tags_increment_and_wrap(void) {
    setup(1);
    for (unsigned i = 0; i < 300; i++) {
        TEST_ASSERT_EQ_INT(POD_RES_OK, pod_client_transact(&client, 0, NULL, 0, &rsp));
        TEST_ASSERT_EQ_U32(i & 0xFFu, rsp.tag);
    }
}

static void test_oversize_rejected(void) {
    setup(3);
    uint32_t payload[POD_MAX_PAYLOAD_WORDS + 1] = {0};
    TEST_ASSERT_EQ_INT(POD_RES_ARG,
                       pod_client_start(&client, 0, payload, POD_MAX_PAYLOAD_WORDS + 1));
    TEST_ASSERT_EQ_U32(0u, client.stats.sends);
    TEST_ASSERT(!client.busy);
}

static void test_busy_while_outstanding(void) {
    setup(3);
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_client_start(&client, 1, NULL, 0));
    TEST_ASSERT_EQ_INT(POD_RES_BUSY, pod_client_start(&client, 2, NULL, 0));
    pod_result_t st;
    while ((st = pod_client_poll(&client, &rsp)) == POD_RES_PENDING) {
    }
    TEST_ASSERT_EQ_INT(POD_RES_OK, st);
    TEST_ASSERT_EQ_U32(1u, rsp.code);
    TEST_ASSERT_EQ_INT(POD_RES_ARG, pod_client_poll(&client, &rsp));  // nothing outstanding
}

static void test_pending_until_response_arrives(void) {
    setup(3);
    pod.response_delay_us = 500;
    pod.tick_us = 0;  // freeze time
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_client_start(&client, 1, NULL, 0));
    TEST_ASSERT_EQ_INT(POD_RES_PENDING, pod_client_poll(&client, &rsp));
    pod.now += 499;
    TEST_ASSERT_EQ_INT(POD_RES_PENDING, pod_client_poll(&client, &rsp));
    pod.now += 1;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_client_poll(&client, &rsp));
}

static void test_lost_command_retried_with_new_tag(void) {
    setup(3);
    pod.drop_commands = 1;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_client_transact(&client, 7, NULL, 0, &rsp));
    TEST_ASSERT_EQ_U32(1u, rsp.tag);  // attempt 1 used tag 0 and was lost
    TEST_ASSERT_EQ_U32(1u, client.stats.timeouts);
    TEST_ASSERT_EQ_U32(1u, client.stats.retries);
    TEST_ASSERT_EQ_U32(2u, client.stats.sends);
    TEST_ASSERT_EQ_U32(1u, client.stats.ok);
}

static void test_lost_response_retried(void) {
    setup(3);
    pod.drop_responses = 2;
    const uint32_t payload[] = {42};
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_client_transact(&client, POD_CMD_ECHO, payload, 1, &rsp));
    TEST_ASSERT_EQ_U32(2u, rsp.tag);
    TEST_ASSERT_EQ_U32(42u, rsp.payload[0]);
    TEST_ASSERT_EQ_U32(3u, pod.rx_good);  // executed three times on the pod (see §4 idempotence)
}

static void test_gives_up_after_max_attempts(void) {
    setup(3);
    pod.drop_commands = 100;
    uint32_t t0 = pod.now;
    TEST_ASSERT_EQ_INT(POD_RES_TIMEOUT, pod_client_transact(&client, 7, NULL, 0, &rsp));
    TEST_ASSERT_EQ_U32(3u, client.stats.sends);
    TEST_ASSERT_EQ_U32(3u, client.stats.timeouts);
    TEST_ASSERT_EQ_U32(1u, client.stats.failed);
    TEST_ASSERT(!client.busy);
    TEST_ASSERT(pod.now - t0 >= 3 * 2000u);
    // the link recovers for the next command
    pod.drop_commands = 0;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_client_transact(&client, 8, NULL, 0, &rsp));
    TEST_ASSERT_EQ_U32(3u, rsp.tag);
}

static void test_corrupt_response_ignored_then_retry(void) {
    setup(3);
    pod.corrupt_responses = 1;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_client_transact(&client, 7, NULL, 0, &rsp));
    TEST_ASSERT_EQ_U32(1u, client.stats.rx_crc);
    TEST_ASSERT_EQ_U32(1u, client.stats.retries);
}

static void test_stale_tag_ignored(void) {
    setup(1);
    pod.stale_responses = 1;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_client_transact(&client, 7, NULL, 0, &rsp));
    TEST_ASSERT_EQ_U32(1u, client.stats.rx_stale);
    TEST_ASSERT_EQ_U32(0u, client.stats.retries);
    TEST_ASSERT_EQ_U32(0u, rsp.tag);
}

static void test_garbage_frames_counted(void) {
    setup(1);
    pod.tick_us = 0;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_client_start(&client, 7, NULL, 0));
    // frames that arrive while waiting: short, bad marker, bad length, framing
    const uint32_t junk[3] = {0x12345678u, 0, 0};
    const uint32_t bad_len[2] = {pod_hdr_pack(0, client.tag, POD_MAX_PAYLOAD_WORDS + 1), 0};
    const uint32_t framing[3] = {pod_hdr_pack(0, client.tag, 0), 0, 0};
    fake_pod_inject_frame(&pod, junk, 3);
    fake_pod_inject_frame(&pod, junk, 8);
    fake_pod_inject_frame(&pod, bad_len, 8);
    fake_pod_inject_frame(&pod, framing, 12);
    TEST_ASSERT_EQ_INT(POD_RES_PENDING, pod_client_poll(&client, &rsp));
    TEST_ASSERT_EQ_U32(1u, client.stats.rx_short);
    TEST_ASSERT_EQ_U32(1u, client.stats.rx_marker);
    TEST_ASSERT_EQ_U32(1u, client.stats.rx_length);
    TEST_ASSERT_EQ_U32(1u, client.stats.rx_framing);
    pod.now += 20;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_client_poll(&client, &rsp));
}

static void test_overlong_frame_is_framing_error(void) {
    setup(1);
    pod.tick_us = 0;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_client_start(&client, 7, NULL, 0));
    // a full-size valid message followed by one more word, as if two frames ran together
    uint32_t big[POD_MSG_MAX_WORDS + 1];
    uint32_t payload[POD_MAX_PAYLOAD_WORDS] = {0};
    pod_msg_encode(big, 7, client.tag, payload, POD_MAX_PAYLOAD_WORDS, crc32_mpeg2_words);
    big[POD_MSG_MAX_WORDS] = 0xA5000000u;
    fake_pod_inject_frame(&pod, big, sizeof big);
    TEST_ASSERT_EQ_INT(POD_RES_PENDING, pod_client_poll(&client, &rsp));
    TEST_ASSERT_EQ_U32(1u, client.stats.rx_framing);
    TEST_ASSERT_EQ_U32(0u, client.stats.ok);
}

static void test_refused_send(void) {
    setup(3);
    pod.refuse_sends = 1;
    TEST_ASSERT_EQ_INT(POD_RES_BUSY, pod_client_start(&client, 7, NULL, 0));
    TEST_ASSERT(!client.busy);
    // refused retry: counted, and the next time-out tries again
    pod.refuse_sends = 0;
    pod.drop_commands = 1;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_client_start(&client, 7, NULL, 0));
    pod.refuse_sends = 1;
    pod_result_t st;
    while ((st = pod_client_poll(&client, &rsp)) == POD_RES_PENDING) {
    }
    TEST_ASSERT_EQ_INT(POD_RES_OK, st);
    TEST_ASSERT_EQ_U32(2u, client.stats.send_busy);
    TEST_ASSERT_EQ_U32(2u, client.stats.retries);
}

static void test_timer_wraparound(void) {
    setup(2);
    pod.now = 0xFFFFFF00u;  // wraps during the first attempt's time-out
    pod.drop_commands = 1;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_client_transact(&client, 7, NULL, 0, &rsp));
    TEST_ASSERT_EQ_U32(1u, client.stats.retries);
}

// The client does not interpret codes: an error response is a valid response.
static void test_error_response_is_delivered(void) {
    setup(3);
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_client_transact(&client, 0x5A, NULL, 0, &rsp));
    TEST_ASSERT_EQ_U32(0x5Au | POD_RSP_ERROR_FLAG, rsp.code);
    TEST_ASSERT_EQ_U32(1u, rsp.len_words);
    TEST_ASSERT_EQ_U32(POD_ERR_UNKNOWN_CMD, rsp.payload[0]);
}

static void test_max_payload_echo(void) {
    setup(1);
    uint32_t payload[POD_MAX_PAYLOAD_WORDS];
    for (unsigned i = 0; i < POD_MAX_PAYLOAD_WORDS; i++) payload[i] = i * 0x01000193u;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_client_transact(&client, POD_CMD_ECHO, payload,
                                                       POD_MAX_PAYLOAD_WORDS, &rsp));
    TEST_ASSERT_EQ_INT(POD_MAX_PAYLOAD_WORDS * 4 + 8, pod.last_rx_bytes);
    TEST_ASSERT_EQ_MEM(payload, rsp.payload, sizeof payload);
}

static void test_default_config(void) {
    fake_pod_init(&pod);
    pod_client_init(&client, &pod.transport, crc32_mpeg2_words, NULL);
    TEST_ASSERT_EQ_U32(POD_CLIENT_DEFAULT_TIMEOUT_US, client.cfg.timeout_us);
    TEST_ASSERT_EQ_U32(POD_CLIENT_DEFAULT_ATTEMPTS, client.cfg.max_attempts);
    pod_client_config_t zero = {.timeout_us = 100, .max_attempts = 0};
    pod_client_init(&client, &pod.transport, crc32_mpeg2_words, &zero);
    TEST_ASSERT_EQ_U32(1u, client.cfg.max_attempts);
}

int main(void) {
    RUN_TEST(test_echo_vector_bytes_on_wire);
    RUN_TEST(test_echo_payload);
    RUN_TEST(test_tags_increment_and_wrap);
    RUN_TEST(test_oversize_rejected);
    RUN_TEST(test_busy_while_outstanding);
    RUN_TEST(test_pending_until_response_arrives);
    RUN_TEST(test_lost_command_retried_with_new_tag);
    RUN_TEST(test_lost_response_retried);
    RUN_TEST(test_gives_up_after_max_attempts);
    RUN_TEST(test_corrupt_response_ignored_then_retry);
    RUN_TEST(test_stale_tag_ignored);
    RUN_TEST(test_garbage_frames_counted);
    RUN_TEST(test_overlong_frame_is_framing_error);
    RUN_TEST(test_refused_send);
    RUN_TEST(test_timer_wraparound);
    RUN_TEST(test_error_response_is_delivered);
    RUN_TEST(test_max_payload_echo);
    RUN_TEST(test_default_config);
    return TEST_REPORT();
}
