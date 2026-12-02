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

// ---- Target memory with faults ----

static uint8_t *space_mem(fake_pod_t *p, uint8_t space) {
    return space == POD_SPACE_IO ? p->io : p->mem;
}

static uint8_t bus_read(fake_pod_t *p, uint8_t space, uint16_t addr) {
    addr &= p->addr_mask;
    uint8_t v = space_mem(p, space)[addr];
    if (p->flaky && addr == p->flaky_addr) {
        v ^= ++p->flaky_count;
    }
    return (uint8_t)((v & ~p->stuck0) | p->stuck1);
}

static void bus_write(fake_pod_t *p, uint8_t space, uint16_t addr, uint8_t v) {
    space_mem(p, space)[addr & p->addr_mask] = v;
}

// ---- Background test engine (pod_test.sv, one bus cycle per step, no pipeline) ----

enum { SUB_WALK0, SUB_WALK1, SUB_RNDW, SUB_RNDR, SUB_END };

static uint32_t xorshift32(uint32_t x) {
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return x;
}

static uint32_t nz(uint32_t x) { return x == 0 ? 1u : x; }

static uint8_t first_sub(uint8_t t) {
    if (t & 1u) return SUB_WALK0;
    if (t & 2u) return SUB_WALK1;
    if (t & 4u) return SUB_RNDW;
    return SUB_END;
}

static uint8_t next_sub(uint8_t s, uint8_t t) {
    switch (s) {
        case SUB_WALK0: return (t & 2u) ? SUB_WALK1 : (t & 4u) ? SUB_RNDW : SUB_END;
        case SUB_WALK1: return (t & 4u) ? SUB_RNDW : SUB_END;
        case SUB_RNDW: return SUB_RNDR;
        default: return SUB_END;
    }
}

static void test_error(fake_pod_t *p, uint16_t addr, uint8_t exp, uint8_t act) {
    fake_pod_test_t *t = &p->test;
    uint32_t w = (uint32_t)addr | ((uint32_t)exp << 16) | ((uint32_t)act << 24);
    if (t->err_count != 0xFFFFFFFFu) t->err_count++;
    if (t->err_count == 1) t->first_err = w;
    t->last_err = w;
    if (t->log_count < FAKE_POD_LOG_DEPTH) t->log[t->log_count++] = w;
    if (t->stop_on_err) {
        t->err_stopped = true;
        t->busy = false;
        t->done = false;
    }
}

static void test_pass_end(fake_pod_t *p, bool crc) {
    fake_pod_test_t *t = &p->test;
    if (crc) {
        t->crc_last = t->crc;
        t->crc = CRC32_MPEG2_INIT;
        if (t->passes_done == 0) {
            t->crc_first = t->crc_last;
        } else if (t->crc_last != t->crc_first) {
            t->crc_changed = true;
        }
    }
    t->passes_done++;
    t->iss_pass++;
    if (t->passes != 0 && t->iss_pass == t->passes) {
        t->busy = false;
        t->done = true;
    }
}

