// Host simulator: the handheld's debug command line (modules/cli) in a terminal, talking to the
// demo fake pod (src/demo_pod.h) instead of the LVDS link. "make sim" builds and runs it.
//
// On a terminal, input is read a key at a time without echo (the command line echoes, like on
// the board); Ctrl-C discards the line, Ctrl-D or "quit" exits, and Esc or Ctrl-C stops a waiting
// test. With input from a pipe or file the lines are run in order, e.g.
//   printf 'rd 0 40\nromcrc 0 1fff 1\n' | _build/host/pod_sim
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
#include "ui_status.h"

static fake_pod_t pod;
static struct termios saved_tty;
static bool tty_raw;
static bool quit;
static pod_client_t client;
static ui_status_t ui;

// "lcd": the handheld's status screen as the 84 x 48 Nokia 5110 would show it (two pixel rows per
// character, half blocks), after a fresh GET_STATUS poll.
static void show_lcd(cli_t *c) {
    static uint8_t buf[84 * 6];
    static display_mono_t m;
    display_mono_init(&m, buf, 84, 48, NULL, NULL);
    ui_status_poll(&ui, ui.last_poll_us + UI_STATUS_POLL_US, true);
    ui_status_invalidate(&ui);  // a fresh framebuffer each time
    ui_status_draw(&ui, &m.display);
    static const char *const kHalf[4] = {" ", "\u2580", "\u2584", "\u2588"};
    cli_printf(c, "+");
    for (int x = 0; x < 84; x++) {
        cli_printf(c, "-");
    }
    cli_printf(c, "+\r\n");
    for (int y = 0; y < 48; y += 2) {
        cli_printf(c, "|");
        for (int x = 0; x < 84; x++) {
            unsigned v = (display_mono_pixel(&m, x, y) ? 1u : 0u) |
                         (display_mono_pixel(&m, x, y + 1) ? 2u : 0u);
            cli_printf(c, "%s", kHalf[v]);
        }
        cli_printf(c, "|\r\n");
    }
    cli_printf(c, "+");
    for (int x = 0; x < 84; x++) {
        cli_printf(c, "-");
    }
    cli_printf(c, "+\r\n");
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

static bool sim_commands(cli_t *c, int argc, char **argv) {
    if (strcmp(argv[0], "quit") == 0 || strcmp(argv[0], "exit") == 0) {
        quit = true;
        return true;
    }
    if (strcmp(argv[0], "lcd") == 0) {
        show_lcd(c);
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

    static cli_t cli;
    const cli_io_t io = {
        .write = write_out,
        .abort_requested = key_pressed,
        .extra = sim_commands,
        .extra_help =
            "  pod                            fake pod info\r\n"
            "  lcd                            status screen as on the Nokia 5110\r\n" DEMO_POD_HELP
            "  quit                           exit (or Ctrl-D)\r\n",
    };
    cli_init(&cli, &io, &cmd);

    raw_tty();
    printf(
        "McDebugin handheld command line - host simulator with a fake pod (demo data).\r\n"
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
