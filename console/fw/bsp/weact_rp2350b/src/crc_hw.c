#include "crc_hw.h"

#include "crc32_mpeg2.h"

void crc_hw_init(void) {}

uint32_t crc_hw_words(const uint32_t *words, size_t n) { return crc32_mpeg2_words(words, n); }
