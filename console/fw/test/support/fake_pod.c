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

// GET_PINS activity of a bus cycle: the address lines that changed, the data bus (driven or
// read during the cycle) and the strobes the cycle pulses. The pod's 1 s window is not modelled.
static void bus_activity(fake_pod_t *p, uint8_t space, uint16_t addr, bool wr) {
    p->pin_act |= (uint32_t)(uint16_t)(p->last_addr ^ addr) | (0xFFu << 16) |
                  (space == POD_SPACE_IO ? POD_PIN_IORQ : POD_PIN_MREQ) |
                  (wr ? POD_PIN_WR : POD_PIN_RD);
    p->last_addr = addr;
}

static uint8_t bus_read(fake_pod_t *p, uint8_t space, uint16_t addr) {
    bus_activity(p, space, addr, false);
    addr &= p->addr_mask;
    uint8_t v = space_mem(p, space)[addr];
    if (p->flaky && addr == p->flaky_addr) {
        v ^= ++p->flaky_count;
    }
    return (uint8_t)((v & ~p->stuck0) | p->stuck1);
}

static void bus_write(fake_pod_t *p, uint8_t space, uint16_t addr, uint8_t v) {
    bus_activity(p, space, addr, true);
    space_mem(p, space)[addr & p->addr_mask] = v;
}

// ---- Probe and signature analysis (pod_sig.sv) ----

static bool probe_level(const fake_pod_t *p, uint16_t addr, uint8_t data) {
    switch (p->probe_src) {
        case FAKE_PROBE_HIGH: return true;
        case FAKE_PROBE_DATA: return ((data >> (p->probe_bit & 7u)) & 1u) != 0;
        case FAKE_PROBE_ADDR: return ((addr >> (p->probe_bit & 15u)) & 1u) != 0;
        default: return false;
    }
}

static void sig_close(fake_pod_sig_t *s) {
    s->stable = s->valid && s->lfsr == s->sig_last;
    s->valid = true;
    s->sig_last = s->lfsr;
    s->n_last = s->n;
    if (s->windows == 0) {
        s->sig_first = s->lfsr;
    } else if (s->lfsr != s->sig_first) {
        s->changed = true;
    }
    if (s->windows != 0xFFFFFFFFu) s->windows++;
}

// One stimulus bus cycle (address, data read or written).
static void sig_sample(fake_pod_t *p, uint16_t addr, uint8_t data) {
    fake_pod_sig_t *s = &p->sig;
    if (!s->en) return;
    bool aq_open = s->aq && !s->open && addr == s->start;
    if (!s->open && !aq_open) return;
    if (aq_open) {
        s->open = true;
        s->lfsr = 0;
        s->n = 0;
    }
    s->lfsr = pod_sig_step(s->lfsr, probe_level(p, addr, data) ? 1u : 0u);
    s->n++;
    if (s->aq && addr == s->stop) {
        sig_close(s);
        s->open = false;
    }
}

// Per-pass windows: a test starts (opens one), a pass ends (closes it, opens the next while the
// test is still running), or the test ends mid-pass (discarded).
static void sig_test_start(fake_pod_t *p) {
    fake_pod_sig_t *s = &p->sig;
    if (s->en && !s->aq) {
        s->open = true;
        s->lfsr = 0;
        s->n = 0;
    }
}

static void sig_pass_end(fake_pod_t *p) {
    fake_pod_sig_t *s = &p->sig;
    if (!s->en || s->aq) return;
    if (s->open) sig_close(s);
    s->open = p->test.busy;
    s->lfsr = 0;
    s->n = 0;
}

static void sig_test_stopped(fake_pod_t *p) {
    if (p->sig.en && !p->sig.aq) p->sig.open = false;
}

static void sig_words(const fake_pod_t *p, uint32_t *w) {
    const fake_pod_sig_t *s = &p->sig;
    w[0] = s->sig_last | (s->valid ? POD_SIG_VALID : 0u) | (s->stable ? POD_SIG_STABLE : 0u) |
           (s->changed ? POD_SIG_CHANGED : 0u) | (s->en ? POD_SIG_ENABLED : 0u) |
           (s->open ? POD_SIG_OPEN : 0u);
    w[1] = s->n_last;
    w[2] = s->windows;
    w[3] = s->sig_first;
}

