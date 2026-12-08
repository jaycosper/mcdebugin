#include "pod_cmd.h"

#include <string.h>

void pod_cmd_init(pod_cmd_t *cmd, pod_client_t *client) {
    memset(cmd, 0, sizeof *cmd);
    cmd->client = client;
}

const char *pod_err_str(uint8_t err) {
    switch (err) {
        case POD_ERR_UNKNOWN_CMD: return "unknown command";
        case POD_ERR_BAD_LENGTH: return "bad length";
        case POD_ERR_BAD_PARAM: return "bad parameter";
        case POD_ERR_WRONG_MODE: return "wrong mode";
        case POD_ERR_BUSY: return "busy";
        case POD_ERR_NOT_IMPL: return "not implemented";
        case POD_ERR_NO_POWER: return "no target power";
        default: return "?";
    }
}

pod_result_t pod_cmd_raw(pod_cmd_t *cmd, uint8_t code, const uint32_t *payload, uint8_t len_words,
                         int expect_words, uint32_t timeout_us) {
    pod_client_t *c = cmd->client;
    uint32_t saved_timeout = c->cfg.timeout_us;
    if (timeout_us != 0) {
        c->cfg.timeout_us = timeout_us;
    }
    cmd->err = 0;
    cmd->err_detail = 0;
    pod_result_t r = pod_client_transact(c, code, payload, len_words, &cmd->rsp);
    c->cfg.timeout_us = saved_timeout;
    if (r != POD_RES_OK) {
        return r;
    }
    if (cmd->rsp.code == (uint8_t)(code | POD_RSP_ERROR_FLAG) && cmd->rsp.len_words == 1) {
        cmd->err = POD_ERR_CODE(cmd->rsp.payload[0]);
        cmd->err_detail = POD_ERR_DETAIL(cmd->rsp.payload[0]);
        return POD_RES_POD_ERROR;
    }
    if (cmd->rsp.code != code ||
        (expect_words >= 0 && cmd->rsp.len_words != (uint8_t)expect_words)) {
        return POD_RES_BAD_RESPONSE;
    }
    return POD_RES_OK;
}

static pod_result_t simple(pod_cmd_t *cmd, uint8_t code, const uint32_t *payload, uint8_t len,
                           int expect) {
    return pod_cmd_raw(cmd, code, payload, len, expect, 0);
}

// ---- Pod and mode -----------------------------------------------------------------------

void pod_link_base_set(pod_link_base_t *b, const pod_status_info_t *raw) {
    b->valid = true;
    b->rx_errors = raw->link_rx_errors;
    b->dropped_cmds = raw->link_dropped_cmds;
    b->dropped_rsps = raw->link_dropped_rsps;
}

void pod_link_base_apply(pod_link_base_t *b, pod_status_info_t *st) {
    if (b == NULL || !b->valid) {
        return;
    }
    if (st->link_rx_errors < b->rx_errors || st->link_dropped_cmds < b->dropped_cmds ||
        st->link_dropped_rsps < b->dropped_rsps) {
        b->rx_errors = b->dropped_cmds = b->dropped_rsps = 0;  // the pod restarted
    }
    st->link_rx_errors = (uint8_t)(st->link_rx_errors - b->rx_errors);
    st->link_dropped_cmds = (uint8_t)(st->link_dropped_cmds - b->dropped_cmds);
    st->link_dropped_rsps = (uint8_t)(st->link_dropped_rsps - b->dropped_rsps);
}

pod_result_t pod_cmd_get_status(pod_cmd_t *cmd, pod_status_info_t *out) {
    pod_result_t r = simple(cmd, POD_CMD_GET_STATUS, NULL, 0, 4);
    if (r != POD_RES_OK) {
        return r;
    }
    const uint32_t *w = cmd->rsp.payload;
    out->pod_type = (uint8_t)w[0];
    out->fw_major = (uint8_t)(w[0] >> 8);
    out->fw_minor = (uint8_t)(w[0] >> 16);
    out->fw_patch = (uint8_t)(w[0] >> 24);
    out->git_hash = w[1] >> 4;
    out->git_state = (uint8_t)(w[1] & 0xFu);
    out->mode = (uint8_t)POD_ST_MODE(w[2]);
    out->clk_present = (w[2] & POD_ST_CLK_PRESENT) != 0;
    out->clk_internal = (w[2] & POD_ST_CLK_INTERNAL) != 0;
    out->test_running = (w[2] & POD_ST_TEST_RUNNING) != 0;
    out->tgt_power = (w[2] & POD_ST_TGT_POWER) != 0;
    out->tgt_mv = POD_ST_TGT_MV(w[2]);
    out->link_rx_errors = (uint8_t)w[3];
    out->link_dropped_cmds = (uint8_t)(w[3] >> 8);
    out->link_dropped_rsps = (uint8_t)(w[3] >> 16);
    return POD_RES_OK;
}

