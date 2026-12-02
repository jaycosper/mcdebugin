// Handheld firmware, link bring-up build (docs/pod-link-protocol.md §7, pod firmware v0.1).
//
// Runs the bring-up tests against the pod and reports on the ST-LINK virtual COM port
// (115200 8N1):
//   1. CRC unit against the spec's test vectors and the software CRC (no pod needed)
//   2. ECHO of known payloads (empty, test vector, full 64 words)
//   3. ECHO with random lengths/payloads, continuously; totals printed every second
//   4. fault recovery: bad CRC, bad marker, bad length, truncated message
//   5. commands: GET_STATUS, GET_CLOCK, READ 128 bytes (0xFF), unassigned code -> error
//   6. round-trip latency of an 8-byte command (ECHO, empty)
// LEDs: green toggles while round trips succeed, red latches on any error, blue = clock from HSI
// (the ST-LINK 8 MHz MCO was not found). Press B1 to rerun tests 1, 2 and 4-6.
#include <stdio.h>

#include "bsp.h"
#include "console.h"
#include "crc32_mpeg2.h"
#include "crc_hw.h"
#include "mcd_version.h"
#include "pod_bringup.h"
#include "pod_uart.h"

#define CYCLES_PER_US (BSP_SYSCLK_HZ / 1000000u)
#define FAULT_WAIT_US 1000u
#define LATENCY_ROUNDS 1000u
#define RANDOM_BATCH 200u

static pod_client_t client;
static pod_cmd_t cmd;

static const char *pass_fail(bool ok) { return ok ? "PASS" : "FAIL"; }

static void error_led(bool error) {
    if (error) {
        bsp_led_set(BSP_LED_RED, true);
    }
}

static void report(const char *what, pod_result_t r) {
    if (r == POD_RES_POD_ERROR) {
        console_printf("%s: FAIL (pod error %u: %s, detail %u)\r\n", what, cmd.err,
                       pod_err_str(cmd.err), cmd.err_detail);
    } else {
        console_printf("%s: %s (%s)\r\n", what, pass_fail(r == POD_RES_OK), pod_result_str(r));
    }
    error_led(r != POD_RES_OK);
}

static void test_crc(void) {
    bool hw = pod_bringup_crc_selftest(crc_hw_words);
    bool sw = pod_bringup_crc_selftest(crc32_mpeg2_words);
    // hardware vs software over pseudo-random data
    uint32_t data[64];
    uint32_t x = 0x2545F491u;
    bool same = true;
    for (unsigned n = 0; n <= 64 && same; n++) {
        same = crc_hw_words(data, n) == crc32_mpeg2_words(data, n);
        if (n < 64) {
            x ^= x << 13;
            x ^= x >> 17;
            x ^= x << 5;
            data[n] = x;
        }
    }
    console_printf("[1] CRC vectors: hw %s, sw %s; hw == sw on 0..64 words: %s\r\n", pass_fail(hw),
                   pass_fail(sw), pass_fail(same));
    error_led(!(hw && sw && same));
}

static void test_faults(void) {
    for (int f = 0; f < POD_FAULT_COUNT; f++) {
        char what[64];
        snprintf(what, sizeof what, "[4] fault '%s': silent drop + recovery",
                 pod_fault_str((pod_fault_t)f));
        report(what, pod_bringup_fault(&cmd, (pod_fault_t)f, FAULT_WAIT_US));
    }
}

static void test_commands(void) {
    pod_bringup_cmd_results_t res;
    pod_bringup_commands(&cmd, &res);
    const pod_status_info_t *st = &res.status_info;
    const pod_clock_info_t *clk = &res.clock_info;
    report("[5] GET_STATUS", res.status);
    if (res.status == POD_RES_OK) {
        console_printf("    pod type %u, firmware %u.%u.%u git %07lx%s, mode %u, link rx errors %u, "
                       "dropped cmds %u, dropped rsps %u\r\n",
                       st->pod_type, st->fw_major, st->fw_minor, st->fw_patch,
                       (unsigned long)st->git_hash, st->git_state ? "-dirty" : "", st->mode,
                       st->link_rx_errors, st->link_dropped_cmds, st->link_dropped_rsps);
    }
    report("[5] GET_CLOCK (no target: absent, internal)", res.clock);
    if (res.clock == POD_RES_OK || res.clock == POD_RES_MISMATCH) {
        console_printf("    present %u, internal %u, target %lu Hz, losses %u, glitches %u, "
                       "tick %lu Hz\r\n",
                       clk->present, clk->internal, (unsigned long)pod_clock_hz(clk), clk->losses,
                       clk->glitches, (unsigned long)clk->tick_hz);
    }
    report("[5] READ 128 bytes = 0xFF", res.read);
    report("[5] unassigned code -> ERR_UNKNOWN_CMD", res.unknown);
}

