#include "pod_bringup.h"

#include <string.h>

// docs/pod-link-protocol.md §2
static const uint32_t kVector1[] = {0xA5000001u};
static const uint32_t kVector2[] = {0xA5020701u, 0x12345678u, 0xDEADBEEFu};
#define VECTOR1_CRC 0x2F526D92u
#define VECTOR2_CRC 0x22589D85u

bool pod_bringup_crc_selftest(pod_crc_fn crc) {
    return crc(kVector1, 1) == VECTOR1_CRC && crc(kVector2, 3) == VECTOR2_CRC;
}

pod_status_t pod_bringup_echo(pod_client_t *c, uint8_t code, const uint32_t *payload,
                              uint8_t len_words) {
    pod_response_t rsp;
    pod_status_t st = pod_client_transact(c, code, payload, len_words, &rsp);
    if (st != POD_OK) {
        return st;
    }
    if (rsp.code != code || rsp.len_words != len_words ||
        (len_words != 0 && memcmp(rsp.payload, payload, (size_t)len_words * 4u) != 0)) {
        return POD_ERR_MISMATCH;
    }
    return POD_OK;
}

pod_status_t pod_bringup_echo_vectors(pod_client_t *c) {
    pod_status_t st = pod_bringup_echo(c, 0x01, NULL, 0);
    if (st != POD_OK) {
        return st;
    }
    return pod_bringup_echo(c, 0x01, &kVector2[1], 2);
}

static uint32_t xorshift32(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

void pod_bringup_random(pod_client_t *c, uint32_t rounds, uint32_t *seed,
                        pod_bringup_stats_t *stats) {
    uint32_t payload[POD_MAX_PAYLOAD_WORDS];
    for (uint32_t r = 0; r < rounds; r++) {
        uint32_t x = xorshift32(seed);
        uint8_t len = (uint8_t)(x % (POD_MAX_PAYLOAD_WORDS + 1u));
        uint8_t code = (uint8_t)(x >> 8);
        for (uint8_t i = 0; i < len; i++) {
            payload[i] = xorshift32(seed);
        }
        stats->rounds++;
        switch (pod_bringup_echo(c, code, payload, len)) {
            case POD_OK: stats->ok++; break;
            case POD_ERR_MISMATCH: stats->mismatches++; break;
            case POD_ERR_TIMEOUT: stats->timeouts++; break;
            default: stats->other_errors++; break;
        }
    }
}

const char *pod_fault_str(pod_fault_t fault) {
    switch (fault) {
        case POD_FAULT_BAD_CRC: return "bad crc";
        case POD_FAULT_BAD_MARKER: return "bad marker";
        case POD_FAULT_BAD_LENGTH: return "bad length";
        case POD_FAULT_TRUNCATED: return "truncated";
        case POD_FAULT_COUNT: break;
    }
    return "?";
}

pod_status_t pod_bringup_fault(pod_client_t *c, pod_fault_t fault, uint32_t wait_us) {
    const pod_transport_t *t = c->transport;
    static const uint32_t payload[4] = {0x11111111u, 0x22222222u, 0x33333333u, 0x44444444u};
    uint32_t msg[POD_MSG_MAX_WORDS];
    size_t n = pod_msg_encode(msg, 0x7E, 0xEE, payload, 4, c->crc);

    switch (fault) {
        case POD_FAULT_BAD_CRC: msg[n - 1] ^= 1u; break;
        case POD_FAULT_BAD_MARKER:
            msg[0] = (msg[0] & 0x00FFFFFFu) | 0x5A000000u;
            msg[n - 1] = c->crc(msg, n - 1);
            break;
        case POD_FAULT_BAD_LENGTH:
            msg[0] = (msg[0] & 0xFF00FFFFu) | (33u << 16);
            msg[n - 1] = c->crc(msg, n - 1);
            break;
        case POD_FAULT_TRUNCATED: n = n / 2; break;
        case POD_FAULT_COUNT: return POD_ERR_ARG;
    }

    t->flush_rx(t->ctx);
    if (!t->send(t->ctx, msg, n)) {
        return POD_ERR_BUSY;
    }
    uint32_t start = t->now_us(t->ctx);
    uint32_t rx[POD_MSG_MAX_WORDS + 1];
    while ((uint32_t)(t->now_us(t->ctx) - start) < wait_us) {
        if (t->receive(t->ctx, rx, sizeof rx) != 0) {
            return POD_ERR_MISMATCH;  // the pod must stay silent
        }
    }
    return pod_bringup_echo(c, 0x01, payload, 4);
}
