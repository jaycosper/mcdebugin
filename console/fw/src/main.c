// Console firmware, link bring-up build (protocol/pod-link-protocol.md §7, pod firmware v0.2).
//
// Runs the bring-up tests against the pod and reports on the ST-LINK virtual COM port
// (115200 8N1):
//   1. CRC unit against the spec's test vectors and the software CRC (no pod needed)
//   2. ECHO of known payloads (empty, test vector, full 64 words)
//   3. ECHO with random lengths/payloads ("soak" command, until a key is pressed)
//   4. fault recovery: bad CRC, bad marker, bad length, truncated message
//   5. commands: GET_STATUS, GET_CLOCK, READ 128 bytes (0xFF), unassigned code -> error,
//      background ROM_CRC (start, poll, check the CRC)
//   6. round-trip latency of an 8-byte command (ECHO, empty)
// Tests 1, 2, 4-6 run at boot; then a command line takes over (modules/cli, "help"), with these
// extra commands: bringup (rerun the tests), soak (test 3), stats (link counters), link (LVDS
// transceiver enables), power (pod power: cable +5 V load switch and USB-C pod detect,
// modules/pod_power; mode at boot from MCD_POD_POWER, "on" turns the link on too), pod (switch
// between the real pod on the link and an on-chip fake pod with demo data, src/demo_pod.h, so
// every command can be tried without a pod).
// LEDs: green toggles while soak round trips succeed and on each successful command, red latches
// on any error (cleared by "bringup"), blue = clock from HSI (the ST-LINK 8 MHz MCO was not
// found). B1 (user button) switches the display screen: menu -> status -> mp -> menu.
// Keypad (modules/keypad, bsp keypad_hw.h): scanned every millisecond; F1-F4 under the display
// do what the screen's key bar shows, ESC (A5) goes back to the menu ("key <name>" presses one
// from the command line).
// Display (src/screen.h, console/docs/display.md): the screens of modules/ui_screens (menu at
// start, F1 status, F2 mp: pin monitor, F4 back; "screen" switches), drawn from
// modules/ui_status, which polls the pod every
// 0.5 s while the command line is idle. The panel is chosen at build time (MCD_DISPLAY); "lcd"
// shows and sets its options.
// Field update (pod/docs/fw-update.md §5): at boot, fw_bank finishes or rolls back a console
// self-update (watchdog during a new image's first boot, confirmed once the command line runs);
// then the console waits for the pod's application (the pod's updater boots it ~0.3 s after the
// FPGA loads). "update [check|force]" installs MCDEBUG.UPD from the microSD card (SDIO, read-only
// FAT, bsp sdio_hw.h for the pins); after a console self-update the new firmware goes on with the
// pod from the same card at boot (fw-update.md §5.1 step 3). "sd" shows the card.
#include <stdio.h>
#include <string.h>

#include "bsp.h"
#include "cli.h"
#include "console.h"
#include "crc32_mpeg2.h"
#include "crc_hw.h"
#include "demo_pod.h"
#include "fat_ro.h"
#include "flash_bank_hw.h"
#include "fw_update.h"
#include "keypad.h"
#include "keypad_hw.h"
#include "mcd_version.h"
#include "pod_bringup.h"
#include "pod_fwup.h"
#include "pod_power.h"
#include "pod_power_hw.h"
#include "pod_uart.h"
#include "screen.h"
#if MCD_SD_SPI
#include "sd_spi_hw.h"  // bench: SPI-only microSD module
#else
#include "sdio_hw.h"
#endif
#include "ui_screens.h"
#include "ui_status.h"

#define CYCLES_PER_US  (BSP_SYSCLK_HZ / 1000000u)
#define FAULT_WAIT_US  1000u
#define LATENCY_ROUNDS 1000u
#define RANDOM_BATCH   200u
#define POWER_POLL_US  100000u  // CC and FLT

#ifndef MCD_POD_POWER_BOOT
#define MCD_POD_POWER_BOOT POD_POWER_MODE_ON
#endif