pod_result_t pod_cmd_get_mode(pod_cmd_t *cmd, uint8_t *mode) {
    pod_result_t r = simple(cmd, POD_CMD_GET_MODE, NULL, 0, 1);
    if (r == POD_RES_OK) {
        *mode = (uint8_t)(cmd->rsp.payload[0] & 0xFu);
    }
    return r;
}

pod_result_t pod_cmd_set_mode(pod_cmd_t *cmd, uint8_t mode, uint8_t *now) {
    const uint32_t w = mode & 0xFu;
    pod_result_t r = simple(cmd, POD_CMD_SET_MODE, &w, 1, 1);
    if (r == POD_RES_OK && now != NULL) {
        *now = (uint8_t)(cmd->rsp.payload[0] & 0xFu);
    }
    return r;
}

pod_result_t pod_cmd_get_idle(pod_cmd_t *cmd, pod_idle_cfg_t *out) {
    pod_result_t r = simple(cmd, POD_CMD_GET_IDLE, NULL, 0, 4);
    if (r != POD_RES_OK) {
        return r;
    }
    const uint32_t *w = cmd->rsp.payload;
    out->wd_en = (w[0] & POD_IDLE_WD_EN) != 0;
    out->refresh_en = (w[0] & POD_IDLE_REFRESH_EN) != 0;
    out->wd_space = (uint8_t)((w[0] >> 8) & 3u);
    out->wd_value = (uint8_t)(w[0] >> 16);
    out->wd_addr = (uint16_t)w[1];
    out->refresh_addr = (uint16_t)(w[1] >> 16);
    out->wd_period_us = w[2];
    out->kicks = w[3];
    return POD_RES_OK;
}

pod_result_t pod_cmd_set_idle(pod_cmd_t *cmd, const pod_idle_cfg_t *cfg) {
    const uint32_t w[3] = {
        POD_IDLE_W0(cfg->wd_en, cfg->refresh_en, cfg->wd_space, cfg->wd_value),
        POD_IDLE_W1(cfg->wd_addr, cfg->refresh_addr),
        cfg->wd_period_us,
    };
    return simple(cmd, POD_CMD_SET_IDLE, w, 3, 0);
}

// ---- Pins -------------------------------------------------------------------------------

pod_result_t pod_cmd_get_pins(pod_cmd_t *cmd, pod_pins_t *out) {
    pod_result_t r = simple(cmd, POD_CMD_GET_PINS, NULL, 0, 6);
    if (r == POD_RES_OK) {
        const uint32_t *w = cmd->rsp.payload;
        out->lines = POD_PINS_WORD(w[0], w[1]);
        out->inputs = (uint8_t)(w[2] & 0x7Fu);
        out->lines_act = POD_PINS_WORD(w[3], w[4]);
        out->inputs_act = (uint8_t)(w[5] & 0x7Fu);
    }
    return r;
}

pod_result_t pod_cmd_pin_short_test(pod_cmd_t *cmd, pod_pst_result_t *out) {
    pod_result_t r = simple(cmd, POD_CMD_PIN_SHORT_TEST, NULL, 0, 4);
    if (r == POD_RES_OK) {
        const uint32_t *w = cmd->rsp.payload;
        out->read_low = w[0];
        out->read_high = w[1];
        out->nfail = POD_PST_NFAIL(w[2]);
        out->first_k = POD_PST_FIRST_K(w[2]);
        out->first_read = w[3];
    }
    return r;
}

// ---- Signature analysis -----------------------------------------------------------------

