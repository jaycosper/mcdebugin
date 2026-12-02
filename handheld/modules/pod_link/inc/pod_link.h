// Handheld <-> pod message layer (docs/pod-link-protocol.md §2).
//
// A message is a header word, payload_length payload words (0..32), then a CRC-32/MPEG-2 word over
// the header and payload. Words go on the wire least-significant byte first, which is the
// STM32's (and x86's) native byte order, so a uint32_t array is sent and received as-is by DMA.
//
// This module is pure C with no hardware dependencies; the CRC is injected (the STM32 CRC unit on
// target, crc32_mpeg2_words() on host).
#ifndef POD_LINK_H
#define POD_LINK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__)
#error "pod_link assumes a little-endian CPU (wire order is LSB byte first)"
#endif

#define POD_MARKER 0xA5u
#define POD_MAX_PAYLOAD_WORDS 32u                            // pMAX_PAYLOAD_DW on the pod
#define POD_MSG_OVERHEAD_WORDS 2u                            // header + CRC
#define POD_MSG_MAX_WORDS (POD_MAX_PAYLOAD_WORDS + POD_MSG_OVERHEAD_WORDS)  // 34
#define POD_MSG_MAX_BYTES (POD_MSG_MAX_WORDS * 4u)           // 136
#define POD_MSG_MIN_BYTES (POD_MSG_OVERHEAD_WORDS * 4u)      // 8

// Results shared by the message and transaction layers.
typedef enum {
    POD_OK = 0,
    POD_PENDING,        // transaction still waiting for a response
    POD_ERR_ARG,        // bad argument (e.g. payload longer than 32 words)
    POD_ERR_SHORT,      // fewer bytes than header + CRC
    POD_ERR_MARKER,     // header marker is not 0xA5
    POD_ERR_LENGTH,     // header payload_length > 32
    POD_ERR_FRAMING,    // received byte count does not match the header length
    POD_ERR_CRC,        // CRC mismatch
    POD_ERR_TAG,        // valid message whose tag is not the outstanding command's
    POD_ERR_BUSY,       // transport or client busy
    POD_ERR_TIMEOUT,    // no valid response after all attempts
    POD_ERR_MISMATCH,   // response differs from what was expected (bring-up checks)
} pod_status_t;

const char *pod_status_str(pod_status_t status);

// Header word: marker[31:24] | payload_length[23:16] | tag[15:8] | cmd_rsp[7:0]
typedef struct {
    uint8_t marker;
    uint8_t len_words;  // payload length in 32-bit words
    uint8_t tag;
    uint8_t code;       // command code (handheld -> pod) or response code (pod -> handheld)
} pod_hdr_t;

static inline uint32_t pod_hdr_pack(uint8_t code, uint8_t tag, uint8_t len_words) {
    return ((uint32_t)POD_MARKER << 24) | ((uint32_t)len_words << 16) | ((uint32_t)tag << 8) |
           (uint32_t)code;
}

static inline pod_hdr_t pod_hdr_unpack(uint32_t word) {
    pod_hdr_t h = {
        .marker = (uint8_t)(word >> 24),
        .len_words = (uint8_t)(word >> 16),
        .tag = (uint8_t)(word >> 8),
        .code = (uint8_t)word,
    };
    return h;
}

// Total message size for a payload of len_words words.
static inline size_t pod_msg_words(uint8_t len_words) {
    return (size_t)len_words + POD_MSG_OVERHEAD_WORDS;
}

// CRC-32/MPEG-2 of n words from init 0xFFFFFFFF (crc32_mpeg2_words or the STM32 CRC unit).
typedef uint32_t (*pod_crc_fn)(const uint32_t *words, size_t n);

// Build a message in buf (at least pod_msg_words(len_words) words): header, payload copied from
// payload (may be NULL when len_words == 0, or == buf + 1 to encode in place), CRC.
// Returns the message length in words, or 0 if len_words > POD_MAX_PAYLOAD_WORDS.
size_t pod_msg_encode(uint32_t *buf, uint8_t code, uint8_t tag, const uint32_t *payload,
                      uint8_t len_words, pod_crc_fn crc);

// Rewrite the tag of an encoded message in place and recompute its CRC (used for retries).
void pod_msg_retag(uint32_t *buf, uint8_t tag, pod_crc_fn crc);

// Validate a received frame of nbytes bytes (everything between two line-idle events).
// Checks, in order: length >= 8, marker, payload_length <= 32, nbytes == (len + 2) * 4, CRC.
// On POD_OK, *hdr holds the header and the payload is buf[1 .. hdr->len_words].
pod_status_t pod_msg_decode(const uint32_t *buf, size_t nbytes, pod_crc_fn crc, pod_hdr_t *hdr);

#endif  // POD_LINK_H