static pod_client_t client;
static display_t *screen;
static pod_cmd_t cmd;
static fake_pod_t fake;  // 128 KB of memory and I/O space
static bool using_fake;
static ui_status_t ui;
static ui_screens_t screens;
static uint32_t uptime_s;
static pod_power_t power;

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
        console_printf(
            "    pod type %u, firmware %u.%u.%u git %07lx%s, mode %u, link rx errors %u, "
            "dropped cmds %u, dropped rsps %u\r\n",
            st->pod_type, st->fw_major, st->fw_minor, st->fw_patch, (unsigned long)st->git_hash,
            st->git_state ? "-dirty" : "", st->mode, st->link_rx_errors, st->link_dropped_cmds,
            st->link_dropped_rsps);
    }
    report("[5] GET_CLOCK (no target: absent, internal)", res.clock);
    if (res.clock == POD_RES_OK || res.clock == POD_RES_MISMATCH) {
        console_printf(
            "    present %u, internal %u, target %lu Hz, losses %u, glitches %u, "
            "tick %lu Hz\r\n",
            clk->present, clk->internal, (unsigned long)pod_clock_hz(clk), clk->losses,
            clk->glitches, (unsigned long)clk->tick_hz);
    }
    report("[5] READ 128 bytes = 0xFF", res.read);
    report("[5] unassigned code -> ERR_UNKNOWN_CMD", res.unknown);
    report("[5] ROM_CRC 0000-00FF x2 (background test)", res.rom_crc);
    const pod_test_status_t *ts = &res.test_status;
    if (res.rom_crc == POD_RES_OK || res.rom_crc == POD_RES_MISMATCH) {
        console_printf("    passes %lu, done %u, crc %08lx, first %08lx, changed %u\r\n",
                       (unsigned long)ts->passes, ts->done, (unsigned long)ts->crc_last,
                       (unsigned long)ts->crc_first, ts->crc_changed);
    }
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
    console_printf(
        "[6] latency, 8-byte ECHO, %lu/%u ok: min %lu.%02lu us, avg %lu.%02lu us, "
        "max %lu.%02lu us (target ~40 us)\r\n",
        (unsigned long)ok, LATENCY_ROUNDS, (unsigned long)(min / CYCLES_PER_US),
        (unsigned long)(min % CYCLES_PER_US * 100u / CYCLES_PER_US),
        (unsigned long)(avg / CYCLES_PER_US),
        (unsigned long)(avg % CYCLES_PER_US * 100u / CYCLES_PER_US),
        (unsigned long)(max / CYCLES_PER_US),
        (unsigned long)(max % CYCLES_PER_US * 100u / CYCLES_PER_US));
}

// Pod link counters (status, display) count from the end of the last bring-up run: its fault
// tests make the pod drop 4 commands on purpose.
static pod_link_base_t link_base;

static void run_suite(void) {
    if (!using_fake && !power.on) {
        console_printf("bring-up tests skipped: pod power is off (power %s%s)\r\n",
                       pod_power_mode_str(power.mode), power.fault ? ", FAULT" : "");
        return;
    }
    bsp_led_set(BSP_LED_RED, false);
    test_crc();
    report("[2] ECHO known payloads", pod_bringup_echo_known(&cmd));
    test_faults();
    test_commands();
    test_latency();
    pod_status_info_t st;
    if (pod_cmd_get_status(&cmd, &st) == POD_RES_OK) {
        pod_link_base_set(&link_base, &st);
    }
}

static void print_totals(const pod_bringup_stats_t *s) {
    if (s != NULL) {
        console_printf("[3] rounds %lu ok %lu mismatch %lu timeout %lu other %lu\r\n",
                       (unsigned long)s->rounds, (unsigned long)s->ok, (unsigned long)s->mismatches,
                       (unsigned long)s->timeouts, (unsigned long)s->other_errors);
    }
    const pod_client_stats_t *c = &client.stats;
    pod_uart_stats_t u;
    pod_uart_get_stats(&u);
    console_printf(
        "link: sends %lu retries %lu crc %lu framing %lu stale %lu | uart frames %lu ore %lu "
        "fe %lu ne %lu drop %lu\r\n",
        (unsigned long)c->sends, (unsigned long)c->retries, (unsigned long)c->rx_crc,
        (unsigned long)c->rx_framing, (unsigned long)c->rx_stale, (unsigned long)u.frames,
        (unsigned long)u.overruns, (unsigned long)u.framing_errors, (unsigned long)u.noise_errors,
        (unsigned long)u.dropped_frames);
}

// ---- Command line ----

