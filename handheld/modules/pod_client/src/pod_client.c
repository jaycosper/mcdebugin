#include "pod_client.h"

#include <string.h>

void pod_client_init(pod_client_t *c, const pod_transport_t *transport, pod_crc_fn crc,
                     const pod_client_config_t *cfg) {
    memset(c, 0, sizeof *c);
    c->transport = transport;
    c->crc = crc;
    if (cfg != NULL) {
        c->cfg = *cfg;
    } else {
        c->cfg.timeout_us = POD_CLIENT_DEFAULT_TIMEOUT_US;
        c->cfg.max_attempts = POD_CLIENT_DEFAULT_ATTEMPTS;
    }
    if (c->cfg.max_attempts == 0) {
        c->cfg.max_attempts = 1;
    }
}

// Send the message in c->tx with a fresh tag. A refused send still starts the time-out, so the
// next attempt happens naturally.
static bool send_attempt(pod_client_t *c) {
    const pod_transport_t *t = c->transport;
    c->tag = c->next_tag++;
    pod_msg_retag(c->tx, c->tag, c->crc);
    t->flush_rx(t->ctx);  // anything still queued belongs to an earlier attempt
    c->attempts++;
    c->sent_at_us = t->now_us(t->ctx);
    if (!t->send(t->ctx, c->tx, c->tx_words)) {
        c->stats.send_busy++;
        return false;
    }
    c->stats.sends++;
    return true;
}

pod_result_t pod_client_start(pod_client_t *c, uint8_t code, const uint32_t *payload,
                              uint8_t len_words) {
    if (c->busy) {
        return POD_RES_BUSY;
    }
    c->tx_words = pod_msg_encode(c->tx, code, 0, payload, len_words, c->crc);
    if (c->tx_words == 0) {
        return POD_RES_ARG;
    }
    c->attempts = 0;
    if (!send_attempt(c)) {
        return POD_RES_BUSY;
    }
    c->busy = true;
    c->stats.commands++;
    return POD_RES_OK;
}

static void count_rx_error(pod_client_stats_t *s, pod_result_t st) {
    switch (st) {
        case POD_RES_SHORT: s->rx_short++; break;
        case POD_RES_MARKER: s->rx_marker++; break;
        case POD_RES_LENGTH: s->rx_length++; break;
        case POD_RES_FRAMING: s->rx_framing++; break;
        case POD_RES_CRC: s->rx_crc++; break;
        default: break;
    }
}

pod_result_t pod_client_poll(pod_client_t *c, pod_response_t *rsp) {
    const pod_transport_t *t = c->transport;
    size_t n;
    while ((n = t->receive(t->ctx, c->rx, sizeof c->rx)) != 0) {
        c->stats.rx_frames++;
        pod_hdr_t h;
        pod_result_t st = pod_msg_decode(c->rx, n, c->crc, &h);
        if (st != POD_RES_OK) {
            count_rx_error(&c->stats, st);
            continue;
        }
        if (!c->busy) {
            c->stats.rx_unexpected++;
            continue;
        }
        if (h.tag != c->tag) {
            c->stats.rx_stale++;
            continue;
        }
        rsp->code = h.code;
        rsp->tag = h.tag;
        rsp->len_words = h.len_words;
        memcpy(rsp->payload, c->rx + 1, (size_t)h.len_words * sizeof(uint32_t));
        c->busy = false;
        c->stats.ok++;
        return POD_RES_OK;
    }

    if (!c->busy) {
        return POD_RES_ARG;
    }
    if ((uint32_t)(t->now_us(t->ctx) - c->sent_at_us) < c->cfg.timeout_us) {
        return POD_RES_PENDING;
    }
    c->stats.timeouts++;
    if (c->attempts >= c->cfg.max_attempts) {
        c->busy = false;
        c->stats.failed++;
        return POD_RES_TIMEOUT;
    }
    c->stats.retries++;
    send_attempt(c);
    return POD_RES_PENDING;
}

pod_result_t pod_client_transact(pod_client_t *c, uint8_t code, const uint32_t *payload,
                                 uint8_t len_words, pod_response_t *rsp) {
    pod_result_t st = pod_client_start(c, code, payload, len_words);
    if (st != POD_RES_OK) {
        return st;
    }
    do {
        st = pod_client_poll(c, rsp);
    } while (st == POD_RES_PENDING);
    return st;
}