pod_result_t pod_cmd_sig_config(pod_cmd_t *cmd, const pod_sig_cfg_t *cfg) {
    const uint32_t w[3] = {
        (cfg->enable ? POD_SIG_EN : 0u) | (cfg->addr_qual ? POD_SIG_ADDR_QUAL : 0u),
        POD_SIG_W1(cfg->start, cfg->stop),
        cfg->delay,
    };
    return simple(cmd, POD_CMD_SIG_CONFIG, w, 3, 0);
}

pod_result_t pod_cmd_get_signature(pod_cmd_t *cmd, pod_sig_info_t *out) {
    pod_result_t r = simple(cmd, POD_CMD_GET_SIGNATURE, NULL, 0, 4);
    if (r != POD_RES_OK) {
        return r;
    }
    const uint32_t *w = cmd->rsp.payload;
    out->sig = POD_SIG_VALUE(w[0]);
    out->valid = (w[0] & POD_SIG_VALID) != 0;
    out->stable = (w[0] & POD_SIG_STABLE) != 0;
    out->changed = (w[0] & POD_SIG_CHANGED) != 0;
    out->overrun = (w[0] & POD_SIG_OVERRUN) != 0;
    out->enabled = (w[0] & POD_SIG_ENABLED) != 0;
    out->open = (w[0] & POD_SIG_OPEN) != 0;
    out->samples = w[1];
    out->windows = w[2];
    out->first = (uint16_t)w[3];
    return POD_RES_OK;
}

// ---- Clock ------------------------------------------------------------------------------

pod_result_t pod_cmd_get_clock(pod_cmd_t *cmd, pod_clock_info_t *out) {
    pod_result_t r = simple(cmd, POD_CMD_GET_CLOCK, NULL, 0, 7);
    if (r != POD_RES_OK) {
        return r;
    }
    const uint32_t *w = cmd->rsp.payload;
    out->present = (w[0] & POD_CLK_PRESENT) != 0;
    out->valid = (w[0] & POD_CLK_MEAS_VALID) != 0;
    out->internal = (w[0] & POD_CLK_ON_INTERNAL) != 0;
    out->losses = POD_CLK_LOSSES(w[0]);
    out->glitches = POD_CLK_GLITCHES(w[0]);
    out->period = w[1] & 0xFFFFFFu;
    out->high = w[2] & 0xFFFFFFu;
    out->low = w[3] & 0xFFFFFFu;
    out->min_period = w[4] & 0xFFFFFFu;
    out->max_period = w[5] & 0xFFFFFFu;
    out->tick_hz = w[6];
    return POD_RES_OK;
}

uint32_t pod_clock_hz(const pod_clock_info_t *clk) {
    if (!clk->present || !clk->valid || clk->period == 0) {
        return 0;
    }
    return (clk->tick_hz + clk->period / 2u) / clk->period;
}

pod_result_t pod_cmd_get_clock_cfg(pod_cmd_t *cmd, pod_clock_cfg_t *out) {
    pod_result_t r = simple(cmd, POD_CMD_GET_CLOCK_CFG, NULL, 0, 3);
    if (r == POD_RES_OK) {
        out->source = (uint8_t)(cmd->rsp.payload[0] & 3u);
        out->nco_step = cmd->rsp.payload[1];
        out->loss_timeout = cmd->rsp.payload[2] & 0xFFFFFFu;
    }
    return r;
}

pod_result_t pod_cmd_set_clock_cfg(pod_cmd_t *cmd, const pod_clock_cfg_t *cfg, bool clear_counts) {
    const uint32_t w[3] = {
        (cfg->source & 3u) | (clear_counts ? POD_CLKCFG_CLEAR_COUNTS : 0u),
        cfg->nco_step,
        cfg->loss_timeout & 0xFFFFFFu,
    };
    return simple(cmd, POD_CMD_SET_CLOCK_CFG, w, 3, 0);
}

pod_result_t pod_cmd_get_bus(pod_cmd_t *cmd, uint16_t *wait_limit, uint8_t *i_reg) {
    pod_result_t r = simple(cmd, POD_CMD_GET_BUS, NULL, 0, 1);
    if (r == POD_RES_OK) {
        *wait_limit = (uint16_t)cmd->rsp.payload[0];
        *i_reg = (uint8_t)(cmd->rsp.payload[0] >> 16);
    }
    return r;
}

