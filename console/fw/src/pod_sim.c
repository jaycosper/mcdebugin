// Host simulator: the console's debug command line (modules/cli) in a terminal, talking to the
// demo fake pod (src/demo_pod.h) instead of the LVDS link. "make sim" builds and runs it.
//
// On a terminal, input is read a key at a time without echo (the command line echoes, like on
// the board); Ctrl-C discards the line, Ctrl-D or "quit" exits, and Esc or Ctrl-C stops a waiting
// test. With input from a pipe or file the lines are run in order, e.g.
//   printf 'rd 0 40\nromcrc 0 1fff 1\n' | _build/host/pod_sim
//
// "update <file>" runs the field update (modules/fw_update) from a package file (tools/
// make_update_pkg.py) against the fake pod's updater model and configuration flash; the console
// entry is only reported (no flash banks here). Simulated time, so it takes no real time.
#define _POSIX_C_SOURCE 200809L  // clock_gettime, poll

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "cli.h"
#include "crc32_mpeg2.h"
#include "demo_pod.h"
#include "display.h"
#include "fw_update.h"
#include "keypad.h"
#include "mcd_version.h"
#include "ui_screens.h"
#include "ui_status.h"

static fake_pod_t pod;
static struct termios saved_tty;
static bool tty_raw;
static bool quit;
static pod_client_t client;
static ui_status_t ui;
static ui_screens_t screens;

