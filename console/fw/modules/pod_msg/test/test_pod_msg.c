#include "crc32_mpeg2.h"
#include "mcd_test.h"
#include "pod_msg.h"

#define CRC crc32_mpeg2_words

static void test_hdr_pack_unpack(void) {
    uint32_t w = pod_hdr_pack(0x01, 0x07, 0x02);
    TEST_ASSERT_EQ_U32(0xA5020701u, w);
    pod_hdr_t h = pod_hdr_unpack(w);
    TEST_ASSERT_EQ_U32(0xA5u, h.marker);
    TEST_ASSERT_EQ_U32(2u, h.len_words);
    TEST_ASSERT_EQ_U32(7u, h.tag);
    TEST_ASSERT_EQ_U32(1u, h.code);
}

// Whole-message wire bytes from protocol/pod-link-protocol.md §2.
static void test_encode_vector_header_only(void) {
    static const uint8_t wire[] = {0x01, 0x00, 0x00, 0xA5, 0x92, 0x6D, 0x52, 0x2F};
    uint32_t buf[POD_MSG_MAX_WORDS];
    size_t n = pod_msg_encode(buf, 0x01, 0x00, NULL, 0, CRC);
    TEST_ASSERT_EQ_INT(2, n);
    TEST_ASSERT_EQ_MEM(wire, buf, sizeof wire);
}

static void test_encode_vector_with_payload(void) {
    static const uint8_t wire[] = {0x01, 0x07, 0x02, 0xA5, 0x78, 0x56, 0x34, 0x12,
                                   0xEF, 0xBE, 0xAD, 0xDE, 0x85, 0x9D, 0x58, 0x22};
    const uint32_t payload[] = {0x12345678u, 0xDEADBEEFu};
    uint32_t buf[POD_MSG_MAX_WORDS];
    size_t n = pod_msg_encode(buf, 0x01, 0x07, payload, 2, CRC);
    TEST_ASSERT_EQ_INT(4, n);
    TEST_ASSERT_EQ_MEM(wire, buf, sizeof wire);
}

// Example packets from protocol/pod-commands.md §1 (words, then the same bytes on the wire).
static void test_command_set_examples(void) {
    static const struct {
        uint8_t code, tag, len;
        uint32_t payload[3];
        uint32_t crc;
    } ex[] = {
        {0x01, 0x01, 0, {0}, 0xFD4BAC4Eu},                                      // GET_STATUS
        {0x10, 0x02, 2, {0x00000100u, 0x00000004u}, 0xFB4ED14Du},               // READ 4 @ 0100
        {0x10, 0x02, 2, {0x00000000u, 0xC300ED31u}, 0xCA0FE43Du},               // its response
        {0x90, 0x03, 1, {0x00000103u}, 0x4DA09E32u},                            // BAD_PARAM 1
        {0x05, 0x04, 3, {0x00A50001u, 0x00004000u, 0x000003E8u}, 0x70E1B2D9u},  // SET_IDLE
        {0x30, 0x05, 0, {0}, 0x689CFDC0u},                                      // PIN_SHORT_TEST
    };
    for (size_t i = 0; i < sizeof ex / sizeof ex[0]; i++) {
        uint32_t buf[POD_MSG_MAX_WORDS];
        size_t n = pod_msg_encode(buf, ex[i].code, ex[i].tag, ex[i].payload, ex[i].len, CRC);
        TEST_ASSERT_EQ_INT(ex[i].len + 2, n);
        TEST_ASSERT_EQ_U32(
            0xA5000000u | ((uint32_t)ex[i].len << 16) | ((uint32_t)ex[i].tag << 8) | ex[i].code,
            buf[0]);
        TEST_ASSERT_EQ_U32(ex[i].crc, buf[n - 1]);
    }
    // wire order of the SET_IDLE example
    static const uint8_t wire[] = {0x05, 0x04, 0x03, 0xA5, 0x01, 0x00, 0xA5, 0x00, 0x00, 0x40,
                                   0x00, 0x00, 0xE8, 0x03, 0x00, 0x00, 0xD9, 0xB2, 0xE1, 0x70};
    uint32_t buf[POD_MSG_MAX_WORDS];
    pod_msg_encode(buf, 0x05, 0x04, ex[4].payload, 3, CRC);
    TEST_ASSERT_EQ_MEM(wire, buf, sizeof wire);
}

static void test_encode_in_place(void) {
    uint32_t buf[POD_MSG_MAX_WORDS] = {0, 0x12345678u, 0xDEADBEEFu};
    TEST_ASSERT_EQ_INT(4, pod_msg_encode(buf, 0x01, 0x07, buf + 1, 2, CRC));
    TEST_ASSERT_EQ_U32(0x12345678u, buf[1]);
    TEST_ASSERT_EQ_U32(0x22589D85u, buf[3]);
}

static void test_encode_max_and_oversize(void) {
    uint32_t payload[POD_MAX_PAYLOAD_WORDS + 1] = {0};
    uint32_t buf[POD_MSG_MAX_WORDS + 1];
    TEST_ASSERT_EQ_INT(POD_MSG_MAX_WORDS,
                       pod_msg_encode(buf, 0, 0, payload, POD_MAX_PAYLOAD_WORDS, CRC));
    TEST_ASSERT_EQ_INT(0, pod_msg_encode(buf, 0, 0, payload, POD_MAX_PAYLOAD_WORDS + 1, CRC));
}