// Stimulus cycles of the background test: sampled for signatures.
static uint8_t tbus_read(fake_pod_t *p, uint8_t space, uint16_t addr) {
    uint8_t v = bus_read(p, space, addr);
    sig_sample(p, addr, v);
    return v;
}

static void tbus_write(fake_pod_t *p, uint8_t space, uint16_t addr, uint8_t v) {
    bus_write(p, space, addr, v);
    sig_sample(p, addr, v);
}

// ---- Pins (GET_PINS, pin_test.sv) ----

static uint32_t pin_faults(const fake_pod_t *p, uint32_t v) {
    if (p->pin_short) {
        uint32_t a = 1u << (p->short_a & 31u);
        uint32_t b = 1u << (p->short_b & 31u);
        if (((v & a) == 0) != ((v & b) == 0)) v &= ~(a | b);
    }
    uint32_t s0 = p->pin_stuck0 | ((uint32_t)p->stuck0 << 16);
    uint32_t s1 = p->pin_stuck1 | ((uint32_t)p->stuck1 << 16);
    return (v & ~s0) | s1;
}

static void pins_words(fake_pod_t *p, uint32_t *w) {
    // the pod drives the last address with the controls inactive; the data bus floats high
    uint32_t v = pin_faults(p, p->last_addr | 0xFFFF0000u);
    w[0] = v & 0x00FFFFFFu;
    w[1] = v >> 24;
    // /WAIT /INT /NMI /RESET /BUSREQ high, CLK low (no target clock), probe
    w[2] = 0x1Fu | (probe_level(p, p->last_addr, (uint8_t)(v >> 16)) ? POD_PINS_PROBE : 0u);
    // activity (v0.3), same layouts; reading clears it
    w[3] = p->pin_act & 0x00FFFFFFu;
    w[4] = p->pin_act >> 24;
    w[5] = 0;
    p->pin_act = 0;
}

static void pin_short_test(const fake_pod_t *p, uint32_t *w) {
    uint32_t low = 0, high = 0, first_read = 0;
    unsigned nfail = 0, first_k = 0;
    for (unsigned k = 0; k < POD_PST_NPATTERNS; k++) {
        uint32_t pat = pod_pst_pattern(k);
        uint32_t rd = pin_faults(p, pat);
        low |= pat & ~rd;
        high |= ~pat & rd;
        if (rd != pat) {
            if (nfail == 0) {
                first_k = k;
                first_read = rd;
            }
            nfail++;
        }
    }
    w[0] = low;
    w[1] = high;
    w[2] = (uint32_t)nfail | ((uint32_t)first_k << 8);
    w[3] = first_read;
}

// ---- Idle behaviours (pod_idle.sv): watchdog kicks; refresh has no visible effect ----

