// Host simulator: the handheld's debug command line (modules/cli) in a terminal, talking to the
// demo fake pod (src/demo_pod.h) instead of the LVDS link. "make sim" builds and runs it.
//
// On a terminal, input is read a key at a time without echo (the command line echoes, like on
// the board); Ctrl-C discards the line, Ctrl-D or "quit" exits, and any key stops a waiting
// test. With input from a pipe or file the lines are run in order, e.g.
//   printf 'rd 0 40\nromcrc 0 1fff 1\n' | _build/host/pod_sim
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#include "cli.h"
#include "crc32_mpeg2.h"
#include "demo_pod.h"

static fake_pod_t pod;
static struct termios saved_tty;
static bool tty_raw;
static bool quit;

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

// Any key stops a waiting test, but only on a terminal: from a pipe, the next line is input.
static bool key_pressed(void *ctx) {
    (void)ctx;
    if (!tty_raw) {
        return false;
    }
    struct pollfd fd = {.fd = STDIN_FILENO, .events = POLLIN};
    if (poll(&fd, 1, 0) > 0) {
        char c;
        return read(STDIN_FILENO, &c, 1) == 1;
    }
    return false;
}

static bool sim_commands(cli_t *c, int argc, char **argv) {
    if (strcmp(argv[0], "quit") == 0 || strcmp(argv[0], "exit") == 0) {
        quit = true;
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

int main(void) {
    demo_pod_init(&pod);
    static pod_client_t client;
    static pod_cmd_t cmd;
    pod_client_init(&client, &pod.transport, crc32_mpeg2_words, NULL);
    pod_cmd_init(&cmd, &client);

    static cli_t cli;
    const cli_io_t io = {
        .write = write_out,
        .abort_requested = key_pressed,
        .extra = sim_commands,
        .extra_help = "  pod                            fake pod info\r\n" DEMO_POD_HELP
                      "  quit                           exit (or Ctrl-D)\r\n",
    };
    cli_init(&cli, &io, &cmd);

    raw_tty();
    printf(
        "McDebugin handheld command line - host simulator with a fake pod (demo data).\r\n"
        "type help for commands, quit to exit\r\n");
    cli_prompt(&cli);
    while (!quit) {
        int ch = getchar();
        if (ch == EOF || (tty_raw && ch == 0x04)) {
            break;
        }
        cli_input(&cli, (char)ch);
    }
    printf("\r\n");
    restore_tty();
    return cli.errors == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