// One bus cycle of the running test.
static void test_step(fake_pod_t *p) {
    fake_pod_test_t *t = &p->test;
    uint16_t addr = t->fixed ? t->base : (uint16_t)(t->base + t->idx);
    bool end_sweep = t->idx == t->count - 1u;
    bool addr_step = true;

    if (t->kind == 1) {  // RAM
        uint8_t pat = 0;
        switch (t->sub) {
            case SUB_WALK0:
            case SUB_WALK1:
                pat = (uint8_t)(1u << t->bitn);
                if (t->sub == SUB_WALK0) pat = (uint8_t)~pat;
                if (!t->rw) {
                    bus_write(p, t->space, addr, pat);
                } else {
                    uint8_t v = bus_read(p, t->space, addr);
                    if (v != pat) test_error(p, addr, pat, v);
                }
                addr_step = t->rw && t->bitn == 7;
                if (t->rw) t->bitn = (uint8_t)((t->bitn + 1u) & 7u);
                t->rw = !t->rw;
                break;
            case SUB_RNDW:
                bus_write(p, t->space, addr, (uint8_t)t->rng);
                t->rng = xorshift32(t->rng);
                break;
            default: {  // SUB_RNDR
                uint8_t v = bus_read(p, t->space, addr);
                if (v != (uint8_t)t->rng) test_error(p, addr, (uint8_t)t->rng, v);
                t->rng = xorshift32(t->rng);
                break;
            }
        }
        if (addr_step) {
            if (!end_sweep) {
                t->idx++;
            } else {
                t->idx = 0;
                uint8_t ns = next_sub(t->sub, t->ram_tests);
                uint32_t seed_cur = t->seed + t->iss_pass;
                if (ns == SUB_END) {
                    t->sub = first_sub(t->ram_tests);
                    t->rng = nz(seed_cur + 1u);
                    test_pass_end(p, false);
                } else {
                    t->sub = ns;
                    t->rng = nz(seed_cur);
                }
            }
        }
        return;
    }

    if (t->kind == 4) {  // write loop
        uint8_t v = (t->walt && (t->iss_pass & 1u)) ? (uint8_t)~t->wvalue : t->wvalue;
        bus_write(p, t->space, addr, v);
    } else {  // ROM CRC, read loop
        t->crc = crc32_mpeg2_update_byte(t->crc, bus_read(p, t->space, addr));
    }
    if (!end_sweep) {
        t->idx++;
    } else {
        t->idx = 0;
        test_pass_end(p, t->kind != 4);
    }
}

void fake_pod_run_test(fake_pod_t *p, unsigned n) {
    while (n-- && p->test.busy) {
        test_step(p);
    }
}

static void test_start(fake_pod_t *p, uint8_t code, const uint32_t *cw) {
    fake_pod_test_t *t = &p->test;
    memset(t, 0, sizeof *t);
    t->base = (uint16_t)cw[0];
    if (code == POD_CMD_RAM_TEST || code == POD_CMD_ROM_CRC) {
        t->kind = code == POD_CMD_RAM_TEST ? 1 : 2;
        t->count = (cw[1] & 0xFFFFu) - (cw[0] & 0xFFFFu) + 1u;
        t->space = POD_SPACE_MEM;
        t->passes = (uint16_t)(code == POD_CMD_RAM_TEST ? cw[3] : cw[2]);
    } else {
        t->kind = code == POD_CMD_READ_LOOP ? 3 : 4;
        t->count = cw[1];
        t->space = (uint8_t)((cw[0] >> 16) & 3u);
        t->fixed = (cw[0] & (1u << 20)) != 0;
        t->passes = (uint16_t)cw[2];
    }
    if (code == POD_CMD_RAM_TEST) {
        t->ram_tests = (uint8_t)(cw[2] & 7u);
        t->stop_on_err = (cw[2] & (1u << 8)) != 0;
        t->seed = cw[4];
    }
    if (code == POD_CMD_WRITE_LOOP) {
        t->wvalue = (uint8_t)cw[3];
        t->walt = (cw[3] & (1u << 8)) != 0;
    }
    t->sub = first_sub(t->ram_tests);
    t->rng = nz(t->seed);
    t->crc = CRC32_MPEG2_INIT;
    t->busy = true;
}

