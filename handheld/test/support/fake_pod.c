#include "fake_pod.h"

#include <string.h>

#include "crc32_mpeg2.h"

// The queue is kept in arrival order (ready_at_us), like bytes on a UART line.
static void enqueue(fake_pod_t *p, const uint32_t *words, size_t nbytes, uint32_t ready_at) {
    if (p->q_count == FAKE_POD_QUEUE) {
        return;  // a real UART would overrun; the tests never get here
    }
    unsigned i = p->q_count;
    while (i > 0 && (int32_t)(p->queue[i - 1].ready_at_us - ready_at) > 0) {
        p->queue[i] = p->queue[i - 1];
        i--;
    }
    fake_pod_frame_t *f = &p->queue[i];
    f->nbytes = nbytes;
    memcpy(f->words, words, (nbytes + 3) / 4 * sizeof(uint32_t));
    f->ready_at_us = ready_at;
    p->q_count++;
}

static void dequeue(fake_pod_t *p) {
    p->q_count--;
    memmove(&p->queue[0], &p->queue[1], p->q_count * sizeof p->queue[0]);
}

// ---- Command model (docs/pod-commands.md v0.1, check order as in pod_cmd.sv) ----

static size_t error_rsp(uint32_t *rsp, const pod_hdr_t *h, uint8_t err, uint8_t detail) {
    const uint32_t w = (uint32_t)err | ((uint32_t)detail << 8);
    return pod_msg_encode(rsp, (uint8_t)(h->code | POD_RSP_ERROR_FLAG), h->tag, &w, 1,
                          crc32_mpeg2_words);
}

static size_t ok_rsp(uint32_t *rsp, const pod_hdr_t *h, const uint32_t *w, uint8_t len) {
    return pod_msg_encode(rsp, h->code, h->tag, w, len, crc32_mpeg2_words);
}

static bool is_later(uint8_t code) {
    switch (code) {
        case POD_CMD_GET_IDLE:
        case POD_CMD_SET_IDLE:
        case POD_CMD_GET_PINS:
        case POD_CMD_RAM_TEST:
        case POD_CMD_ROM_CRC:
        case POD_CMD_READ_LOOP:
        case POD_CMD_WRITE_LOOP:
        case POD_CMD_GET_TEST_STATUS:
        case POD_CMD_STOP_TEST:
        case POD_CMD_GET_TEST_ERRORS:
        case POD_CMD_PIN_SHORT_TEST:
        case POD_CMD_SIG_CONFIG:
        case POD_CMD_GET_SIGNATURE: return true;
        default: return false;
    }
}

// Expected command payload length, or -1 for unknown codes. WRITE: minimum (2).
static int expected_len(uint8_t code) {
    switch (code) {
        case POD_CMD_GET_STATUS:
        case POD_CMD_GET_MODE:
        case POD_CMD_GET_CLOCK:
        case POD_CMD_GET_CLOCK_CFG:
        case POD_CMD_GET_BUS: return 0;
        case POD_CMD_SET_MODE:
        case POD_CMD_SET_BUS: return 1;
        case POD_CMD_READ:
        case POD_CMD_WRITE: return 2;
        case POD_CMD_SET_CLOCK_CFG:
        case POD_CMD_FILL: return 3;
        default: return -1;
    }
}

