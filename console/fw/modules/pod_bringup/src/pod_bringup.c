#include "pod_bringup.h"

#include <string.h>

#include "crc32_mpeg2.h"

// protocol/pod-link-protocol.md §2
static const uint32_t kVector1[] = {0xA5000001u};
static const uint32_t kVector2[] = {0xA5020701u, 0x12345678u, 0xDEADBEEFu};
#define VECTOR1_CRC 0x2F526D92u
#define VECTOR2_CRC 0x22589D85u

#define UNASSIGNED_CODE 0x7Eu

bool pod_bringup_crc_selftest(pod_crc_fn crc) {
    return crc(kVector1, 1) == VECTOR1_CRC && crc(kVector2, 3) == VECTOR2_CRC;
}

pod_result_t pod_bringup_echo_known(pod_cmd_t *cmd) {
    pod_result_t r = pod_cmd_echo(cmd, NULL, 0);
    if (r == POD_RES_OK) {
        r = pod_cmd_echo(cmd, &kVector2[1], 2);
    }
    if (r == POD_RES_OK) {
        uint32_t ramp[POD_MAX_PAYLOAD_WORDS];
        for (uint32_t i = 0; i < POD_MAX_PAYLOAD_WORDS; i++) {
            ramp[i] = 0x01010101u * i ^ 0x80000000u;
        }
        r = pod_cmd_echo(cmd, ramp, POD_MAX_PAYLOAD_WORDS);
    }
    return r;
}

static uint32_t xorshift32(uint32_t *s) {
    uint32_t x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return x;
}