// Esc or Ctrl-C stops a waiting test or soak; other type-ahead stays for the command line.
static bool abort_key(void *ctx) {
    (void)ctx;
    flash_bank_watchdog_kick();  // polled by every long-running command
    return console_abort_requested();
}

// Test 3: random ECHOs until Esc / Ctrl-C (or the given number of batches).
static void soak(uint32_t batches) {
    static uint32_t seed = 0x13579BDFu;
    pod_bringup_stats_t totals = {0};
    uint32_t last_print = bsp_now_us();
    console_printf("soak: random ECHOs, Esc or Ctrl-C stops\r\n");
    for (uint32_t b = 0; batches == 0 || b < batches; b++) {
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
        if (abort_key(NULL)) {
            break;
        }
    }
    print_totals(&totals);
}

// link [on|off|tx on|tx off|rx on|rx off]: LVDS transceiver enables
static void link_command(cli_t *c, int argc, char **argv) {
    bool ok = true;
    // the pod has no fail-safe bias: its input must stay driven while it is powered
    bool driver_off = (argc == 2 && strcmp(argv[1], "off") == 0) ||
                      (argc == 3 && strcmp(argv[1], "tx") == 0 && strcmp(argv[2], "off") == 0);
    if (driver_off && power.on) {
        cli_printf(c, "pod is powered: 'power off' first (its link input must stay driven)\r\n");
        c->errors++;
        return;
    }
    if (argc == 2 && strcmp(argv[1], "on") == 0) {
        pod_uart_link_enable(true);
    } else if (argc == 2 && strcmp(argv[1], "off") == 0) {
        pod_uart_link_enable(false);
    } else if (argc == 3 && (strcmp(argv[2], "on") == 0 || strcmp(argv[2], "off") == 0) &&
               (strcmp(argv[1], "tx") == 0 || strcmp(argv[1], "rx") == 0)) {
        bool on = strcmp(argv[2], "on") == 0;
        if (argv[1][0] == 't') {
            pod_uart_set_driver(on);
        } else {
            pod_uart_set_receiver(on);
        }
    } else if (argc != 1) {
        ok = false;
    }
    if (!ok) {
        cli_printf(c, "usage: link [on|off] | link tx|rx on|off\r\n");
        c->errors++;
        return;
    }
    cli_printf(c, "link driver (DE, PF15) %s, receiver (RE, PF14) %s\r\n",
               pod_uart_driver_on() ? "on" : "off", pod_uart_receiver_on() ? "on" : "off");
}

// power [on|off|auto]: pod power mode; shows EN, FLT and the CC lines
static void power_command(cli_t *c, int argc, char **argv) {
    pod_power_mode_t mode;
    if (argc == 2 && pod_power_mode_parse(argv[1], &mode)) {
        pod_power_set_mode(&power, mode);
    } else if (argc != 1) {
        cli_printf(c, "usage: power [on|off|auto]\r\n");
        c->errors++;
        return;
    }
    if (argc == 1) {
        pod_power_update(&power);  // fresh CC and FLT readings
    }
    cli_printf(c,
               "pod power %s, mode %s%s; EN (PE13) %s, FLT (PE11) %s; on %lu times, faults %lu\r\n",
               power.on ? "on" : "off", pod_power_mode_str(power.mode),
               power.fault ? ", FAULT latched" : "", pod_power_hw_switch_on() ? "high" : "low",
               power.hw->switch_fault(power.hw->ctx) ? "asserted" : "ok",
               (unsigned long)power.power_ons, (unsigned long)power.faults);
    cli_printf(c, "CC1 (PA3) %u mV %s, CC2 (PC0) %u mV %s -> %s\r\n", power.cc_mv[0],
               pod_cc_str(power.cc[0]), power.cc_mv[1], pod_cc_str(power.cc[1]),
               power.detected ? "pod detected" : "no pod");
}

// Point the client at the real pod (USART6 link) or the on-chip fake pod. Client counters restart.
static void select_pod(bool use_fake) {
    if (use_fake && !using_fake) {
        demo_pod_init(&fake);
    }
    using_fake = use_fake;
    pod_client_init(&client, use_fake ? &fake.transport : pod_uart_transport(), crc_hw_words, NULL);
    pod_cmd_init(&cmd, &client);
    ui_status_init(&ui, &client, use_fake);
    ui.link_base = &link_base;
    ui.power = &power;
    link_base.valid = false;  // another pod: raw counts until the next bring-up run
}