static void test_retag(void) {
    const uint32_t payload[] = {0x12345678u, 0xDEADBEEFu};
    uint32_t a[POD_MSG_MAX_WORDS];
    uint32_t b[POD_MSG_MAX_WORDS];
    pod_msg_encode(a, 0x01, 0x00, payload, 2, CRC);
    pod_msg_retag(a, 0x07, CRC);
    pod_msg_encode(b, 0x01, 0x07, payload, 2, CRC);
    TEST_ASSERT_EQ_MEM(b, a, 4 * sizeof(uint32_t));
}

static void test_decode_ok(void) {
    const uint32_t payload[] = {0x12345678u, 0xDEADBEEFu};
    uint32_t buf[POD_MSG_MAX_WORDS];
    size_t n = pod_msg_encode(buf, 0x42, 0x99, payload, 2, CRC);
    pod_hdr_t h = {0};
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_msg_decode(buf, n * 4, CRC, &h));
    TEST_ASSERT_EQ_U32(0x42u, h.code);
    TEST_ASSERT_EQ_U32(0x99u, h.tag);
    TEST_ASSERT_EQ_U32(2u, h.len_words);
}

static void test_decode_errors(void) {
    uint32_t buf[POD_MSG_MAX_WORDS + 2];
    pod_hdr_t h;
    size_t n = pod_msg_encode(buf, 0x01, 0x07, (const uint32_t[]){1, 2}, 2, CRC);

    TEST_ASSERT_EQ_INT(POD_RES_SHORT, pod_msg_decode(buf, 0, CRC, &h));
    TEST_ASSERT_EQ_INT(POD_RES_SHORT, pod_msg_decode(buf, 7, CRC, &h));
    // byte count not matching the header: one short, one long, not a word multiple
    TEST_ASSERT_EQ_INT(POD_RES_FRAMING, pod_msg_decode(buf, n * 4 - 4, CRC, &h));
    TEST_ASSERT_EQ_INT(POD_RES_FRAMING, pod_msg_decode(buf, n * 4 + 4, CRC, &h));
    TEST_ASSERT_EQ_INT(POD_RES_FRAMING, pod_msg_decode(buf, n * 4 - 1, CRC, &h));

    buf[2] ^= 0x00010000u;  // single bit flip in the payload
    TEST_ASSERT_EQ_INT(POD_RES_CRC, pod_msg_decode(buf, n * 4, CRC, &h));
    buf[2] ^= 0x00010000u;
    TEST_ASSERT_EQ_INT(POD_RES_OK, pod_msg_decode(buf, n * 4, CRC, &h));

    uint32_t bad_marker = buf[0] ^ 0x01000000u;
    uint32_t saved = buf[0];
    buf[0] = bad_marker;
    TEST_ASSERT_EQ_INT(POD_RES_MARKER, pod_msg_decode(buf, n * 4, CRC, &h));

    buf[0] = pod_hdr_pack(0x01, 0x07, POD_MAX_PAYLOAD_WORDS + 1);
    TEST_ASSERT_EQ_INT(POD_RES_LENGTH,
                       pod_msg_decode(buf, (POD_MAX_PAYLOAD_WORDS + 3) * 4, CRC, &h));
    buf[0] = saved;
}

// Encode/decode round trip for every length with pseudo-random content.
static void test_roundtrip_all_lengths(void) {
    uint32_t seed = 1;
    for (uint8_t len = 0; len <= POD_MAX_PAYLOAD_WORDS; len++) {
        uint32_t payload[POD_MAX_PAYLOAD_WORDS];
        for (uint8_t i = 0; i < len; i++) {
            seed = seed * 1664525u + 1013904223u;
            payload[i] = seed;
        }
        uint32_t buf[POD_MSG_MAX_WORDS];
        size_t n = pod_msg_encode(buf, len, (uint8_t)(len * 3), payload, len, CRC);
        TEST_ASSERT_EQ_INT(len + 2, n);
        pod_hdr_t h;
        TEST_ASSERT_EQ_INT(POD_RES_OK, pod_msg_decode(buf, n * 4, CRC, &h));
        TEST_ASSERT_EQ_U32(len, h.len_words);
        TEST_ASSERT_EQ_MEM(payload, buf + 1, (size_t)len * 4);
    }
}

// The shared constants from protocol/pod_link.h are what this layer is sized by.
static void test_shared_constants(void) {
    TEST_ASSERT_EQ_U32(0xA5u, POD_MARKER);
    TEST_ASSERT_EQ_U32(64u, POD_MAX_PAYLOAD_WORDS);
    TEST_ASSERT_EQ_U32(264u, POD_MSG_MAX_BYTES);
    TEST_ASSERT_EQ_U32(pod_hdr_pack(0x01, 0x07, 0x02), POD_HDR(0x01, 0x07, 0x02));
}

static void test_status_str(void) {
    TEST_ASSERT(strcmp(pod_result_str(POD_RES_OK), "ok") == 0);
    TEST_ASSERT(strcmp(pod_result_str(POD_RES_TIMEOUT), "timeout") == 0);
    TEST_ASSERT(strcmp(pod_result_str((pod_result_t)999), "?") == 0);
}

int main(void) {
    RUN_TEST(test_hdr_pack_unpack);
    RUN_TEST(test_encode_vector_header_only);
    RUN_TEST(test_encode_vector_with_payload);
    RUN_TEST(test_command_set_examples);
    RUN_TEST(test_encode_in_place);
    RUN_TEST(test_encode_max_and_oversize);
    RUN_TEST(test_retag);
    RUN_TEST(test_decode_ok);
    RUN_TEST(test_decode_errors);
    RUN_TEST(test_roundtrip_all_lengths);
    RUN_TEST(test_shared_constants);
    RUN_TEST(test_status_str);
    return TEST_REPORT();
}