static size_t execute(fake_pod_t *p, const pod_hdr_t *h, const uint32_t *cw, uint32_t *rsp) {
    uint8_t code = h->code;
    uint8_t len = h->len_words;
    if (code == POD_CMD_ECHO) {
        return ok_rsp(rsp, h, cw, len);
    }
    int exp = expected_len(code);
    if (exp < 0) {
        return error_rsp(rsp, h, is_later(code) ? POD_ERR_NOT_IMPL : POD_ERR_UNKNOWN_CMD, 0);
    }
    if (code == POD_CMD_WRITE ? len < exp : len != exp) {
        return error_rsp(rsp, h, POD_ERR_BAD_LENGTH, 0);
    }
    bool is_bus = code == POD_CMD_READ || code == POD_CMD_WRITE || code == POD_CMD_FILL;
    uint32_t w[POD_MAX_PAYLOAD_WORDS] = {0};
    if (is_bus) {
        if (p->mode != POD_MODE_TEST) {
            return error_rsp(rsp, h, POD_ERR_WRONG_MODE, 0);
        }
        uint8_t space = (uint8_t)((cw[0] >> 16) & 3u);
        if (space == 3u || (code != POD_CMD_READ && space == POD_SPACE_M1)) {
            return error_rsp(rsp, h, POD_ERR_BAD_PARAM, 0);
        }
        uint32_t n = code == POD_CMD_FILL ? cw[1] : (cw[1] & 0xFFFFu);
        if (n == 0 || (code == POD_CMD_FILL ? n > 65536u : n > POD_MAX_RW_BYTES)) {
            return error_rsp(rsp, h, POD_ERR_BAD_PARAM, 1);
        }
        if (code == POD_CMD_WRITE && len != 2u + (n + 3u) / 4u) {
            return error_rsp(rsp, h, POD_ERR_BAD_LENGTH, 0);
        }
        uint16_t addr = (uint16_t)cw[0];
        bool fixed = (cw[0] & (1u << 20)) != 0;
        uint8_t *mem = space == POD_SPACE_IO ? p->io : p->mem;
        const uint8_t *src = (const uint8_t *)&cw[2];
        uint8_t *dst = (uint8_t *)&w[1];
        for (uint32_t i = 0; i < n; i++) {
            uint16_t a = fixed ? addr : (uint16_t)(addr + i);
            if (code == POD_CMD_READ) {
                dst[i] = mem[a];
            } else {
                mem[a] = code == POD_CMD_WRITE ? src[i] : (uint8_t)cw[2];
            }
        }
        w[0] = POD_BS_INTERNAL;  // no target clock in the model
        uint8_t rlen = code == POD_CMD_READ ? (uint8_t)(1u + (n + 3u) / 4u) : 1u;
        return ok_rsp(rsp, h, w, rlen);
    }
    switch (code) {
        case POD_CMD_GET_STATUS:
            w[0] = 1u | (0u << 8) | (1u << 16) | (0u << 24);  // Z80, firmware 0.1.0
            w[1] = 0;
            w[2] = p->mode | POD_ST_CLK_INTERNAL;
            w[3] = (p->rx_crc_errors & 0xFFu);
            return ok_rsp(rsp, h, w, 4);
        case POD_CMD_GET_MODE: w[0] = p->mode; return ok_rsp(rsp, h, w, 1);
        case POD_CMD_SET_MODE: {
            uint32_t m = cw[0] & 0xFu;
            if (m == POD_MODE_RUN) return error_rsp(rsp, h, POD_ERR_NOT_IMPL, 0);
            if (m > POD_MODE_STOP) return error_rsp(rsp, h, POD_ERR_BAD_PARAM, 0);
            p->mode = (uint8_t)m;
            w[0] = m;
            return ok_rsp(rsp, h, w, 1);
        }
        case POD_CMD_GET_CLOCK:
            w[0] = POD_CLK_ON_INTERNAL;
            w[6] = 125000000u;
            return ok_rsp(rsp, h, w, 7);
        case POD_CMD_GET_CLOCK_CFG:
            memcpy(w, p->clock_cfg, sizeof p->clock_cfg);
            return ok_rsp(rsp, h, w, 3);
        case POD_CMD_SET_CLOCK_CFG:
            if ((cw[0] & 3u) == 3u) return error_rsp(rsp, h, POD_ERR_BAD_PARAM, 0);
            p->clock_cfg[0] = cw[0] & 3u;
            p->clock_cfg[1] = cw[1];
            p->clock_cfg[2] = cw[2] & 0xFFFFFFu;
            return ok_rsp(rsp, h, w, 0);
        case POD_CMD_GET_BUS: w[0] = p->bus_cfg; return ok_rsp(rsp, h, w, 1);
        case POD_CMD_SET_BUS: p->bus_cfg = cw[0] & 0xFFFFFFu; return ok_rsp(rsp, h, w, 0);
        default: return error_rsp(rsp, h, POD_ERR_UNKNOWN_CMD, 0);
    }
}

