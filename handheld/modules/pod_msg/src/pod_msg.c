#include "pod_msg.h"

#include <string.h>

const char *pod_result_str(pod_result_t result) {
    switch (result) {
        case POD_RES_OK: return "ok";
        case POD_RES_PENDING: return "pending";
        case POD_RES_ARG: return "bad argument";
        case POD_RES_SHORT: return "short frame";
        case POD_RES_MARKER: return "bad marker";
        case POD_RES_LENGTH: return "bad length";
        case POD_RES_FRAMING: return "framing";
        case POD_RES_CRC: return "crc";
        case POD_RES_TAG: return "tag mismatch";
        case POD_RES_BUSY: return "busy";
        case POD_RES_TIMEOUT: return "timeout";
        case POD_RES_MISMATCH: return "mismatch";
        case POD_RES_POD_ERROR: return "pod error";
        case POD_RES_BAD_RESPONSE: return "bad response";
    }
    return "?";
}

size_t pod_msg_encode(uint32_t *buf, uint8_t code, uint8_t tag, const uint32_t *payload,
                      uint8_t len_words, pod_crc_fn crc) {
    if (len_words > POD_MAX_PAYLOAD_WORDS) {
        return 0;
    }
    buf[0] = pod_hdr_pack(code, tag, len_words);
    if (len_words != 0 && payload != buf + 1) {
        memmove(buf + 1, payload, (size_t)len_words * sizeof(uint32_t));
    }
    buf[1 + len_words] = crc(buf, 1u + len_words);
    return pod_msg_words(len_words);
}

void pod_msg_retag(uint32_t *buf, uint8_t tag, pod_crc_fn crc) {
    uint8_t len = (uint8_t)(buf[0] >> 16);
    buf[0] = (buf[0] & ~0x0000FF00u) | ((uint32_t)tag << 8);
    buf[1 + len] = crc(buf, 1u + len);
}

pod_result_t pod_msg_decode(const uint32_t *buf, size_t nbytes, pod_crc_fn crc, pod_hdr_t *hdr) {
    if (nbytes < POD_MSG_MIN_BYTES) {
        return POD_RES_SHORT;
    }
    pod_hdr_t h = pod_hdr_unpack(buf[0]);
    if (h.marker != POD_MARKER) {
        return POD_RES_MARKER;
    }
    if (h.len_words > POD_MAX_PAYLOAD_WORDS) {
        return POD_RES_LENGTH;
    }
    if (nbytes != pod_msg_words(h.len_words) * 4u) {
        return POD_RES_FRAMING;
    }
    if (crc(buf, 1u + h.len_words) != buf[1 + h.len_words]) {
        return POD_RES_CRC;
    }
    *hdr = h;
    return POD_RES_OK;
}