// "lcd": the selected screen on an 84 x 48 display (two pixel rows per
// character, half blocks). "lcd ppm <file>": as the 480 x 320 TFT would show it, as a PPM
// image. Both after a fresh poll of the fake pod.
static void write_ppm(cli_t *c, const char *path, const display_fb16_t *fb) {
    FILE *f = fopen(path, "wb");
    if (f == NULL) {
        cli_printf(c, "cannot write %s\r\n", path);
        c->errors++;
        return;
    }
    fprintf(f, "P6\n%d %d\n255\n", fb->display.width, fb->display.height);
    for (int i = 0; i < fb->display.width * fb->display.height; i++) {
        uint16_t v = fb->buf[i];
        unsigned char rgb[3] = {(unsigned char)((v >> 8) & 0xF8u),
                                (unsigned char)((v >> 3) & 0xFCu),
                                (unsigned char)((v << 3) & 0xF8u)};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    cli_printf(c, "%s screen, %d x %d, written to %s\r\n", ui_screen_name(screens.screen),
               fb->display.width, fb->display.height, path);
}

static void show_lcd(cli_t *c, int argc, char **argv) {
    ui_status_poll(&ui, ui.last_poll_us + UI_STATUS_POLL_US, true);
    ui_screens_invalidate(&screens);  // a fresh framebuffer each time
    if (argc >= 3 && strcmp(argv[1], "ppm") == 0) {
        static uint16_t px[480 * 320];
        static display_fb16_t fb;
        display_fb16_init(&fb, px, 480, 320);
        ui_screens_draw(&screens, &ui, &fb.display);
        write_ppm(c, argv[2], &fb);
        return;
    }
    static uint8_t buf[84 * 6];
    static display_mono_t m;
    display_mono_init(&m, buf, 84, 48, NULL, NULL);
    ui_screens_draw(&screens, &ui, &m.display);
    static const char *const kHalf[4] = {" ", "▀", "▄", "█"};
    char edge[86];
    memset(edge, '-', sizeof edge);
    edge[0] = '+';
    edge[85] = '\0';
    cli_printf(c, "%s+\r\n", edge);
    for (int y = 0; y < 48; y += 2) {
        cli_printf(c, "|");
        for (int x = 0; x < 84; x++) {
            unsigned v = (display_mono_pixel(&m, x, y) ? 1u : 0u) |
                         (display_mono_pixel(&m, x, y + 1) ? 2u : 0u);
            cli_printf(c, "%s", kHalf[v]);
        }
        cli_printf(c, "|\r\n");
    }
    cli_printf(c, "%s+\r\n", edge);
}

static void restore_tty(void) {
    if (tty_raw) {
        tcsetattr(STDIN_FILENO, TCSANOW, &saved_tty);
        tty_raw = false;
    }
}

static void raw_tty(void) {
    if (!isatty(STDIN_FILENO) || tcgetattr(STDIN_FILENO, &saved_tty) != 0) {
        return;
    }
    struct termios t = saved_tty;
    t.c_lflag &= ~(tcflag_t)(ICANON | ECHO | ISIG);
    t.c_cc[VMIN] = 1;
    t.c_cc[VTIME] = 0;
    if (tcsetattr(STDIN_FILENO, TCSANOW, &t) == 0) {
        tty_raw = true;
        atexit(restore_tty);
    }
}

static void write_out(void *ctx, const char *s, size_t n) {
    (void)ctx;
    fwrite(s, 1, n, stdout);
    fflush(stdout);
}

// Keys typed while a test waits: kept for the command line, except an Esc / Ctrl-C that stops it.
static unsigned char typeahead[256];
static size_t typeahead_n;

// Esc or Ctrl-C stops a waiting test, but only on a terminal (from a pipe, everything is input).
// Only that key is removed; other keys stay for the command line.
static bool key_pressed(void *ctx) {
    (void)ctx;
    if (!tty_raw) {
        return false;
    }
    struct pollfd fd = {.fd = STDIN_FILENO, .events = POLLIN};
    while (typeahead_n < sizeof typeahead && poll(&fd, 1, 0) > 0) {
        unsigned char c;
        if (read(STDIN_FILENO, &c, 1) != 1) {
            break;
        }
        typeahead[typeahead_n++] = c;
    }
    for (size_t i = 0; i < typeahead_n; i++) {
        if (typeahead[i] == 0x1Bu || typeahead[i] == 0x03u) {
            typeahead_n--;
            memmove(typeahead + i, typeahead + i + 1u, typeahead_n - i);
            return true;
        }
    }
    return false;
}

// ---- update <file> [check|force] ----

static uint8_t pod_flash[POD_FW_FLASH_SIZE];

// The fake pod gets a configuration flash on first use: a small application reporting the
// demo pod's status words.
static void fake_pod_flash(void) {
    if (pod.fw.flash != NULL) {
        return;
    }
    static uint8_t img[4096];
    memset(img, 0x3C, sizeof img);
    const uint32_t w0 = 1u | (0u << 8) | (1u << 16), w1 = 0x0000000Fu;  // Z80 pod 0.1.0
    for (int i = 0; i < 4; i++) {
        img[i] = (uint8_t)(w0 >> (8 * i));
        img[4 + i] = (uint8_t)(w1 >> (8 * i));
    }
    fake_pod_fw_factory(&pod, pod_flash, img, sizeof img);
    fake_pod_power(&pod, true);
    fake_pod_advance(&pod, 1500000u);  // through the updater's boot window
}

static bool file_read(void *ctx, uint32_t off, void *buf, uint32_t n) {
    FILE *f = ctx;
    return fseek(f, (long)off, SEEK_SET) == 0 && fread(buf, 1, n, f) == n;
}

static void sim_delay(void *ctx, uint32_t us) { fake_pod_advance(ctx, us); }
static void sim_power(void *ctx, bool on) { fake_pod_power(ctx, on); }

static void cli_write(void *ctx, const char *s, size_t n) { cli_printf(ctx, "%.*s", (int)n, s); }

static void update_command(cli_t *c, int argc, char **argv) {
    bool check = argc == 3 && strcmp(argv[2], "check") == 0;
    bool force = argc == 3 && strcmp(argv[2], "force") == 0;
    if (argc < 2 || argc > 3 || (argc == 3 && !check && !force)) {
        cli_printf(c, "usage: update <package file> [check|force]\r\n");
        c->errors++;
        return;
    }
    FILE *f = fopen(argv[1], "rb");
    if (f == NULL) {
        cli_printf(c, "cannot open %s\r\n", argv[1]);
        c->errors++;
        return;
    }
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fw_pkg_reader_t rd = {f, size > 0 ? (uint32_t)size : 0u, file_read};
    fake_pod_flash();
    const pod_fwup_ops_t ops = {&pod, sim_delay, sim_power, NULL};
    const fw_update_cfg_t cfg = {
        .pkg = &rd,
        .cmd = c->cmd,
        .pod_ops = &ops,
        .console_version =
            FW_PKG_VERSION(MCD_FW_VERSION_MAJOR, MCD_FW_VERSION_MINOR, MCD_FW_VERSION_PATCH),
        .console_git_id = MCD_GIT_ID,
        .force = force,
        .check_only = check,
        .ctx = c,
        .write = cli_write,
    };
    fw_update_result_t r = fw_update_run(&cfg);
    fclose(f);
    if (r != FW_UPDATE_DONE && r != FW_UPDATE_NOTHING) {
        c->errors++;
    }
}

static bool sim_commands(cli_t *c, int argc, char **argv) {
    if (strcmp(argv[0], "update") == 0) {
        update_command(c, argc, argv);
        return true;
    }
    if (strcmp(argv[0], "quit") == 0 || strcmp(argv[0], "exit") == 0) {
        quit = true;
        return true;
    }
    if (strcmp(argv[0], "lcd") == 0) {
        show_lcd(c, argc, argv);
        return true;
    }
    if (strcmp(argv[0], "screen") == 0) {
        ui_screen_t sc;
        if (argc == 2 && ui_screen_parse(argv[1], &sc)) {
            ui_screens_select(&screens, sc);
        } else if (argc != 1) {
            cli_printf(c, "usage: screen [menu|status|mp]\r\n");
            c->errors++;
            return true;
        }
        cli_printf(c, "screen %s\r\n", ui_screen_name(screens.screen));
        return true;
    }
    if (strcmp(argv[0], "key") == 0) {
        keypad_key_t k;
        if (argc != 2 || !keypad_key_parse(argv[1], &k)) {
            cli_printf(c, "usage: key F1-F4|0-F|UP|LEFT|RIGHT|DOWN|ESC|ENTER (or A1-A5)\r\n");
            c->errors++;
            return true;
        }
        if (k >= KEY_F1 && k <= KEY_F4) {
            ui_screens_fkey(&screens, (int)(k - KEY_F1));
        } else if (k == KEY_ESC) {
            ui_screens_back(&screens);
        }
        cli_printf(c, "key %s, screen %s\r\n", keypad_key_name(k), ui_screen_name(screens.screen));
        return true;
    }
    if (strcmp(argv[0], "pod") == 0) {
        if (argc == 1) {
            cli_printf(c, "pod: fake (host simulator), simulated time %lu us\r\n",
                       (unsigned long)pod.now);
        } else if (!demo_pod_command(c, &pod, argc - 1, argv + 1)) {
            cli_printf(c, "usage: pod [reset | fault ...]\r\n");
            c->errors++;
        }
        return true;
    }
    return false;
}

static uint32_t real_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u);
}