// pod [real|fake|reset|fault ...]
static void pod_command(cli_t *c, int argc, char **argv) {
    if (argc == 2 && strcmp(argv[1], "real") == 0) {
        select_pod(false);
    } else if (argc == 2 && strcmp(argv[1], "fake") == 0) {
        select_pod(true);
    } else if (argc > 1) {
        if (!using_fake) {
            cli_printf(c, "pod %s: only for the fake pod (pod fake)\r\n", argv[1]);
            c->errors++;
        } else if (!demo_pod_command(c, &fake, argc - 1, argv + 1)) {
            cli_printf(c, "usage: pod [real | fake | reset | fault ...]\r\n");
            c->errors++;
        }
        return;
    }
    cli_printf(c, "pod: %s\r\n",
               using_fake ? "fake (on-chip, demo data; simulated time)" : "real (USART6 link)");
}

// rate [pins|status|echo] [n]: back-to-back command rate, timed with the cycle counter
static void rate_command(cli_t *c, int argc, char **argv) {
    const char *what = argc > 1 ? argv[1] : "pins";
    uint32_t n = 10000;
    if ((argc > 2 && (!cli_parse_num(argv[2], &n) || n == 0)) || argc > 3 ||
        (strcmp(what, "pins") != 0 && strcmp(what, "status") != 0 && strcmp(what, "echo") != 0)) {
        cli_printf(c, "usage: rate [pins|status|echo] [n]  (n hex, #decimal; default #10000)\r\n");
        c->errors++;
        return;
    }
    uint32_t ok = 0;
    uint32_t min = UINT32_MAX;
    uint32_t max = 0;
    uint64_t total = 0;
    pod_pins_t pins;
    pod_status_info_t st;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t t0 = bsp_cycles();
        pod_result_t r = strcmp(what, "pins") == 0     ? pod_cmd_get_pins(&cmd, &pins)
                         : strcmp(what, "status") == 0 ? pod_cmd_get_status(&cmd, &st)
                                                       : pod_cmd_echo(&cmd, NULL, 0);
        uint32_t dt = bsp_cycles() - t0;
        total += dt;
        if (r == POD_RES_OK) {
            ok++;
            min = dt < min ? dt : min;
            max = dt > max ? dt : max;
        }
    }
    if (ok == 0) {
        cli_printf(c, "rate %s: no successful commands\r\n", what);
        c->errors++;
        return;
    }
    uint32_t avg_ns = (uint32_t)(total * 1000u / n / CYCLES_PER_US);
    cli_printf(c,
               "rate %s: %lu/%lu ok, per command min %lu.%02lu us, avg %lu.%03lu us, max %lu.%02lu "
               "us -> %lu per second\r\n",
               what, (unsigned long)ok, (unsigned long)n, (unsigned long)(min / CYCLES_PER_US),
               (unsigned long)(min % CYCLES_PER_US * 100u / CYCLES_PER_US),
               (unsigned long)(avg_ns / 1000u), (unsigned long)(avg_ns % 1000u),
               (unsigned long)(max / CYCLES_PER_US),
               (unsigned long)(max % CYCLES_PER_US * 100u / CYCLES_PER_US),
               (unsigned long)(1000000000u / avg_ns));
}

// lcd [panel options]: the panel's own settings, then the status poll counts
static void lcd_command(cli_t *c, int argc, char **argv) {
    if (argc == 2 && strcmp(argv[1], "help") == 0) {
        for (const char *const *h = screen_help; *h != NULL; h++) {
            cli_printf(c, "%s\r\n", *h);
        }
        return;
    }
    if (!screen_command(c, argc, argv)) {
        c->errors++;
        return;
    }
    ui_screens_invalidate(&screens);  // settings or a test pattern may have changed the screen
    ui_screens_draw(&screens, &ui, screen);
    cli_printf(c, "status: %s, %lu polls, %lu failed\r\n", ui_conn_str(ui.conn),
               (unsigned long)ui.polls, (unsigned long)ui.fails);
}