pod_result_t pod_cmd_set_bus(pod_cmd_t *cmd, uint16_t wait_limit, uint8_t i_reg) {
    const uint32_t w = (uint32_t)wait_limit | ((uint32_t)i_reg << 16);
    return simple(cmd, POD_CMD_SET_BUS, &w, 1, 0);
}

// ---- Bus access -------------------------------------------------------------------------

static uint32_t bus_timeout(const pod_cmd_t *cmd, uint32_t cycles) {
    return cmd->client->cfg.timeout_us + cycles * POD_CMD_US_PER_CYCLE;
}

static void store_bs(const pod_cmd_t *cmd, uint32_t *bs) {
    if (bs != NULL) {
        *bs = cmd->rsp.payload[0];
    }
}

pod_result_t pod_cmd_read(pod_cmd_t *cmd, uint32_t ba, uint8_t *buf, uint16_t n, uint32_t *bs) {
    if (n == 0 || n > POD_MAX_RW_BYTES) {
        return POD_RES_ARG;
    }
    const uint32_t w[2] = {ba, n};
    int words = 1 + (n + 3) / 4;
    pod_result_t r = pod_cmd_raw(cmd, POD_CMD_READ, w, 2, words, bus_timeout(cmd, n));
    if (r == POD_RES_OK) {
        store_bs(cmd, bs);
        memcpy(buf, &cmd->rsp.payload[1], n);  // bytes packed little-endian, address order
    }
    return r;
}

pod_result_t pod_cmd_write(pod_cmd_t *cmd, uint32_t ba, const uint8_t *buf, uint16_t n,
                           uint32_t *bs) {
    if (n == 0 || n > POD_MAX_RW_BYTES) {
        return POD_RES_ARG;
    }
    uint32_t w[2 + POD_MAX_RW_BYTES / 4u] = {0};  // zero padding in the last word
    w[0] = ba;
    w[1] = n;
    memcpy(&w[2], buf, n);
    uint8_t len = (uint8_t)(2u + (n + 3u) / 4u);
    pod_result_t r = pod_cmd_raw(cmd, POD_CMD_WRITE, w, len, 1, bus_timeout(cmd, n));
    if (r == POD_RES_OK) {
        store_bs(cmd, bs);
    }
    return r;
}

pod_result_t pod_cmd_fill(pod_cmd_t *cmd, uint32_t ba, uint32_t count, uint8_t value,
                          uint32_t *bs) {
    if (count == 0 || count > 65536u) {
        return POD_RES_ARG;
    }
    const uint32_t w[3] = {ba, count, value};
    pod_result_t r = pod_cmd_raw(cmd, POD_CMD_FILL, w, 3, 1, bus_timeout(cmd, count));
    if (r == POD_RES_OK) {
        store_bs(cmd, bs);
    }
    return r;
}

// ---- Tests and loops -----------------------------------------------------------------------

pod_test_err_t pod_test_err_unpack(uint32_t w) {
    return (pod_test_err_t){
        .addr = (uint16_t)w,
        .expected = (uint8_t)(w >> 16),
        .actual = (uint8_t)(w >> 24),
    };
}

const char *pod_test_kind_str(uint8_t kind) {
    switch (kind) {
        case PODT_NONE: return "none";
        case PODT_RAM: return "RAM test";
        case PODT_ROM_CRC: return "ROM CRC";
        case PODT_READ_LOOP: return "read loop";
        case PODT_WRITE_LOOP: return "write loop";
        default: return "?";
    }
}

pod_result_t pod_cmd_ram_test(pod_cmd_t *cmd, uint16_t start, uint16_t end, uint32_t flags,
                              uint16_t passes, uint32_t seed) {
    const uint32_t w[5] = {start, end, flags, passes, seed};
    return simple(cmd, POD_CMD_RAM_TEST, w, 5, 0);
}

pod_result_t pod_cmd_rom_crc(pod_cmd_t *cmd, uint16_t start, uint16_t end, uint16_t passes) {
    const uint32_t w[3] = {start, end, passes};
    return simple(cmd, POD_CMD_ROM_CRC, w, 3, 0);
}