// Wait for a key on the terminal while the fake pod's time follows real time (background tests,
// watchdog kicks). From a pipe, input is read at once and no extra time passes.
static int next_char(void) {
    if (typeahead_n > 0) {
        int c = typeahead[0];
        typeahead_n--;
        memmove(typeahead, typeahead + 1, typeahead_n);
        return c;
    }
    if (tty_raw) {
        uint32_t last = real_us();
        struct pollfd fd = {.fd = STDIN_FILENO, .events = POLLIN};
        while (poll(&fd, 1, 10) == 0) {
            uint32_t now = real_us();
            fake_pod_advance(&pod, now - last);
            last = now;
        }
        unsigned char c;  // read() rather than stdio, whose buffer poll() cannot see
        return read(STDIN_FILENO, &c, 1) == 1 ? c : EOF;
    }
    return getchar();
}

int main(void) {
    demo_pod_init(&pod);
    static pod_cmd_t cmd;
    pod_client_init(&client, &pod.transport, crc32_mpeg2_words, NULL);
    pod_cmd_init(&cmd, &client);
    ui_status_init(&ui, &client, true);
    ui_screens_init(&screens, "host sim");

    static cli_t cli;
    const cli_io_t io = {
        .write = write_out,
        .abort_requested = key_pressed,
        .extra = sim_commands,
        .extra_help =
            "  pod                            fake pod info\r\n"
            "  screen [menu|status|mp]        select the display screen\r\n"
            "  key <F1..F4|...>               press a keypad key (F1-F4: the screen's key bar)\r\n"
            "  lcd [ppm <file>]               screen at 84x48, or a 480x320 TFT "
            "image\r\n"
            "  update <file> [check|force]    field update from a package (fake pod's "
            "flash)\r\n" DEMO_POD_HELP "  quit                           exit (or Ctrl-D)\r\n",
    };
    cli_init(&cli, &io, &cmd);

    raw_tty();
    printf(
        "McDebugin console command line - host simulator with a fake pod (demo data).\r\n"
        "type help for commands, quit to exit\r\n");
    cli_prompt(&cli);
    while (!quit) {
        int ch = next_char();
        if (ch == EOF || (tty_raw && ch == 0x04)) {
            break;
        }
        cli_input(&cli, (char)ch);
    }
    printf("\r\n");
    restore_tty();
    return cli.errors == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