// A key from the keypad (or "key"): F1-F4 act on the screen, ESC goes back to the menu; the
// other keys (hex, arrows, ENTER) have no use yet.
static void key_pressed(keypad_key_t k) {
    const bool changed = (k >= KEY_F1 && k <= KEY_F4) ? ui_screens_fkey(&screens, (int)(k - KEY_F1))
                         : k == KEY_ESC               ? ui_screens_back(&screens)
                                                      : false;
    if (changed) {
        ui_screens_draw(&screens, &ui, screen);
    }
}

// key <name>: as if the key were pressed
static void key_command(cli_t *c, int argc, char **argv) {
    keypad_key_t k;
    if (argc != 2 || !keypad_key_parse(argv[1], &k)) {
        cli_printf(c, "usage: key F1-F4|0-F|UP|LEFT|RIGHT|DOWN|ESC|ENTER (or A1-A5)\r\n");
        c->errors++;
        return;
    }
    key_pressed(k);
    cli_printf(c, "key %s, screen %s\r\n", keypad_key_name(k), ui_screen_name(screens.screen));
}

// screen [menu|status|mp]
static void screen_select_command(cli_t *c, int argc, char **argv) {
    ui_screen_t sc;
    if (argc == 2 && ui_screen_parse(argv[1], &sc)) {
        ui_screens_select(&screens, sc);
        ui_screens_draw(&screens, &ui, screen);
    } else if (argc != 1) {
        cli_printf(c, "usage: screen [menu|status|mp]\r\n");
        c->errors++;
        return;
    }
    cli_printf(c, "screen %s (%d x %d)\r\n", ui_screen_name(screens.screen), screen->width,
               screen->height);
}

// ---- Field update ----

static void report_boot(fw_bank_boot_t b, const fw_bank_trial_t *t) {
    const char *what = b == FW_BANK_BOOT_TRIAL         ? "first boot (watchdog on)"
                       : b == FW_BANK_BOOT_ROLLED_BACK ? "did not start: rolled back"
                       : b == FW_BANK_BOOT_NOT_STARTED ? "was not started by the bootloader"
                                                       : NULL;
    if (what == NULL) {
        return;
    }
    console_printf("update: new firmware %lu.%lu.%lu %s, running bank %u\r\n",
                   (unsigned long)(t->version >> 16 & 0xFFu),
                   (unsigned long)(t->version >> 8 & 0xFFu), (unsigned long)(t->version & 0xFFu),
                   what, flash_bank_hw()->active_bank(NULL));
    error_led(b != FW_BANK_BOOT_TRIAL);
}

static void delay_kick(void *ctx, uint32_t us) {
    (void)ctx;
    bsp_delay_us(us);
    flash_bank_watchdog_kick();
}

// After pod power-on: the pod's updater checks its application and boots it (fw-update.md §5.3).
static void wait_pod_app(void) {
    if (using_fake || !power.on) {
        return;
    }
    const pod_fwup_ops_t ops = {NULL, delay_kick, NULL, NULL};
    uint32_t t0 = bsp_now_us();
    pod_fwup_wait_t w = pod_fwup_wait_app(&cmd, &ops, POD_FWUP_WAIT_LIMIT_US);
    uint32_t ms = (bsp_now_us() - t0) / 1000u;
    if (w == POD_FWUP_WAIT_APP) {
        console_printf("pod application answers after %lu ms\r\n", (unsigned long)ms);
    } else if (w == POD_FWUP_WAIT_UPDATER) {
        console_printf("pod: only its updater answers (no valid application): update it\r\n");
        error_led(true);
    } else {
        console_printf("pod: no answer within %lu ms\r\n", (unsigned long)ms);
    }
}

// ---- microSD and the update command ----

#define UPDATE_FILE "MCDEBUG.UPD"

static fat_t fat;
static fat_file_t pkg_file;

#if MCD_SD_SPI
static sd_spi_t sd;

static bool sd_blk_read(void *ctx, uint32_t lba, void *buf, uint32_t count) {
    (void)ctx;
    return sd_spi_read(&sd, lba, buf, count) == SD_OK;
}

static sd_result_t sd_start(bool verbose) {
    sd_result_t r = sd_spi_init(&sd, sd_spi_hw_bus(), SD_SPI_HW_DATA_HZ);
    if (r == SD_OK && verbose) {
        console_printf("sd: %s, %lu MB, SPI mode (bench), %lu retries, %lu CRC errors\r\n",
                       sd.high_capacity ? "SDHC/SDXC" : (sd.v2 ? "SDSC v2" : "SDSC v1"),
                       (unsigned long)(sd.blocks / 2048u), (unsigned long)sd.retries,
                       (unsigned long)sd.crc_errors);
    }
    return r;
}
#else
static sd_card_t sd;