void pod_bringup_random(pod_cmd_t *cmd, uint32_t rounds, uint32_t *seed,
                        pod_bringup_stats_t *stats) {
    uint32_t payload[POD_MAX_PAYLOAD_WORDS];
    for (uint32_t r = 0; r < rounds; r++) {
        uint8_t len = (uint8_t)(xorshift32(seed) % (POD_MAX_PAYLOAD_WORDS + 1u));
        for (uint8_t i = 0; i < len; i++) {
            payload[i] = xorshift32(seed);
        }
        stats->rounds++;
        switch (pod_cmd_echo(cmd, payload, len)) {
            case POD_RES_OK: stats->ok++; break;
            case POD_RES_MISMATCH: stats->mismatches++; break;
            case POD_RES_TIMEOUT: stats->timeouts++; break;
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

pod_result_t pod_bringup_fault(pod_cmd_t *cmd, pod_fault_t fault, uint32_t wait_us) {
    const pod_client_t *c = cmd->client;
    const pod_transport_t *t = c->transport;
    static const uint32_t payload[4] = {0x11111111u, 0x22222222u, 0x33333333u, 0x44444444u};
    uint32_t msg[POD_MSG_MAX_WORDS];
    size_t n = pod_msg_encode(msg, POD_CMD_ECHO, 0xEE, payload, 4, c->crc);

    switch (fault) {
        case POD_FAULT_BAD_CRC: msg[n - 1] ^= 1u; break;
        case POD_FAULT_BAD_MARKER:
            msg[0] = (msg[0] & 0x00FFFFFFu) | 0x5A000000u;
            msg[n - 1] = c->crc(msg, n - 1);
            break;
        case POD_FAULT_BAD_LENGTH:
            msg[0] = (msg[0] & 0xFF00FFFFu) | ((POD_MAX_PAYLOAD_WORDS + 1u) << 16);
            msg[n - 1] = c->crc(msg, n - 1);
            break;
        case POD_FAULT_TRUNCATED: n = n / 2; break;
        case POD_FAULT_COUNT: return POD_RES_ARG;
    }

    t->flush_rx(t->ctx);
    if (!t->send(t->ctx, msg, n)) {
        return POD_RES_BUSY;
    }
    uint32_t start = t->now_us(t->ctx);
    uint32_t rx[POD_MSG_MAX_WORDS + 1];
    while ((uint32_t)(t->now_us(t->ctx) - start) < wait_us) {
        if (t->receive(t->ctx, rx, sizeof rx) != 0) {
            return POD_RES_MISMATCH;  // the pod must stay silent
        }
    }
    return pod_cmd_echo(cmd, payload, 4);
}

static pod_result_t check_status(pod_cmd_t *cmd, pod_status_info_t *st) {
    pod_result_t r = pod_cmd_get_status(cmd, st);
    if (r == POD_RES_OK && st->pod_type != 1u) {
        r = POD_RES_MISMATCH;
    }
    return r;
}

static pod_result_t check_clock(pod_cmd_t *cmd, pod_clock_info_t *clk) {
    pod_result_t r = pod_cmd_get_clock(cmd, clk);
    if (r == POD_RES_OK && (clk->present || !clk->internal || clk->tick_hz != 125000000u)) {
        r = POD_RES_MISMATCH;
    }
    return r;
}

static pod_result_t check_read(pod_cmd_t *cmd) {
    uint8_t buf[POD_MAX_RW_BYTES];
    memset(buf, 0, sizeof buf);
    pod_result_t r = pod_cmd_read(cmd, POD_BA(0x0000u, POD_SPACE_MEM, 0), buf, sizeof buf, NULL);
    for (size_t i = 0; r == POD_RES_OK && i < sizeof buf; i++) {
        if (buf[i] != 0xFFu) {
            r = POD_RES_MISMATCH;
        }
    }
    return r;
}

static pod_result_t check_unknown(pod_cmd_t *cmd) {
    pod_result_t r = pod_cmd_raw(cmd, UNASSIGNED_CODE, NULL, 0, -1, 0);
    if (r == POD_RES_POD_ERROR) {
        return cmd->err == POD_ERR_UNKNOWN_CMD ? POD_RES_OK : POD_RES_MISMATCH;
    }
    return r == POD_RES_OK ? POD_RES_MISMATCH : r;
}

#define ROM_CRC_END        0x00FFu
#define ROM_CRC_PASSES     2u
#define ROM_CRC_POLL_US    200u
#define ROM_CRC_TIMEOUT_US 100000u

static pod_result_t check_rom_crc(pod_cmd_t *cmd, pod_test_status_t *st) {
    pod_result_t r = pod_cmd_rom_crc(cmd, 0, ROM_CRC_END, ROM_CRC_PASSES);
    if (r != POD_RES_OK) {
        return r;
    }
    r = pod_cmd_test_wait(cmd, st, ROM_CRC_POLL_US, ROM_CRC_TIMEOUT_US);
    if (r == POD_RES_TIMEOUT) {
        pod_cmd_stop_test(cmd, st);
    }
    if (r != POD_RES_OK) {
        return r;
    }
    uint32_t crc = CRC32_MPEG2_INIT;
    for (uint32_t i = 0; i <= ROM_CRC_END; i++) {
        crc = crc32_mpeg2_update_byte(crc, 0xFFu);
    }
    if (st->kind != PODT_ROM_CRC || !st->done || st->passes != ROM_CRC_PASSES || st->crc_changed ||
        st->crc_last != crc || st->err_count != 0) {
        return POD_RES_MISMATCH;
    }
    return POD_RES_OK;
}

pod_result_t pod_bringup_commands(pod_cmd_t *cmd, pod_bringup_cmd_results_t *out) {
    memset(out, 0, sizeof *out);
    out->status = check_status(cmd, &out->status_info);
    out->clock = check_clock(cmd, &out->clock_info);
    out->read = check_read(cmd);
    out->unknown = check_unknown(cmd);
    out->rom_crc = check_rom_crc(cmd, &out->test_status);
    const pod_result_t all[] = {out->status, out->clock, out->read, out->unknown, out->rom_crc};
    for (size_t i = 0; i < sizeof all / sizeof all[0]; i++) {
        if (all[i] != POD_RES_OK) {
            return all[i];
        }
    }
    return POD_RES_OK;
}