static void test_status_words(const fake_pod_t *p, uint32_t *w) {
    const fake_pod_test_t *t = &p->test;
    w[0] = t->kind | (t->busy ? 1u << 4 : 0u) | (t->done ? 1u << 5 : 0u) |
           (t->err_stopped ? 1u << 6 : 0u) | (t->crc_changed ? 1u << 7 : 0u);
    w[1] = t->passes_done;
    w[2] = t->err_count;
    w[3] = t->first_err;
    w[4] = t->last_err;
    w[5] = t->crc_last;
    w[6] = t->crc_first;
    w[7] = POD_BS_INTERNAL;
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
        case POD_CMD_GET_BUS:
        case POD_CMD_GET_TEST_STATUS:
        case POD_CMD_STOP_TEST:
        case POD_CMD_GET_TEST_ERRORS: return 0;
        case POD_CMD_SET_MODE:
        case POD_CMD_SET_BUS: return 1;
        case POD_CMD_READ:
        case POD_CMD_WRITE: return 2;
        case POD_CMD_SET_CLOCK_CFG:
        case POD_CMD_FILL:
        case POD_CMD_ROM_CRC:
        case POD_CMD_READ_LOOP: return 3;
        case POD_CMD_WRITE_LOOP: return 4;
        case POD_CMD_RAM_TEST: return 5;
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
    bool is_test = code == POD_CMD_RAM_TEST || code == POD_CMD_ROM_CRC ||
                   code == POD_CMD_READ_LOOP || code == POD_CMD_WRITE_LOOP;
    bool uses_ba = is_bus || code == POD_CMD_READ_LOOP || code == POD_CMD_WRITE_LOOP;
    bool ba_write = code == POD_CMD_WRITE || code == POD_CMD_FILL || code == POD_CMD_WRITE_LOOP;
    bool cnt17 = code == POD_CMD_FILL || code == POD_CMD_READ_LOOP || code == POD_CMD_WRITE_LOOP;
    uint32_t w[POD_MAX_PAYLOAD_WORDS] = {0};
    if ((is_bus || is_test) && p->mode != POD_MODE_TEST) {
        return error_rsp(rsp, h, POD_ERR_WRONG_MODE, 0);
    }
    if ((is_bus || is_test || code == POD_CMD_SET_MODE) && p->test.busy) {
        return error_rsp(rsp, h, POD_ERR_BUSY, 0);
    }
    if (uses_ba) {
        uint8_t space = (uint8_t)((cw[0] >> 16) & 3u);
        if (space == 3u || (ba_write && space == POD_SPACE_M1)) {
            return error_rsp(rsp, h, POD_ERR_BAD_PARAM, 0);
        }
        uint32_t n = cnt17 ? cw[1] : (cw[1] & 0xFFFFu);
        if (n == 0 || (cnt17 ? n > 65536u : n > POD_MAX_RW_BYTES)) {
            return error_rsp(rsp, h, POD_ERR_BAD_PARAM, 1);
        }
    }
    if ((code == POD_CMD_RAM_TEST || code == POD_CMD_ROM_CRC) &&
        (cw[1] & 0xFFFFu) < (cw[0] & 0xFFFFu)) {
        return error_rsp(rsp, h, POD_ERR_BAD_PARAM, 1);
    }
    if (code == POD_CMD_RAM_TEST && (cw[2] & 7u) == 0) {
        return error_rsp(rsp, h, POD_ERR_BAD_PARAM, 2);
    }
    if (is_test) {
        test_start(p, code, cw);
        return ok_rsp(rsp, h, w, 0);
    }
    if (is_bus) {
        uint8_t space = (uint8_t)((cw[0] >> 16) & 3u);
        uint32_t n = code == POD_CMD_FILL ? cw[1] : (cw[1] & 0xFFFFu);
        if (code == POD_CMD_WRITE && len != 2u + (n + 3u) / 4u) {
            return error_rsp(rsp, h, POD_ERR_BAD_LENGTH, 0);
        }
        uint16_t addr = (uint16_t)cw[0];
        bool fixed = (cw[0] & (1u << 20)) != 0;
        const uint8_t *src = (const uint8_t *)&cw[2];
        uint8_t *dst = (uint8_t *)&w[1];
        for (uint32_t i = 0; i < n; i++) {
            uint16_t a = fixed ? addr : (uint16_t)(addr + i);
            if (code == POD_CMD_READ) {
                dst[i] = bus_read(p, space, a);
            } else {
                bus_write(p, space, a, code == POD_CMD_WRITE ? src[i] : (uint8_t)cw[2]);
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
            w[2] = p->mode | POD_ST_CLK_INTERNAL | (p->test.busy ? POD_ST_TEST_RUNNING : 0u);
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
        case POD_CMD_STOP_TEST:
            if (p->test.busy) {
                p->test.busy = false;
                p->test.done = false;
            }
            test_status_words(p, w);
            return ok_rsp(rsp, h, w, 8);
        case POD_CMD_GET_TEST_STATUS: test_status_words(p, w); return ok_rsp(rsp, h, w, 8);
        case POD_CMD_GET_TEST_ERRORS:
            memcpy(w, p->test.log, p->test.log_count * sizeof(uint32_t));
            return ok_rsp(rsp, h, w, (uint8_t)p->test.log_count);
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
    fake_pod_run_test(p, p->tick_us * p->test_cycles_per_us);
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
    p->addr_mask = 0xFFFFu;
    p->test_cycles_per_us = 1;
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