static void test_latency(void) {
    uint32_t min = UINT32_MAX;
    uint32_t max = 0;
    uint64_t sum = 0;
    uint32_t ok = 0;
    for (unsigned i = 0; i < LATENCY_ROUNDS; i++) {
        uint32_t t0 = bsp_cycles();
        pod_result_t r = pod_cmd_echo(&cmd, NULL, 0);
        uint32_t dt = bsp_cycles() - t0;
        if (r != POD_RES_OK) {
            continue;
        }
        ok++;
        sum += dt;
        min = dt < min ? dt : min;
        max = dt > max ? dt : max;
    }
    if (ok == 0) {
        console_printf("[6] latency: no successful round trips\r\n");
        error_led(true);
        return;
    }
    uint32_t avg = (uint32_t)(sum / ok);
    console_printf("[6] latency, 8-byte ECHO, %lu/%u ok: min %lu.%02lu us, avg %lu.%02lu us, "
                   "max %lu.%02lu us (target ~40 us)\r\n",
                   (unsigned long)ok, LATENCY_ROUNDS, (unsigned long)(min / CYCLES_PER_US),
                   (unsigned long)(min % CYCLES_PER_US * 100u / CYCLES_PER_US),
                   (unsigned long)(avg / CYCLES_PER_US),
                   (unsigned long)(avg % CYCLES_PER_US * 100u / CYCLES_PER_US),
                   (unsigned long)(max / CYCLES_PER_US),
                   (unsigned long)(max % CYCLES_PER_US * 100u / CYCLES_PER_US));
}

static void run_suite(void) {
    test_crc();
    report("[2] ECHO known payloads", pod_bringup_echo_known(&cmd));
    test_faults();
    test_commands();
    test_latency();
}

static void print_totals(const pod_bringup_stats_t *s) {
    const pod_client_stats_t *c = &client.stats;
    pod_uart_stats_t u;
    pod_uart_get_stats(&u);
    console_printf("[3] rounds %lu ok %lu mismatch %lu timeout %lu other %lu | sends %lu retries %lu "
                   "crc %lu framing %lu stale %lu | uart frames %lu ore %lu fe %lu ne %lu drop %lu\r\n",
                   (unsigned long)s->rounds, (unsigned long)s->ok, (unsigned long)s->mismatches,
                   (unsigned long)s->timeouts, (unsigned long)s->other_errors,
                   (unsigned long)c->sends, (unsigned long)c->retries, (unsigned long)c->rx_crc,
                   (unsigned long)c->rx_framing, (unsigned long)c->rx_stale,
                   (unsigned long)u.frames, (unsigned long)u.overruns,
                   (unsigned long)u.framing_errors, (unsigned long)u.noise_errors,
                   (unsigned long)u.dropped_frames);
}

int main(void) {
    bsp_init();
    crc_hw_init();
    pod_uart_init();
    bsp_led_set(BSP_LED_BLUE, !bsp_clock_from_hse());

    console_printf("\r\nMcDebugin handheld %s%s - pod link bring-up, USART6 %lu bit/s, clock %s\r\n",
                   MCD_GIT_SHA, MCD_GIT_DIRTY ? "-dirty" : "", (unsigned long)POD_UART_BAUD,
                   bsp_clock_from_hse() ? "HSE" : "HSI (no ST-LINK MCO)");

    pod_client_init(&client, pod_uart_transport(), crc_hw_words, NULL);
    pod_cmd_init(&cmd, &client);
    run_suite();

    pod_bringup_stats_t totals = {0};
    uint32_t seed = 0x13579BDFu;
    uint32_t last_print = bsp_now_us();
    bool button_was_down = false;
    for (;;) {
        uint32_t bad_before = totals.mismatches + totals.timeouts + totals.other_errors;
        pod_bringup_random(&cmd, RANDOM_BATCH, &seed, &totals);
        if (totals.mismatches + totals.timeouts + totals.other_errors != bad_before) {
            error_led(true);
        } else {
            bsp_led_toggle(BSP_LED_GREEN);
        }

        if ((uint32_t)(bsp_now_us() - last_print) >= 1000000u) {
            last_print = bsp_now_us();
            print_totals(&totals);
        }

        bool down = bsp_button_pressed();
        if (down && !button_was_down) {
            bsp_led_set(BSP_LED_RED, false);
            run_suite();
        }
        button_was_down = down;
    }
}