static bool sd_blk_read(void *ctx, uint32_t lba, void *buf, uint32_t count) {
    (void)ctx;
    return sd_card_read(&sd, lba, buf, count) == SD_OK;
}

static sd_result_t sd_start(bool verbose) {
    sd_result_t r = sd_card_init(&sd, sdio_hw_host(), SDIO_HW_DATA_HZ);
    if (r != SD_OK) {
        console_printf("sd: card detect %s\r\n", sdio_hw_card_detect() ? "closed" : "open");
    } else if (verbose) {
        console_printf("sd: %s, %lu MB, %s bus, %lu read retries\r\n",
                       sd.high_capacity ? "SDHC/SDXC" : (sd.v2 ? "SDSC v2" : "SDSC v1"),
                       (unsigned long)(sd.blocks / 2048u), sd.wide ? "4-bit" : "1-bit",
                       (unsigned long)sd.retries);
    }
    return r;
}
#endif

static const fat_blk_t sd_blk = {NULL, sd_blk_read};

// Card, file system and the package file; prints what fails. verbose: card details too.
static bool open_package(bool verbose) {
    sd_result_t r = sd_start(verbose);
    if (r != SD_OK) {
        console_printf("sd: %s\r\n", sd_result_str(r));
        return false;
    }
    fat_result_t f = fat_mount(&fat, &sd_blk);
    if (f == FAT_OK) {
        if (verbose) {
            console_printf("sd: FAT%u, %lu clusters of %u KB\r\n", fat.type,
                           (unsigned long)fat.clusters, fat.sec_per_clus / 2u);
        }
        f = fat_open(&fat, UPDATE_FILE, &pkg_file);
    }
    if (f != FAT_OK) {
        console_printf("sd: %s: %s\r\n", UPDATE_FILE, fat_result_str(f));
        return false;
    }
    console_printf("sd: %s, %lu bytes\r\n", UPDATE_FILE, (unsigned long)pkg_file.size);
    return true;
}

static bool pkg_read(void *ctx, uint32_t off, void *buf, uint32_t n) {
    return fat_read(ctx, off, buf, n) == FAT_OK;
}

static pod_power_mode_t power_mode_before;

// pod_fwup recovery: pod power off, then back to the mode it had (on if it was off).
static void update_pod_power(void *ctx, bool on) {
    (void)ctx;
    if (!on) {
        power_mode_before = power.mode;
        pod_power_set_mode(&power, POD_POWER_MODE_OFF);
    } else {
        pod_power_set_mode(&power, power_mode_before == POD_POWER_MODE_OFF ? POD_POWER_MODE_ON
                                                                           : power_mode_before);
    }
}

static void update_out(void *ctx, const char *s, size_t n) {
    (void)ctx;
    console_write(s, n);
}

static void update_tick(void *ctx) {
    (void)ctx;
    flash_bank_watchdog_kick();
    bsp_led_toggle(BSP_LED_GREEN);
}

// Run the update from the card. Does not return after a console self-update (reset).
static bool run_update(bool check_only, bool force) {
    if (!open_package(false)) {
        return false;
    }
    if (!check_only && using_fake) {
        console_printf("pod: the fake pod is selected: 'pod real' first\r\n");
        return false;
    }
    if (!check_only && !power.on) {
        console_printf("pod power is off: 'power on' first\r\n");
        return false;
    }
    const fw_pkg_reader_t rd = {&pkg_file, pkg_file.size, pkg_read};
    const pod_fwup_ops_t ops = {NULL, delay_kick, update_pod_power, NULL};
    const fw_update_cfg_t cfg = {
        .pkg = &rd,
        .cmd = &cmd,
        .pod_ops = &ops,
        .bank_hw = flash_bank_hw(),
        .trial = flash_bank_trial(),
        .console_version =
            FW_PKG_VERSION(MCD_FW_VERSION_MAJOR, MCD_FW_VERSION_MINOR, MCD_FW_VERSION_PATCH),
        .console_git_id = MCD_GIT_ID,
        .force = force,
        .check_only = check_only,
        .write = update_out,
        .tick = update_tick,
    };
    fw_update_result_t r = fw_update_run(&cfg);
    link_base.valid = false;  // the pod restarted
    bool ok = r == FW_UPDATE_DONE || r == FW_UPDATE_NOTHING;
    console_printf("update: %s\r\n",
                   ok ? (r == FW_UPDATE_DONE ? "done" : "nothing to do") : "FAILED");
    error_led(!ok);
    return ok;
}

