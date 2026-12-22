// CRC-32/MPEG-2 over 32-bit words for the pod link. On this board it is the software CRC
// (modules/crc32_mpeg2) for now; the RP2350's DMA sniffer could take it over later.
#ifndef CRC_HW_H
#define CRC_HW_H

#include <stddef.h>
#include <stdint.h>

void crc_hw_init(void);

// pod_crc_fn-compatible
uint32_t crc_hw_words(const uint32_t *words, size_t n);

#endif  // CRC_HW_H