static void idle_tick(fake_pod_t *p, uint32_t us) {
    bool wd_run = (p->idle[0] & POD_IDLE_WD_EN) != 0 && p->idle[2] != 0;
    while (us--) {
        if (wd_run) {
            if (p->idle_us_left == 0) {
                p->idle_us_left = p->idle[2] - 1u;
                p->kick_pend = true;
            } else {
                p->idle_us_left--;
            }
        }
        if (p->kick_pend && !p->test.busy && p->mode == POD_MODE_TEST) {
            uint8_t space = (p->idle[0] >> 8) & 1u ? POD_SPACE_IO : POD_SPACE_MEM;
            bus_write(p, space, (uint16_t)p->idle[1], (uint8_t)(p->idle[0] >> 16));
            if (p->kicks != 0xFFFFFFFFu) p->kicks++;  // saturating, as pod_idle.sv
            p->kick_pend = false;
        }
    }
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
        sig_test_stopped(p);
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
    sig_pass_end(p);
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
                    tbus_write(p, t->space, addr, pat);
                } else {
                    uint8_t v = tbus_read(p, t->space, addr);
                    if (v != pat) test_error(p, addr, pat, v);
                }
                addr_step = t->rw && t->bitn == 7;
                if (t->rw) t->bitn = (uint8_t)((t->bitn + 1u) & 7u);
                t->rw = !t->rw;
                break;
            case SUB_RNDW:
                tbus_write(p, t->space, addr, (uint8_t)t->rng);
                t->rng = xorshift32(t->rng);
                break;
            default: {  // SUB_RNDR
                uint8_t v = tbus_read(p, t->space, addr);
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
        tbus_write(p, t->space, addr, v);
    } else {  // ROM CRC, read loop
        t->crc = crc32_mpeg2_update_byte(t->crc, tbus_read(p, t->space, addr));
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
    sig_test_start(p);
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

// ---- Field update model (pod-commands.md §9a, fw_updater.sv) ----

static uint32_t fw_le32(const uint8_t *b) {
    return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}

static void fw_put32(uint8_t *b, uint32_t v) {
    for (int i = 0; i < 4; i++) b[i] = (uint8_t)(v >> (8 * i));
}

static bool time_reached(const fake_pod_t *p, uint32_t t) { return (int32_t)(p->now - t) >= 0; }

// Commit record: valid if magic, ~CRC and length check out.
static bool fw_record(const fake_pod_t *p, uint32_t *len, uint32_t *crc) {
    const uint8_t *r = p->fw.flash + POD_FW_REC_ADDR;
    *len = fw_le32(r + 4);
    *crc = fw_le32(r + 8);
    return fw_le32(r) == POD_FW_REC_MAGIC && fw_le32(r + 12) == (*crc ^ 0xFFFFFFFFu) && *len > 0u &&
           *len <= POD_FW_SLOT_SIZE;
}

static bool fw_record_blank(const fake_pod_t *p) {
    for (uint32_t i = 0; i < POD_FW_SECTOR; i++)
        if (p->fw.flash[POD_FW_REC_ADDR + i] != 0xFFu) return false;
    return true;
}

static void fw_erase_record(fake_pod_t *p) {
    memset(p->fw.flash + POD_FW_REC_ADDR, 0xFF, POD_FW_SECTOR);
    p->fw.img_ok = false;
}

// Start an FPGA reload (CONFIG): silent until the image is loaded.
static void fw_load(fake_pod_t *p, uint8_t image) {
    fake_pod_fw_t *f = &p->fw;
    f->loading = true;
    f->loading_image = image;
    f->load_done_at = p->now + f->load_us;
    if (image == POD_IMAGE_APP && f->locked) {  // stuck after a fallback: straight to image 0
        f->loading_image = POD_IMAGE_UPDATER;
    } else if (image == POD_IMAGE_APP && f->reject_image) {  // retried, then image 0
        f->loading_image = POD_IMAGE_UPDATER;
        f->load_done_at = p->now + f->reject_us;
        f->locked = f->fallback_lock;
    }
    p->q_count = 0;  // nothing more comes out of the old design
}

static void fw_tick(fake_pod_t *p) {
    fake_pod_fw_t *f = &p->fw;
    if (!f->flash || !f->powered) return;
    if (f->loading && time_reached(p, f->load_done_at)) {
        f->loading = false;
        f->image = f->loading_image;
        if (f->image == POD_IMAGE_UPDATER) {
            uint32_t len, crc;
            f->img_ok = fw_record(p, &len, &crc) &&
                        pod_fw_crc(POD_CRC_INIT, f->flash + POD_FW_SLOT_BASE, len) == crc;
            f->kept = false;
            f->boot_armed = f->img_ok;
            uint32_t check_us = f->img_ok ? (uint32_t)((uint64_t)len * 32u / 125u) : 1000u;
            f->answer_at = p->now + check_us;
            f->boot_at = f->answer_at + f->window_us;
        } else {
            f->app_w0 = fw_le32(f->flash + POD_FW_SLOT_BASE);
            f->app_w1 = fw_le32(f->flash + POD_FW_SLOT_BASE + 4u);
            f->boots++;
            p->mode = POD_MODE_TEST;
        }
    }
    if (!f->loading && f->image == POD_IMAGE_UPDATER && f->boot_armed && !f->kept &&
        time_reached(p, f->boot_at) && time_reached(p, f->answer_at)) {
        fw_load(p, POD_IMAGE_APP);
    }
}

// True while the pod cannot answer: off, loading, updater checks, or a dead application.
static bool fw_silent(fake_pod_t *p) {
    fake_pod_fw_t *f = &p->fw;
    if (!f->flash) return false;
    if (!f->powered || f->loading) return true;
    if (f->image == POD_IMAGE_UPDATER) return !time_reached(p, f->answer_at);
    return f->app_dead;
}

void fake_pod_fw_factory(fake_pod_t *p, uint8_t *flash, const uint8_t *image, uint32_t len) {
    fake_pod_fw_t *f = &p->fw;
    f->flash = flash;
    if (!flash) return;
    memset(flash, 0xFF, POD_FW_FLASH_SIZE);
    memset(flash, 0xA5, 4096);  // something for the updater image
    memcpy(flash + POD_FW_SLOT_BASE, image, len);
    uint32_t crc = pod_fw_crc(POD_CRC_INIT, image, len);
    uint8_t *r = flash + POD_FW_REC_ADDR;
    fw_put32(r, POD_FW_REC_MAGIC);
    fw_put32(r + 4, len);
    fw_put32(r + 8, crc);
    fw_put32(r + 12, crc ^ 0xFFFFFFFFu);
    f->image = POD_IMAGE_APP;
    f->img_ok = true;
    f->app_w0 = fw_le32(image);
    f->app_w1 = fw_le32(image + 4);
}

void fake_pod_power(fake_pod_t *p, bool on) {
    fake_pod_fw_t *f = &p->fw;
    if (on == f->powered) return;
    f->powered = on;
    p->q_count = 0;
    if (on) {
        f->power_cycles++;
        f->locked = false;
        if (f->flash) fw_load(p, POD_IMAGE_UPDATER);
        p->mode = POD_MODE_TEST;
    }
}

static size_t error_rsp(uint32_t *rsp, const pod_hdr_t *h, uint8_t err, uint8_t detail);
static size_t ok_rsp(uint32_t *rsp, const pod_hdr_t *h, const uint32_t *w, uint8_t len);

static bool fw_in_slot(uint32_t a, uint32_t n) {
    return a >= POD_FW_SLOT_BASE && a <= POD_FW_REC_ADDR && n <= POD_FW_REC_ADDR - a;
}

// FW_* commands (0x50-0x57).
static size_t fw_execute(fake_pod_t *p, const pod_hdr_t *h, const uint32_t *cw, uint32_t *rsp) {
    fake_pod_fw_t *f = &p->fw;
    uint8_t code = h->code;
    uint8_t len = h->len_words;
    uint32_t w[POD_MAX_PAYLOAD_WORDS] = {0};
    static const int8_t exp_len[8] = {0, 0, 2, 2, 2, 2, 2, 1};
    int exp = exp_len[code - POD_CMD_FW_ENTER_UPDATER];
    if (f->fw_unknown) return error_rsp(rsp, h, POD_ERR_UNKNOWN_CMD, 0);
    if (!f->flash)
        return error_rsp(
            rsp, h, code == POD_CMD_FW_ENTER_UPDATER ? POD_ERR_NOT_IMPL : POD_ERR_WRONG_MODE, 0);
    if (code == POD_CMD_FW_WRITE ? len < exp : len != exp)
        return error_rsp(rsp, h, POD_ERR_BAD_LENGTH, 0);
    if (f->image == POD_IMAGE_APP) {
        if (code != POD_CMD_FW_ENTER_UPDATER) return error_rsp(rsp, h, POD_ERR_WRONG_MODE, 0);
        if (p->mode != POD_MODE_TEST) return error_rsp(rsp, h, POD_ERR_WRONG_MODE, 0);
        if (p->test.busy) return error_rsp(rsp, h, POD_ERR_BUSY, 0);
        fw_load(p, POD_IMAGE_UPDATER);
        return ok_rsp(rsp, h, w, 0);
    }
    f->kept = true;  // any FW_* command stops the automatic boot
    switch (code) {
        case POD_CMD_FW_ENTER_UPDATER: return ok_rsp(rsp, h, w, 0);
        case POD_CMD_FW_INFO: {
            uint32_t rlen, rcrc;
            bool valid = fw_record(p, &rlen, &rcrc);
            w[0] = f->jedec;
            w[1] = POD_FW_SLOT_BASE;
            w[2] = POD_FW_SLOT_SIZE;
            w[3] = (valid ? POD_FWI_REC_VALID : 0u) | (f->img_ok ? POD_FWI_IMAGE_OK : 0u) |
                   POD_FWI_RECONFIG_ERR | (fw_record_blank(p) ? POD_FWI_REC_BLANK : 0u);
            w[4] = valid ? rlen : 0u;
            w[5] = valid ? rcrc : 0u;
            return ok_rsp(rsp, h, w, 6);
        }
        case POD_CMD_FW_ERASE: {
            uint32_t a = cw[0], n = cw[1];
            if (n != POD_FW_SECTOR && n != POD_FW_BLOCK)
                return error_rsp(rsp, h, POD_ERR_BAD_PARAM, 1);
            if ((a & (n - 1u)) != 0u || !fw_in_slot(a, n))
                return error_rsp(rsp, h, POD_ERR_BAD_PARAM, 0);
            if (f->erase_fail) {
                f->erase_fail--;
                return error_rsp(rsp, h, POD_ERR_FLASH, POD_FW_ERR_TIMEOUT);
            }
            fw_erase_record(p);
            memset(f->flash + a, 0xFF, n);
            if (n == POD_FW_SECTOR)
                f->erases_4k++;
            else
                f->erases_64k++;
            return ok_rsp(rsp, h, w, 0);
        }
        case POD_CMD_FW_WRITE: {
            uint32_t a = cw[0], n = cw[1];
            if (n == 0u || n > 128u) return error_rsp(rsp, h, POD_ERR_BAD_PARAM, 1);
            if (len != 2u + (n + 3u) / 4u) return error_rsp(rsp, h, POD_ERR_BAD_LENGTH, 0);
            if (!fw_in_slot(a, n) || (a & 0xFFu) + n > POD_FW_PAGE)
                return error_rsp(rsp, h, POD_ERR_BAD_PARAM, 0);
            fw_erase_record(p);
            const uint8_t *d = (const uint8_t *)&cw[2];
            for (uint32_t i = 0; i < n; i++) f->flash[a + i] &= d[i];  // NOR: program clears bits
            if (f->write_corrupt) {
                f->write_corrupt--;
                f->flash[a] ^= 0x01u;
            }
            f->writes++;
            return ok_rsp(rsp, h, w, 0);
        }
        case POD_CMD_FW_READ: {
            uint32_t a = cw[0], n = cw[1];
            if (n == 0u || n > 128u) return error_rsp(rsp, h, POD_ERR_BAD_PARAM, 1);
            if (a > POD_FW_FLASH_SIZE || n > POD_FW_FLASH_SIZE - a)
                return error_rsp(rsp, h, POD_ERR_BAD_PARAM, 0);
            memcpy(w, f->flash + a, n);
            return ok_rsp(rsp, h, w, (uint8_t)((n + 3u) / 4u));
        }
        case POD_CMD_FW_CRC: {
            uint32_t a = cw[0], n = cw[1];
            if (n == 0u || n > POD_FW_FLASH_SIZE) return error_rsp(rsp, h, POD_ERR_BAD_PARAM, 1);
            if (a > POD_FW_FLASH_SIZE || n > POD_FW_FLASH_SIZE - a)
                return error_rsp(rsp, h, POD_ERR_BAD_PARAM, 0);
            w[0] = pod_fw_crc(POD_CRC_INIT, f->flash + a, n);
            return ok_rsp(rsp, h, w, 1);
        }
        case POD_CMD_FW_COMMIT: {
            uint32_t n = cw[0];
            if (n == 0u || n > POD_FW_SLOT_SIZE) return error_rsp(rsp, h, POD_ERR_BAD_PARAM, 0);
            if (pod_fw_crc(POD_CRC_INIT, f->flash + POD_FW_SLOT_BASE, n) != cw[1])
                return error_rsp(rsp, h, POD_ERR_FLASH, POD_FW_ERR_CRC);
            fw_erase_record(p);
            uint8_t *r = f->flash + POD_FW_REC_ADDR;
            fw_put32(r, POD_FW_REC_MAGIC);
            fw_put32(r + 4, n);
            fw_put32(r + 8, cw[1]);
            fw_put32(r + 12, cw[1] ^ 0xFFFFFFFFu);
            f->img_ok = true;
            return ok_rsp(rsp, h, w, 0);
        }
        default:  // FW_BOOT
            if (cw[0] != 1u) return error_rsp(rsp, h, POD_ERR_BAD_PARAM, 0);
            if (!f->img_ok) return error_rsp(rsp, h, POD_ERR_FLASH, POD_FW_ERR_NO_IMAGE);
            fw_load(p, POD_IMAGE_APP);
            return ok_rsp(rsp, h, w, 0);
    }
}

// ---- Command model (protocol/pod-commands.md v0.2, check order as in pod_cmd.sv) ----

static size_t error_rsp(uint32_t *rsp, const pod_hdr_t *h, uint8_t err, uint8_t detail) {
    const uint32_t w = (uint32_t)err | ((uint32_t)detail << 8);
    return pod_msg_encode(rsp, (uint8_t)(h->code | POD_RSP_ERROR_FLAG), h->tag, &w, 1,
                          crc32_mpeg2_words);
}

static size_t ok_rsp(uint32_t *rsp, const pod_hdr_t *h, const uint32_t *w, uint8_t len) {
    return pod_msg_encode(rsp, h->code, h->tag, w, len, crc32_mpeg2_words);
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
        case POD_CMD_GET_TEST_ERRORS:
        case POD_CMD_GET_IDLE:
        case POD_CMD_GET_PINS:
        case POD_CMD_PIN_SHORT_TEST:
        case POD_CMD_GET_SIGNATURE: return 0;
        case POD_CMD_SET_MODE:
        case POD_CMD_SET_BUS: return 1;
        case POD_CMD_READ:
        case POD_CMD_WRITE: return 2;
        case POD_CMD_SET_CLOCK_CFG:
        case POD_CMD_SET_IDLE:
        case POD_CMD_SIG_CONFIG:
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
    if (code >= POD_CMD_FW_ENTER_UPDATER && code <= POD_CMD_FW_BOOT) {
        return fw_execute(p, h, cw, rsp);
    }
    bool updater = p->fw.flash && p->fw.image == POD_IMAGE_UPDATER;
    if (updater && code != POD_CMD_GET_STATUS && code != POD_CMD_GET_MODE) {
        return error_rsp(rsp, h, POD_ERR_WRONG_MODE, 0);
    }
    int exp = expected_len(code);
    if (exp < 0) {
        return error_rsp(rsp, h, POD_ERR_UNKNOWN_CMD, 0);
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
    bool is_pt = code == POD_CMD_PIN_SHORT_TEST;
    uint32_t w[POD_MAX_PAYLOAD_WORDS] = {0};
    if ((is_bus || is_test || is_pt) && p->mode != POD_MODE_TEST) {
        return error_rsp(rsp, h, POD_ERR_WRONG_MODE, 0);
    }
    if ((is_bus || is_test || is_pt || code == POD_CMD_SET_MODE) && p->test.busy) {
        return error_rsp(rsp, h, POD_ERR_BUSY, 0);
    }
    if (is_pt && !p->tgt_power) {
        return error_rsp(rsp, h, POD_ERR_NO_POWER, 0);
    }
    if (code == POD_CMD_SET_IDLE && (cw[0] & (1u << 9))) {
        return error_rsp(rsp, h, POD_ERR_BAD_PARAM, 0);
    }
    if (code == POD_CMD_SIG_CONFIG && (cw[2] & ~0xFu)) {
        return error_rsp(rsp, h, POD_ERR_BAD_PARAM, 2);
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
            w[0] = updater ? p->fw.upd_w0 : p->fw.app_w0;
            w[1] = updater ? p->fw.upd_w1 : p->fw.app_w1;
            w[2] = (updater ? (POD_MODE_UPDATE | (POD_IMAGE_UPDATER << 4)) : p->mode) |
                   POD_ST_CLK_INTERNAL | (p->test.busy ? POD_ST_TEST_RUNNING : 0u) |
                   (p->tgt_power ? POD_ST_TGT_POWER : 0u) | ((uint32_t)p->tgt_mv << 16);
            // w3: 7:0 UART framing errors (none here), 15:8 commands dropped (CRC, header,
            // truncated), 23:16 responses dropped (none)
            w[3] = ((p->rx_crc_errors + p->rx_dropped) & 0xFFu) << 8;
            return ok_rsp(rsp, h, w, 4);
        case POD_CMD_GET_MODE:
            w[0] = updater ? POD_MODE_UPDATE : p->mode;
            return ok_rsp(rsp, h, w, 1);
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
                sig_test_stopped(p);
            }
            test_status_words(p, w);
            return ok_rsp(rsp, h, w, 8);
        case POD_CMD_GET_TEST_STATUS: test_status_words(p, w); return ok_rsp(rsp, h, w, 8);
        case POD_CMD_GET_TEST_ERRORS:
            memcpy(w, p->test.log, p->test.log_count * sizeof(uint32_t));
            return ok_rsp(rsp, h, w, (uint8_t)p->test.log_count);
        case POD_CMD_GET_IDLE:
            w[0] = p->idle[0];
            w[1] = p->idle[1];
            w[2] = p->idle[2];
            w[3] = p->kicks;
            return ok_rsp(rsp, h, w, 4);
        case POD_CMD_SET_IDLE:
            p->idle[0] = cw[0] & 0x00FF0303u;
            p->idle[1] = cw[1];
            p->idle[2] = cw[2];
            p->idle_us_left = cw[2] - 1u;
            p->kick_pend = false;
            p->kicks = 0;
            return ok_rsp(rsp, h, w, 0);
        case POD_CMD_GET_PINS: pins_words(p, w); return ok_rsp(rsp, h, w, 6);
        case POD_CMD_PIN_SHORT_TEST: pin_short_test(p, w); return ok_rsp(rsp, h, w, 4);
        case POD_CMD_SIG_CONFIG:
            memset(&p->sig, 0, sizeof p->sig);
            p->sig.en = (cw[0] & POD_SIG_EN) != 0;
            p->sig.aq = (cw[0] & POD_SIG_ADDR_QUAL) != 0;
            p->sig.start = (uint16_t)cw[1];
            p->sig.stop = (uint16_t)(cw[1] >> 16);
            p->sig.delay = (uint8_t)(cw[2] & 0xFu);
            return ok_rsp(rsp, h, w, 0);
        case POD_CMD_GET_SIGNATURE: sig_words(p, w); return ok_rsp(rsp, h, w, 4);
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

    fw_tick(p);
    if (fw_silent(p)) {
        // The updater's link receives during its start-up checks and handles the held command
        // afterwards, before its boot decision: a FW_* command then keeps it (its late response
        // is not modelled; the console has timed out by then).
        fake_pod_fw_t *f = &p->fw;
        pod_hdr_t hh;
        if (f->powered && !f->loading && f->image == POD_IMAGE_UPDATER &&
            pod_msg_decode(words, nbytes, crc32_mpeg2_words, &hh) == POD_RES_OK &&
            hh.code >= POD_CMD_FW_ENTER_UPDATER && hh.code <= POD_CMD_FW_BOOT) {
            f->kept = true;
        }
        return true;  // nobody answers now
    }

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
    if (h.code == POD_CMD_FW_ENTER_UPDATER && p->fw.enter_ignored && p->fw.flash &&
        p->fw.image == POD_IMAGE_APP) {
        p->fw.enter_ignored--;
        return true;
    }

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

void fake_pod_advance(fake_pod_t *p, uint32_t us) {
    p->now += us;
    fake_pod_run_test(p, us * p->test_cycles_per_us);
    idle_tick(p, us);
    fw_tick(p);
}

static uint32_t fake_now_us(void *ctx) {
    fake_pod_t *p = ctx;
    fake_pod_advance(p, p->tick_us);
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
    p->fw.powered = true;
    p->fw.app_w0 = 1u | (0u << 8) | (3u << 16) | (0u << 24);  // Z80, firmware 0.3.0
    p->fw.upd_w0 = 1u | (0u << 8) | (5u << 16) | (0u << 24);  // updater 0.5.0
    p->fw.upd_w1 = 0x1234560u;
    p->fw.jedec = 0xEF4015u;
    p->fw.load_us = 300000u;
    p->fw.window_us = 100000u;
    p->fw.reject_us = 2000000u;
    p->fw.fallback_lock = true;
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