// update [check|force]
static void update_command(cli_t *c, int argc, char **argv) {
    bool check = argc == 2 && strcmp(argv[1], "check") == 0;
    bool force = argc == 2 && strcmp(argv[1], "force") == 0;
    if (argc > 2 || (argc == 2 && !check && !force)) {
        cli_printf(c, "usage: update [check|force]\r\n");
        c->errors++;
        return;
    }
    if (!run_update(check, force)) {
        c->errors++;
    }
}

static bool app_commands(cli_t *c, int argc, char **argv) {
    if (strcmp(argv[0], "bringup") == 0) {
        run_suite();
    } else if (strcmp(argv[0], "soak") == 0) {
        uint32_t n = 0;
        if (argc > 1 && !cli_parse_num(argv[1], &n)) {
            cli_printf(c, "usage: soak [batches of %u]\r\n", RANDOM_BATCH);
            return true;
        }
        soak(n);
    } else if (strcmp(argv[0], "stats") == 0) {
        print_totals(NULL);
    } else if (strcmp(argv[0], "link") == 0) {
        link_command(c, argc, argv);
    } else if (strcmp(argv[0], "power") == 0) {
        power_command(c, argc, argv);
    } else if (strcmp(argv[0], "pod") == 0) {
        pod_command(c, argc, argv);
    } else if (strcmp(argv[0], "rate") == 0) {
        rate_command(c, argc, argv);
    } else if (strcmp(argv[0], "lcd") == 0) {
        lcd_command(c, argc, argv);
    } else if (strcmp(argv[0], "screen") == 0) {
        screen_select_command(c, argc, argv);
    } else if (strcmp(argv[0], "key") == 0) {
        key_command(c, argc, argv);
    } else if (strcmp(argv[0], "sd") == 0) {
        if (!open_package(true)) {
            c->errors++;
        }
    } else if (strcmp(argv[0], "update") == 0) {
        update_command(c, argc, argv);
    } else {
        return false;
    }
    return true;
}

static void console_out(void *ctx, const char *s, size_t n) {
    (void)ctx;
    console_write(s, n);
}

