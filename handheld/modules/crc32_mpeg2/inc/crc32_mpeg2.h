// CRC-32/MPEG-2 over 32-bit words, software reference.
//
// Polynomial 0x04C11DB7, init 0xFFFFFFFF, no input/output reflection, no final XOR. Each word is
// processed as a 32-bit value, MSB first. This is exactly what the STM32F4 hardware CRC unit
// computes when each word is written to CRC->DR, and what the pod computes
// (fw/generic-pod/inc/protocol_pkg.sv, crc32_update).
#ifndef CRC32_MPEG2_H
#define CRC32_MPEG2_H

#include <stddef.h>
#include <stdint.h>

#define CRC32_MPEG2_POLY 0x04C11DB7u
#define CRC32_MPEG2_INIT 0xFFFFFFFFu

// Fold one word into a running CRC.
uint32_t crc32_mpeg2_update(uint32_t crc, uint32_t word);

// Fold one byte in, MSB first (the pod's crc32_update_byte; used for ROM CRC / read-loop CRCs).
uint32_t crc32_mpeg2_update_byte(uint32_t crc, uint8_t byte);

// CRC of n bytes in order, starting from CRC32_MPEG2_INIT.
uint32_t crc32_mpeg2_bytes(const uint8_t *bytes, size_t n);

// CRC of n words, starting from CRC32_MPEG2_INIT. Matches the pod_crc_fn signature (pod_link.h).
uint32_t crc32_mpeg2_words(const uint32_t *words, size_t n);

#endif  // CRC32_MPEG2_H