static bool fake_send(void *ctx, const uint32_t *words, size_t nwords) {
    fake_pod_t *p = ctx;
    if (p->refuse_sends) {
        p->refuse_sends--;
        return false;
    }
    size_t nbytes = nwords * 4;
    p->last_rx_bytes = nbytes;
    memcpy(p->last_rx, words, nbytes);

    if (p->drop_commands) {
        p->drop_commands--;
        return true;
    }

    // The pod's receive path: frame ends at line idle, so a message shorter than its header
    // says is cut short and dropped, exactly like bad markers and lengths.
    pod_hdr_t h;
    pod_result_t st = pod_msg_decode(words, nbytes, crc32_mpeg2_words, &h);
    if (st == POD_RES_CRC) {
        p->rx_crc_errors++;
        return true;
    }
    if (st != POD_RES_OK) {
        p->rx_dropped++;
        return true;
    }
    p->rx_good++;

    uint32_t rsp[POD_MSG_MAX_WORDS];
    size_t n = execute(p, &h, words + 1, rsp);
    uint32_t ready = p->now + p->response_delay_us;

    if (p->stale_responses) {
        p->stale_responses--;
        uint32_t stale[POD_MSG_MAX_WORDS];
        memcpy(stale, rsp, n * sizeof(uint32_t));
        pod_msg_retag(stale, (uint8_t)(h.tag - 1), crc32_mpeg2_words);
        enqueue(p, stale, n * 4, ready);
    }
    p->last_tag_seen = h.tag;

    if (p->drop_responses) {
        p->drop_responses--;
        return true;
    }
    if (p->rewrite_response && h.len_words > 0) {
        p->rewrite_response--;
        rsp[1] ^= p->rewrite_xor;
        rsp[n - 1] = crc32_mpeg2_words(rsp, n - 1);
    }
    if (p->corrupt_responses) {
        p->corrupt_responses--;
        rsp[0] ^= 0x00000100u;  // flip a tag bit after the CRC was computed
    }
    enqueue(p, rsp, n * 4, ready);
    return true;
}

static size_t fake_receive(void *ctx, uint32_t *buf, size_t max_bytes) {
    fake_pod_t *p = ctx;
    if (p->q_count == 0) {
        return 0;
    }
    const fake_pod_frame_t *f = &p->queue[0];
    if ((int32_t)(p->now - f->ready_at_us) < 0) {
        return 0;
    }
    size_t n = f->nbytes;
    memcpy(buf, f->words, n < max_bytes ? n : max_bytes);
    dequeue(p);
    return n;
}

static void fake_flush_rx(void *ctx) {
    fake_pod_t *p = ctx;
    // Only frames that have already arrived are flushed; ones still "in flight" arrive later.
    while (p->q_count && (int32_t)(p->now - p->queue[0].ready_at_us) >= 0) {
        dequeue(p);
    }
}

static uint32_t fake_now_us(void *ctx) {
    fake_pod_t *p = ctx;
    p->now += p->tick_us;
    return p->now;
}

void fake_pod_init(fake_pod_t *p) {
    memset(p, 0, sizeof *p);
    memset(p->mem, 0xFF, sizeof p->mem);  // like the dev kit: reads return 0xFF until written
    memset(p->io, 0xFF, sizeof p->io);
    p->mode = POD_MODE_TEST;
    p->clock_cfg[0] = POD_CLK_AUTO;
    p->clock_cfg[1] = 0x10624DD3u;  // 4 MHz
    p->clock_cfg[2] = 1250u;
    p->bus_cfg = 1024u;
    p->tick_us = 1;
    p->response_delay_us = 20;
    p->transport = (pod_transport_t){
        .ctx = p,
        .send = fake_send,
        .receive = fake_receive,
        .flush_rx = fake_flush_rx,
        .now_us = fake_now_us,
    };
}

void fake_pod_inject_frame(fake_pod_t *p, const uint32_t *words, size_t nbytes) {
    enqueue(p, words, nbytes, p->now);
}