pod_result_t pod_cmd_read_loop(pod_cmd_t *cmd, uint32_t ba, uint32_t count, uint16_t passes) {
    if (count == 0 || count > 65536u) {
        return POD_RES_ARG;
    }
    const uint32_t w[3] = {ba, count, passes};
    return simple(cmd, POD_CMD_READ_LOOP, w, 3, 0);
}

pod_result_t pod_cmd_write_loop(pod_cmd_t *cmd, uint32_t ba, uint32_t count, uint16_t passes,
                                uint8_t value, bool alternate) {
    if (count == 0 || count > 65536u) {
        return POD_RES_ARG;
    }
    const uint32_t w[4] = {ba, count, passes, (uint32_t)value | (alternate ? 1u << 8 : 0u)};
    return simple(cmd, POD_CMD_WRITE_LOOP, w, 4, 0);
}

static void unpack_test_status(const uint32_t *w, pod_test_status_t *out) {
    out->kind = (uint8_t)(w[0] & 0xFu);
    out->running = (w[0] & (1u << 4)) != 0;
    out->done = (w[0] & (1u << 5)) != 0;
    out->err_stopped = (w[0] & (1u << 6)) != 0;
    out->crc_changed = (w[0] & (1u << 7)) != 0;
    out->passes = w[1];
    out->err_count = w[2];
    out->first_err = pod_test_err_unpack(w[3]);
    out->last_err = pod_test_err_unpack(w[4]);
    out->crc_last = w[5];
    out->crc_first = w[6];
    out->bs = w[7];
}

static pod_result_t test_status(pod_cmd_t *cmd, uint8_t code, pod_test_status_t *out) {
    pod_result_t r = simple(cmd, code, NULL, 0, 8);
    if (r == POD_RES_OK && out != NULL) {
        unpack_test_status(cmd->rsp.payload, out);
    }
    return r;
}

pod_result_t pod_cmd_get_test_status(pod_cmd_t *cmd, pod_test_status_t *out) {
    return test_status(cmd, POD_CMD_GET_TEST_STATUS, out);
}

pod_result_t pod_cmd_stop_test(pod_cmd_t *cmd, pod_test_status_t *out) {
    return test_status(cmd, POD_CMD_STOP_TEST, out);
}

pod_result_t pod_cmd_get_test_errors(pod_cmd_t *cmd, pod_test_err_t *errs, size_t max, size_t *n) {
    pod_result_t r = simple(cmd, POD_CMD_GET_TEST_ERRORS, NULL, 0, -1);
    if (r != POD_RES_OK) {
        return r;
    }
    size_t got = cmd->rsp.len_words;
    if (got > PODT_LOG_DEPTH) {
        return POD_RES_BAD_RESPONSE;
    }
    if (got > max) {
        got = max;
    }
    for (size_t i = 0; i < got; i++) {
        errs[i] = pod_test_err_unpack(cmd->rsp.payload[i]);
    }
    *n = got;
    return POD_RES_OK;
}

pod_result_t pod_cmd_test_wait(pod_cmd_t *cmd, pod_test_status_t *out, uint32_t poll_us,
                               uint32_t timeout_us) {
    const pod_transport_t *t = cmd->client->transport;
    uint32_t start = t->now_us(t->ctx);
    for (;;) {
        pod_result_t r = pod_cmd_get_test_status(cmd, out);
        if (r != POD_RES_OK || !out->running) {
            return r;
        }
        uint32_t now = t->now_us(t->ctx);
        if (timeout_us != 0 && (uint32_t)(now - start) >= timeout_us) {
            return POD_RES_TIMEOUT;
        }
        uint32_t poll_start = now;
        while ((uint32_t)(t->now_us(t->ctx) - poll_start) < poll_us) {
        }
    }
}

// ---- Bring-up ---------------------------------------------------------------------------

pod_result_t pod_cmd_echo(pod_cmd_t *cmd, const uint32_t *payload, uint8_t len_words) {
    pod_result_t r = simple(cmd, POD_CMD_ECHO, payload, len_words, len_words);
    if (r == POD_RES_BAD_RESPONSE) {
        return POD_RES_MISMATCH;
    }
    if (r == POD_RES_OK && len_words != 0 &&
        memcmp(cmd->rsp.payload, payload, (size_t)len_words * sizeof(uint32_t)) != 0) {
        return POD_RES_MISMATCH;
    }
    return r;
}
