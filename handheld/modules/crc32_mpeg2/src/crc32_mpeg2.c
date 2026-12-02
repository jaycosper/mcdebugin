#include "crc32_mpeg2.h"

uint32_t crc32_mpeg2_update(uint32_t crc, uint32_t word) {
    // Non-reflected CRC with data width == CRC width: XOR the whole word in, then shift 32 times.
    crc ^= word;
    for (int i = 0; i < 32; i++) {
        crc = (crc & 0x80000000u) ? (crc << 1) ^ CRC32_MPEG2_POLY : (crc << 1);
    }
    return crc;
}

uint32_t crc32_mpeg2_words(const uint32_t *words, size_t n) {
    uint32_t crc = CRC32_MPEG2_INIT;
    for (size_t i = 0; i < n; i++) {
        crc = crc32_mpeg2_update(crc, words[i]);
    }
    return crc;
}

uint32_t crc32_mpeg2_update_byte(uint32_t crc, uint8_t byte) {
    crc ^= (uint32_t)byte << 24;
    for (int i = 0; i < 8; i++) {
        crc = (crc & 0x80000000u) ? (crc << 1) ^ CRC32_MPEG2_POLY : (crc << 1);
    }
    return crc;
}

uint32_t crc32_mpeg2_bytes(const uint8_t *bytes, size_t n) {
    uint32_t crc = CRC32_MPEG2_INIT;
    for (size_t i = 0; i < n; i++) {
        crc = crc32_mpeg2_update_byte(crc, bytes[i]);
    }
    return crc;
}