int main(void) {
    bsp_init();
    crc_hw_init();
    pod_uart_init();
#if MCD_SD_SPI
    sd_spi_hw_init();
#else
    sdio_hw_init();
#endif
    pod_power_hw_init();
    keypad_hw_init();
    pod_power_init(&power, pod_power_hw());
    bsp_led_set(BSP_LED_BLUE, !bsp_clock_from_hse());
    fw_bank_trial_t *trial = flash_bank_trial();
    fw_bank_trial_t trial_copy = *trial;  // fw_bank_boot clears what it reports
    fw_bank_boot_t boot = fw_bank_boot(flash_bank_hw(), trial);  // resets on a rollback

    console_printf(
        "\r\nMcDebugin console %s%s on %s - pod link bring-up, %s %lu bit/s, clock %s\r\n",
        MCD_GIT_SHA, MCD_GIT_DIRTY ? "-dirty" : "", BSP_BOARD_NAME, BSP_POD_LINK_NAME,
        (unsigned long)POD_UART_BAUD,
        bsp_clock_from_hse() ? BSP_CLOCK_OK_NAME : BSP_CLOCK_BAD_NAME);

    screen = screen_init();
    ui_screens_init(&screens, MCD_GIT_DIRTY ? MCD_GIT_SHA "+" : MCD_GIT_SHA);
    pod_power_set_mode(&power, MCD_POD_POWER_BOOT);  // on: link + switch, then config wait
    report_boot(boot, &trial_copy);
    console_printf("pod power %s (mode %s)\r\n", power.on ? "on" : "off",
                   pod_power_mode_str(power.mode));
    select_pod(false);
    wait_pod_app();
    ui_screens_draw(&screens, &ui, screen);
    run_suite();

    static cli_t cli;
    const cli_io_t io = {
        .write = console_out,
        .abort_requested = abort_key,
        .extra = app_commands,
        .extra_help =
            "  bringup                        rerun the link bring-up tests\r\n"
            "  soak [batches]                 random ECHOs until Esc / Ctrl-C\r\n"
            "  stats                          link and UART counters\r\n"
            "  rate [pins|status|echo] [n]    back-to-back command rate (default pins, #10000)\r\n"
            "  screen [menu|status|mp]        display screen: menu, status, mp (pin monitor)\r\n"
            "  key <F1..F4|0-F|UP|DOWN|...>   press a keypad key (or its board label A1-A5)\r\n"
            "  lcd [help | panel options]     display panel: settings, poll counts\r\n"
            "  link [on|off] | link tx|rx on|off   LVDS transceiver enables\r\n"
            "  power [on|off|auto]            pod power (cable +5 V); auto = USB-C pod detect\r\n"
            "  pod [real|fake]                talk to the real pod (link) or a fake "
            "one\r\n"
            "  sd                             microSD card, file system, " UPDATE_FILE
            "\r\n"
            "  update [check|force]           field update from " UPDATE_FILE
            " on the microSD card\r\n" DEMO_POD_HELP,
    };
    cli_init(&cli, &io, &cmd);
    cli.link_base = &link_base;
    if (boot == FW_BANK_BOOT_TRIAL) {
#if MCD_TEST_NO_CONFIRM
        console_printf("update: TEST BUILD, not confirming; watchdog reset in ~33 s\r\n");
        for (;;) {
        }
#endif
        fw_bank_confirm(trial);  // got this far: keep the new firmware
        console_printf("update: new firmware confirmed, continuing with the pod\r\n");
        run_update(false, false);  // §5.1 step 3: the pod from the same package
    }
    console_printf("type help for commands\r\n");
    cli_prompt(&cli);

    ui_button_t b1 = {0};
    static keypad_t keys;
    keypad_init(&keys);
    uint32_t key_scan_us = bsp_now_us();
    unsigned errors_seen = 0;
    uint32_t last_us = bsp_now_us();
    uint32_t uptime_mark_us = 0;  // TIM2 counts from boot
    uint32_t power_poll_us = bsp_now_us();
    for (;;) {
        flash_bank_watchdog_kick();
        // the fake pod's time follows real time while idle (background tests, watchdog kicks)
        uint32_t now_us = bsp_now_us();
        if (using_fake && now_us - last_us >= 1000u) {
            fake_pod_advance(&fake, now_us - last_us > 2000u ? 2000u : now_us - last_us);
        }
        if (now_us - last_us >= 1000u) {
            last_us = now_us;
        }
        // pod power: CC attach/detach (auto) and load-switch faults
        if (now_us - power_poll_us >= POWER_POLL_US) {
            power_poll_us = now_us;
            if (pod_power_update(&power)) {
                link_base.valid = false;  // a pod that was powered off restarts its counters
            }
        }
        // display: poll the pod every 0.5 s between commands (prints nothing), redraw what changed
        if (now_us - uptime_mark_us >= 1000000u) {
            uptime_mark_us += 1000000u;
            uptime_s++;
        }
        if (ui_status_poll(&ui, now_us, pod_uart_driver_on() && pod_uart_receiver_on())) {
            screens.uptime_s = uptime_s;
            ui_screens_draw(&screens, &ui, screen);
        }
        int ch = console_getc();
        if (ch >= 0) {
            cli_input(&cli, (char)ch);
            if (ch == '\r' || ch == '\n') {
                if (cli.errors != errors_seen) {
                    errors_seen = cli.errors;
                    error_led(true);
                } else {
                    bsp_led_toggle(BSP_LED_GREEN);
                }
            }
        }
        // keypad: scan every millisecond, act on each new press
        if (now_us - key_scan_us >= 1000u) {
            key_scan_us = now_us;
            keypad_update(&keys, keypad_hw_scan(), now_us);
            for (keypad_key_t k; (k = keypad_next(&keys)) != KEY_NONE;) {
                key_pressed(k);
            }
        }
        // B1: next screen, drawn right away (the pod data is from the last poll)
        if (ui_button_update(&b1, bsp_button_pressed(), now_us)) {
            ui_screens_next(&screens);
            ui_screens_draw(&screens, &ui, screen);
        }
    }
}
