// Handheld firmware, link bring-up build (docs/pod-link-protocol.md §7).
//
// Runs the bring-up tests against the pod's echo loopback and reports on the ST-LINK virtual COM
// port (115200 8N1):
//   1. CRC unit against the spec's test vectors (no pod needed)
//   2. echo of the two test-vector messages
//   3. random lengths/payloads, continuously; totals printed every second
//   4. fault recovery: bad CRC, bad marker, bad length, truncated message
//   5. round-trip latency of an 8-byte command
// LEDs: green toggles while round trips succeed, red latches on any error, blue = clock from HSI
// (the ST-LINK 8 MHz MCO was not found). Press B1 to rerun tests 1, 2, 4 and 5.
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

static const char *pass_fail(bool ok) { return ok ? "PASS" : "FAIL"; }

static void error_led(bool error) {
    if (error) {
        bsp_led_set(BSP_LED_RED, true);
    }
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

static void test_echo_vectors(void) {
    pod_status_t st = pod_bringup_echo_vectors(&client);
    console_printf("[2] echo test vectors: %s (%s)\r\n", pass_fail(st == POD_OK),
                   pod_status_str(st));
    error_led(st != POD_OK);
}

static void test_faults(void) {
    for (int f = 0; f < POD_FAULT_COUNT; f++) {
        pod_status_t st = pod_bringup_fault(&client, (pod_fault_t)f, FAULT_WAIT_US);
        console_printf("[4] fault '%s': silent drop + recovery %s (%s)\r\n",
                       pod_fault_str((pod_fault_t)f), pass_fail(st == POD_OK),
                       pod_status_str(st));
        error_led(st != POD_OK);
    }
}

static void test_latency(void) {
    uint32_t min = UINT32_MAX;
    uint32_t max = 0;
    uint64_t sum = 0;
    uint32_t ok = 0;
    pod_response_t rsp;
    for (unsigned i = 0; i < LATENCY_ROUNDS; i++) {
        uint32_t t0 = bsp_cycles();
        pod_status_t st = pod_client_transact(&client, 0x01, NULL, 0, &rsp);
        uint32_t dt = bsp_cycles() - t0;
        if (st != POD_OK) {
            continue;
        }
        ok++;
        sum += dt;
        min = dt < min ? dt : min;
        max = dt > max ? dt : max;
    }
    if (ok == 0) {
        console_printf("[5] latency: no successful round trips\r\n");
        error_led(true);
        return;
    }
    uint32_t avg = (uint32_t)(sum / ok);
    console_printf("[5] latency, 8-byte command, %lu/%u ok: min %lu.%02lu us, avg %lu.%02lu us, "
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
    test_echo_vectors();
    test_faults();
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
    run_suite();

    pod_bringup_stats_t totals = {0};
    uint32_t seed = 0x13579BDFu;
    uint32_t last_print = bsp_now_us();
    bool button_was_down = false;
    for (;;) {
        uint32_t bad_before = totals.mismatches + totals.timeouts + totals.other_errors;
        pod_bringup_random(&client, RANDOM_BATCH, &seed, &totals);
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
