#include "crc32_mpeg2.h"
#include "mcd_test.h"

// Test vectors from protocol/pod-link-protocol.md §2 (computed with the pod's reference algorithm).
static void test_vector_header_only(void) {
    const uint32_t msg[] = {0xA5000001u};
    TEST_ASSERT_EQ_U32(0x2F526D92u, crc32_mpeg2_words(msg, 1));
}

static void test_vector_with_payload(void) {
    const uint32_t msg[] = {0xA5020701u, 0x12345678u, 0xDEADBEEFu};
    TEST_ASSERT_EQ_U32(0x22589D85u, crc32_mpeg2_words(msg, 3));
}

static void test_empty_is_init(void) {
    TEST_ASSERT_EQ_U32(CRC32_MPEG2_INIT, crc32_mpeg2_words(NULL, 0));
}

// Standard CRC-32/MPEG-2 check value: "123456789" = 0x0376E6E7. Fed MSB first, so pack the
// first 8 bytes big-endian into two words; the 9th byte needs a bytewise step, which shows the
// word update is equivalent to 4 byte updates.
static uint32_t update_byte(uint32_t crc, uint8_t b) {
    crc ^= (uint32_t)b << 24;
    for (int i = 0; i < 8; i++) {
        crc = (crc & 0x80000000u) ? (crc << 1) ^ CRC32_MPEG2_POLY : (crc << 1);
    }
    return crc;
}

static void test_catalogue_check_value(void) {
    uint32_t crc = CRC32_MPEG2_INIT;
    crc = crc32_mpeg2_update(crc, 0x31323334u);  // "1234"
    crc = crc32_mpeg2_update(crc, 0x35363738u);  // "5678"
    crc = update_byte(crc, '9');
    TEST_ASSERT_EQ_U32(0x0376E6E7u, crc);
}

static void test_word_equals_four_bytes(void) {
    uint32_t w = 0x9E3779B9u;
    uint32_t by_word = crc32_mpeg2_update(0x12345678u, w);
    uint32_t by_byte = 0x12345678u;
    for (int s = 24; s >= 0; s -= 8) {
        by_byte = update_byte(by_byte, (uint8_t)(w >> s));
    }
    TEST_ASSERT_EQ_U32(by_byte, by_word);
}

// Appending the CRC of a message to it gives a residue of zero (no final XOR, no reflection).
static void test_residue_zero(void) {
    uint32_t msg[4] = {0xA5020701u, 0x12345678u, 0xDEADBEEFu, 0};
    msg[3] = crc32_mpeg2_words(msg, 3);
    TEST_ASSERT_EQ_U32(0u, crc32_mpeg2_words(msg, 4));
}

// The public bytewise API (pod ROM CRC) against the catalogue check value and the local reference.
static void test_bytes_check_value(void) {
    const uint8_t s[] = "123456789";
    TEST_ASSERT_EQ_U32(0x0376E6E7u, crc32_mpeg2_bytes(s, 9));
    TEST_ASSERT_EQ_U32(update_byte(0xCAFEF00Du, 0x5Au),
                       crc32_mpeg2_update_byte(0xCAFEF00Du, 0x5Au));
    TEST_ASSERT_EQ_U32(CRC32_MPEG2_INIT, crc32_mpeg2_bytes(s, 0));
}

int main(void) {
    RUN_TEST(test_vector_header_only);
    RUN_TEST(test_vector_with_payload);
    RUN_TEST(test_empty_is_init);
    RUN_TEST(test_catalogue_check_value);
    RUN_TEST(test_word_equals_four_bytes);
    RUN_TEST(test_residue_zero);
    RUN_TEST(test_bytes_check_value);
    return TEST_REPORT();
}
