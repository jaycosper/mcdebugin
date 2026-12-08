// STM32F4 hardware CRC unit: CRC-32/MPEG-2 over 32-bit words, same result as
// crc32_mpeg2_words(). Not reentrant: call from one context only (not from interrupts).
#ifndef CRC_HW_H
#define CRC_HW_H

#include <stddef.h>
#include <stdint.h>

void crc_hw_init(void);

// pod_crc_fn-compatible
uint32_t crc_hw_words(const uint32_t *words, size_t n);

#endif  // CRC_HW_H
