#include "cli.h"

#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define DEFAULT_POLL_US 20000u
#define RD_DEFAULT      0x10u
#define RD_MAX          0x10000u
#define DUMP_COLS       16u

static const char kHelp[] =
    "numbers are hex (#n decimal); ba = [io:|m1:]addr[!]  (! = same address every cycle)\r\n"
    "  status                         pod status\r\n"
    "  mode [test|stop]               show / set mode\r\n"
    "  clock                          target clock measurement and clock config\r\n"
    "  clkcfg auto|target|internal [f]  clock source; f in Hz, k/M suffix (internal)\r\n"
    "  bus [waitlimit [ireg]]         show / set bus config\r\n"
    "  rd ba [n]                      read n bytes (default 10, max 10000) and dump\r\n"
    "  wr ba b0 [b1 ...]              write bytes\r\n"
    "  fill ba n value                write value n times\r\n"
    "  ramtest start end [passes] [w0] [w1] [rnd] [stop]   RAM test (default all)\r\n"
    "  romcrc start end [passes]      CRC-32/MPEG-2 of the range\r\n"
    "  rdloop ba n [passes]           read loop (passes 0 = until tstop)\r\n"
    "  wrloop ba n value [passes] [alt]  write loop (alt: ~value on odd passes)\r\n"
    "  tstat | tstop | terrs          test status / stop / error log\r\n"
    "  echo [words] [count]           ECHO round trips (default 8 words, 1)\r\n"
    "tests with passes > 0 wait for the result (any key stops them); passes 0 runs in the\r\n"
    "background until tstop\r\n";

void cli_init(cli_t *cli, const cli_io_t *io, pod_cmd_t *cmd) {
    memset(cli, 0, sizeof *cli);
    cli->io = *io;
    if (cli->io.poll_us == 0) {
        cli->io.poll_us = DEFAULT_POLL_US;
    }
    cli->cmd = cmd;
}

static void out(cli_t *cli, const char *s) { cli->io.write(cli->io.ctx, s, strlen(s)); }

int cli_printf(cli_t *cli, const char *fmt, ...) {
    char buf[160];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n > 0) {
        cli->io.write(cli->io.ctx, buf, (size_t)n < sizeof buf ? (size_t)n : sizeof buf - 1u);
    }
    return n;
}

void cli_prompt(cli_t *cli) { out(cli, "> "); }

void cli_report_error(cli_t *cli, pod_result_t r) {
    if (r == POD_RES_POD_ERROR) {
        cli_printf(cli, "error: pod: %s (%u, detail %u)\r\n", pod_err_str(cli->cmd->err),
                   cli->cmd->err, cli->cmd->err_detail);
    } else {
        cli_printf(cli, "error: %s\r\n", pod_result_str(r));
    }
}

// ---- Parsing ------------------------------------------------------------------------------

static bool parse_base(const char *s, unsigned base, uint32_t *out) {
    if (*s == '\0') {
        return false;
    }
    uint64_t v = 0;
    for (; *s; s++) {
        unsigned d;
        char c = *s;
        if (c >= '0' && c <= '9') {
            d = (unsigned)(c - '0');
        } else if (c >= 'a' && c <= 'f') {
            d = (unsigned)(c - 'a') + 10u;
        } else if (c >= 'A' && c <= 'F') {
            d = (unsigned)(c - 'A') + 10u;
        } else {
            return false;
        }
        if (d >= base) {
            return false;
        }
        v = v * base + d;
        if (v > UINT32_MAX) {
            return false;
        }
    }
    *out = (uint32_t)v;
    return true;
}

bool cli_parse_num(const char *s, uint32_t *out) {
    if (s[0] == '#') {
        return parse_base(s + 1, 10, out);
    }
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
    }
    return parse_base(s, 16, out);
}

bool cli_parse_freq(const char *s, uint32_t *hz) {
    char buf[16];
    size_t n = strlen(s);
    if (n == 0 || n >= sizeof buf) {
        return false;
    }
    memcpy(buf, s, n + 1);
    uint32_t mul = 1;
    if (buf[n - 1] == 'k' || buf[n - 1] == 'K') {
        mul = 1000u;
    } else if (buf[n - 1] == 'M') {
        mul = 1000000u;
    }
    if (mul != 1) {
        buf[n - 1] = '\0';
    }
    uint32_t v;
    if (!parse_base(buf, 10, &v) || (uint64_t)v * mul > UINT32_MAX) {
        return false;
    }
    *hz = v * mul;
    return true;
}

bool cli_parse_ba(const char *s, uint32_t *ba) {
    char buf[16];
    size_t n = strlen(s);
    if (n == 0 || n >= sizeof buf) {
        return false;
    }
    memcpy(buf, s, n + 1);
    unsigned space = POD_SPACE_MEM;
    char *a = buf;
    if (strncmp(a, "io:", 3) == 0) {
        space = POD_SPACE_IO;
        a += 3;
    } else if (strncmp(a, "m1:", 3) == 0) {
        space = POD_SPACE_M1;
        a += 3;
    }
    bool fixed = false;
    size_t an = strlen(a);
    if (an > 0 && a[an - 1] == '!') {
        fixed = true;
        a[an - 1] = '\0';
    }
    uint32_t addr;
    if (!cli_parse_num(a, &addr) || addr > 0xFFFFu) {
        return false;
    }
    *ba = POD_BA(addr, space, fixed);
    return true;
}

static int split(char *line, char **argv) {
    int argc = 0;
    char *p = line;
    for (;;) {
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        if (*p == '\0' || argc == CLI_ARGS_MAX) {
            return argc;
        }
        argv[argc++] = p;
        while (*p && *p != ' ' && *p != '\t') {
            p++;
        }
        if (*p) {
            *p++ = '\0';
        }
    }
}

// Parse argv[i] as a number with an upper bound; reports the error itself.
static bool arg_num(cli_t *cli, char **argv, int i, uint32_t max, uint32_t *v) {
    if (!cli_parse_num(argv[i], v) || *v > max) {
        cli_printf(cli, "error: bad number '%s' (max %" PRIX32 ")\r\n", argv[i], max);
        return false;
    }
    return true;
}

static bool arg_ba(cli_t *cli, char **argv, int i, uint32_t *ba) {
    if (!cli_parse_ba(argv[i], ba)) {
        cli_printf(cli, "error: bad bus address '%s'\r\n", argv[i]);
        return false;
    }
    return true;
}

static bool usage(cli_t *cli, const char *u) {
    cli_printf(cli, "usage: %s\r\n", u);
    return false;
}

static bool check(cli_t *cli, pod_result_t r) {
    if (r != POD_RES_OK) {
        cli_report_error(cli, r);
        return false;
    }
    return true;
}

static uint32_t now_us(const cli_t *cli) {
    const pod_transport_t *t = cli->cmd->client->transport;
    return t->now_us(t->ctx);
}

static bool aborted(cli_t *cli) {
    return cli->io.abort_requested != NULL && cli->io.abort_requested(cli->io.ctx);
}

// ---- Pod, mode, clock, bus -------------------------------------------------------------------

static const char *const kModes[] = {"test", "run", "stop"};
static const char *const kClkSrc[] = {"auto", "target", "internal", "?"};

static const char *mode_str(uint8_t m) { return m < 3u ? kModes[m] : "?"; }

static bool cmd_status(cli_t *cli) {
    pod_status_info_t st;
    if (!check(cli, pod_cmd_get_status(cli->cmd, &st))) {
        return false;
    }
    cli_printf(cli, "pod type %u, firmware %u.%u.%u, git %07" PRIx32 "%s\r\n", st.pod_type,
               st.fw_major, st.fw_minor, st.fw_patch, st.git_hash, st.git_state ? "-dirty" : "");
    cli_printf(cli, "mode %s, clock %s%s, test %s, target power %s (%u mV)\r\n", mode_str(st.mode),
               st.clk_present ? "present" : "absent", st.clk_internal ? " (internal)" : "",
               st.test_running ? "running" : "idle", st.tgt_power ? "on" : "off", st.tgt_mv);
    cli_printf(cli, "link: rx errors %u, dropped cmds %u, dropped rsps %u\r\n", st.link_rx_errors,
               st.link_dropped_cmds, st.link_dropped_rsps);
    return true;
}

static bool cmd_mode(cli_t *cli, int argc, char **argv) {
    uint8_t m;
    if (argc == 1) {
        if (!check(cli, pod_cmd_get_mode(cli->cmd, &m))) {
            return false;
        }
    } else {
        uint8_t want;
        if (strcmp(argv[1], "test") == 0) {
            want = POD_MODE_TEST;
        } else if (strcmp(argv[1], "stop") == 0) {
            want = POD_MODE_STOP;
        } else if (strcmp(argv[1], "run") == 0) {
            want = POD_MODE_RUN;
        } else {
            return usage(cli, "mode [test|stop]");
        }
        if (!check(cli, pod_cmd_set_mode(cli->cmd, want, &m))) {
            return false;
        }
    }
    cli_printf(cli, "mode %s\r\n", mode_str(m));
    return true;
}

static bool cmd_clock(cli_t *cli) {
    pod_clock_info_t c;
    pod_clock_cfg_t cfg;
    if (!check(cli, pod_cmd_get_clock(cli->cmd, &c)) ||
        !check(cli, pod_cmd_get_clock_cfg(cli->cmd, &cfg))) {
        return false;
    }
    cli_printf(cli, "target clock %s, %" PRIu32 " Hz%s, losses %u, glitches %u\r\n",
               c.present ? "present" : "absent", pod_clock_hz(&c),
               c.internal ? ", running on internal" : "", c.losses, c.glitches);
    if (c.valid) {
        cli_printf(cli,
                   "period %" PRIu32 " (min %" PRIu32 " max %" PRIu32 "), high %" PRIu32
                   " low %" PRIu32 " ticks of %" PRIu32 " Hz\r\n",
                   c.period, c.min_period, c.max_period, c.high, c.low, c.tick_hz);
    }
    uint32_t f_int = 0;
    if (c.tick_hz != 0) {
        f_int = (uint32_t)(((uint64_t)cfg.nco_step * c.tick_hz + (1ull << 32)) >> 33);
    }
    cli_printf(cli,
               "config: source %s, internal %" PRIu32 " Hz (step %08" PRIX32
               "), loss time-out %" PRIu32 " ticks\r\n",
               kClkSrc[cfg.source & 3u], f_int, cfg.nco_step, cfg.loss_timeout);
    return true;
}

static bool cmd_clkcfg(cli_t *cli, int argc, char **argv) {
    static const char u[] = "clkcfg auto|target|internal [freq]";
    if (argc < 2 || argc > 3) {
        return usage(cli, u);
    }
    pod_clock_cfg_t cfg;
    if (!check(cli, pod_cmd_get_clock_cfg(cli->cmd, &cfg))) {
        return false;
    }
    uint8_t src;
    for (src = 0; src < 3; src++) {
        if (strcmp(argv[1], kClkSrc[src]) == 0) {
            break;
        }
    }
    if (src == 3) {
        return usage(cli, u);
    }
    cfg.source = src;
    if (argc == 3) {
        uint32_t hz;
        pod_clock_info_t c;
        if (!cli_parse_freq(argv[2], &hz)) {
            return usage(cli, u);
        }
        if (!check(cli, pod_cmd_get_clock(cli->cmd, &c))) {
            return false;
        }
        cfg.nco_step = pod_nco_step(hz, c.tick_hz);
    }
    if (!check(cli, pod_cmd_set_clock_cfg(cli->cmd, &cfg, false))) {
        return false;
    }
    return cmd_clock(cli);
}

static bool cmd_bus(cli_t *cli, int argc, char **argv) {
    uint16_t wl;
    uint8_t ireg;
    if (!check(cli, pod_cmd_get_bus(cli->cmd, &wl, &ireg))) {
        return false;
    }
    if (argc > 3) {
        return usage(cli, "bus [waitlimit [ireg]]");
    }
    if (argc >= 2) {
        uint32_t v;
        if (!arg_num(cli, argv, 1, 0xFFFFu, &v)) {
            return false;
        }
        wl = (uint16_t)v;
        if (argc == 3) {
            if (!arg_num(cli, argv, 2, 0xFFu, &v)) {
                return false;
            }
            ireg = (uint8_t)v;
        }
        if (!check(cli, pod_cmd_set_bus(cli->cmd, wl, ireg))) {
            return false;
        }
    }
    cli_printf(cli, "wait limit %u%s, I register %02X\r\n", wl, wl ? "" : " (none)", ireg);
    return true;
}

// ---- Bus access ---------------------------------------------------------------------------

static void print_bs(cli_t *cli, uint32_t bs) {
    if (bs & (POD_BS_WAIT_TIMEOUT | POD_BS_CLK_LOST)) {
        cli_printf(cli, "bus status:%s%s, %u wait states\r\n",
                   (bs & POD_BS_WAIT_TIMEOUT) ? " WAIT time-out" : "",
                   (bs & POD_BS_CLK_LOST) ? " clock lost" : "", POD_BS_WAITS(bs));
    }
}

static uint16_t ba_addr(uint32_t ba) { return (uint16_t)ba; }
static bool ba_fixed(uint32_t ba) { return (ba & (1u << 20)) != 0; }

static void dump_line(cli_t *cli, uint16_t addr, const uint8_t *b, unsigned n) {
    char line[16 + DUMP_COLS * 4];
    int p = snprintf(line, sizeof line, "%04X:", addr);
    for (unsigned i = 0; i < DUMP_COLS; i++) {
        p += i < n ? snprintf(line + p, sizeof line - (size_t)p, " %02X", b[i])
                   : snprintf(line + p, sizeof line - (size_t)p, "   ");
    }
    p += snprintf(line + p, sizeof line - (size_t)p, "  ");
    for (unsigned i = 0; i < n; i++) {
        line[p++] = (b[i] >= 0x20 && b[i] < 0x7F) ? (char)b[i] : '.';
    }
    line[p] = '\0';
    cli_printf(cli, "%s\r\n", line);
}

static void dump(cli_t *cli, uint16_t start, bool fixed, const uint8_t *buf, unsigned n) {
    for (unsigned i = 0; i < n; i += DUMP_COLS) {
        unsigned k = n - i < DUMP_COLS ? n - i : DUMP_COLS;
        dump_line(cli, fixed ? start : (uint16_t)(start + i), &buf[i], k);
    }
}

static bool cmd_rd(cli_t *cli, int argc, char **argv) {
    uint32_t ba;
    uint32_t n = RD_DEFAULT;
    if (argc < 2 || argc > 3) {
        return usage(cli, "rd ba [n]");
    }
    if (!arg_ba(cli, argv, 1, &ba) || (argc == 3 && !arg_num(cli, argv, 2, RD_MAX, &n))) {
        return false;
    }
    if (n == 0) {
        return usage(cli, "rd ba [n], n = 1..10000");
    }
    uint32_t bs_all = 0;
    uint8_t buf[POD_MAX_RW_BYTES];
    for (uint32_t done = 0; done < n; done += POD_MAX_RW_BYTES) {
        uint32_t left = n - done;
        uint16_t chunk = (uint16_t)(left > POD_MAX_RW_BYTES ? POD_MAX_RW_BYTES : left);
        uint16_t start = ba_fixed(ba) ? ba_addr(ba) : (uint16_t)(ba_addr(ba) + done);
        uint32_t bs;
        uint32_t cba = (ba & ~0xFFFFu) | start;
        if (!check(cli, pod_cmd_read(cli->cmd, cba, buf, chunk, &bs))) {
            return false;
        }
        bs_all |= bs;
        dump(cli, start, ba_fixed(ba), buf, chunk);
        if (left > POD_MAX_RW_BYTES && aborted(cli)) {
            out(cli, "(stopped)\r\n");
            break;
        }
    }
    print_bs(cli, bs_all);
    return true;
}

static bool cmd_wr(cli_t *cli, int argc, char **argv) {
    uint32_t ba;
    if (argc < 3) {
        return usage(cli, "wr ba b0 [b1 ...]");
    }
    if (!arg_ba(cli, argv, 1, &ba)) {
        return false;
    }
    uint8_t buf[CLI_ARGS_MAX];
    uint16_t n = 0;
    for (int i = 2; i < argc; i++) {
        uint32_t v;
        if (!arg_num(cli, argv, i, 0xFFu, &v)) {
            return false;
        }
        buf[n++] = (uint8_t)v;
    }
    uint32_t bs;
    if (!check(cli, pod_cmd_write(cli->cmd, ba, buf, n, &bs))) {
        return false;
    }
    print_bs(cli, bs);
    return true;
}

static bool cmd_fill(cli_t *cli, int argc, char **argv) {
    uint32_t ba;
    uint32_t n;
    uint32_t v;
    if (argc != 4) {
        return usage(cli, "fill ba n value");
    }
    if (!arg_ba(cli, argv, 1, &ba) || !arg_num(cli, argv, 2, 0x10000u, &n) ||
        !arg_num(cli, argv, 3, 0xFFu, &v)) {
        return false;
    }
    uint32_t bs;
    if (!check(cli, pod_cmd_fill(cli->cmd, ba, n, (uint8_t)v, &bs))) {
        return false;
    }
    print_bs(cli, bs);
    return true;
}

// ---- Tests ----------------------------------------------------------------------------------

static void print_err(cli_t *cli, const char *what, pod_test_err_t e) {
    cli_printf(cli, "%s%04X: expected %02X, read %02X (bits %02X)\r\n", what, e.addr, e.expected,
               e.actual, (uint8_t)(e.expected ^ e.actual));
}

static void print_test_status(cli_t *cli, const pod_test_status_t *st) {
    const char *state = st->running       ? "running"
                        : st->done        ? "done"
                        : st->err_stopped ? "stopped on error"
                        : st->kind        ? "stopped"
                                          : "idle";
    cli_printf(cli, "%s: %s, %" PRIu32 " passes, %" PRIu32 " errors\r\n",
               pod_test_kind_str(st->kind), state, st->passes, st->err_count);
    if (st->err_count != 0) {
        print_err(cli, "first error at ", st->first_err);
        if (st->err_count > 1) {
            print_err(cli, "last error at  ", st->last_err);
        }
    }
    if ((st->kind == PODT_ROM_CRC || st->kind == PODT_READ_LOOP) && st->passes != 0) {
        cli_printf(cli, "CRC %08" PRIX32 "%s\r\n", st->crc_last,
                   st->crc_changed ? "  CHANGED between passes (unstable reads)" : "");
        if (st->crc_changed) {
            cli_printf(cli, "first pass CRC %08" PRIX32 "\r\n", st->crc_first);
        }
    }
    print_bs(cli, st->bs);
}

// After a start: return at once for passes 0, else poll until done or a key stops it.
static bool follow_test(cli_t *cli, uint16_t passes) {
    pod_test_status_t st;
    if (passes == 0) {
        out(cli, "running in the background; tstat / tstop\r\n");
        return true;
    }
    for (;;) {
        if (!check(cli, pod_cmd_get_test_status(cli->cmd, &st))) {
            return false;
        }
        if (!st.running) {
            break;
        }
        if (aborted(cli)) {
            if (!check(cli, pod_cmd_stop_test(cli->cmd, &st))) {
                return false;
            }
            break;
        }
        uint32_t t0 = now_us(cli);
        while ((uint32_t)(now_us(cli) - t0) < cli->io.poll_us) {
        }
    }
    print_test_status(cli, &st);
    return st.err_count == 0 && !st.crc_changed;
}

static bool cmd_ramtest(cli_t *cli, int argc, char **argv) {
    static const char u[] = "ramtest start end [passes] [w0] [w1] [rnd] [stop]";
    uint32_t start;
    uint32_t end;
    uint32_t passes = 1;
    uint32_t flags = 0;
    if (argc < 3) {
        return usage(cli, u);
    }
    if (!arg_num(cli, argv, 1, 0xFFFFu, &start) || !arg_num(cli, argv, 2, 0xFFFFu, &end)) {
        return false;
    }
    for (int i = 3; i < argc; i++) {
        if (strcmp(argv[i], "w0") == 0) {
            flags |= PODT_RAM_WALK0;
        } else if (strcmp(argv[i], "w1") == 0) {
            flags |= PODT_RAM_WALK1;
        } else if (strcmp(argv[i], "rnd") == 0) {
            flags |= PODT_RAM_RANDOM;
        } else if (strcmp(argv[i], "stop") == 0) {
            flags |= PODT_RAM_STOP_ON_ERR;
        } else if (i != 3 || !arg_num(cli, argv, i, 0xFFFFu, &passes)) {
            return usage(cli, u);
        }
    }
    if ((flags & PODT_RAM_ALL) == 0) {
        flags |= PODT_RAM_ALL;
    }
    uint32_t seed = now_us(cli);
    if (!check(cli, pod_cmd_ram_test(cli->cmd, (uint16_t)start, (uint16_t)end, flags,
                                     (uint16_t)passes, seed))) {
        return false;
    }
    return follow_test(cli, (uint16_t)passes);
}

static bool cmd_romcrc(cli_t *cli, int argc, char **argv) {
    uint32_t start;
    uint32_t end;
    uint32_t passes = 1;
    if (argc < 3 || argc > 4) {
        return usage(cli, "romcrc start end [passes]");
    }
    if (!arg_num(cli, argv, 1, 0xFFFFu, &start) || !arg_num(cli, argv, 2, 0xFFFFu, &end) ||
        (argc == 4 && !arg_num(cli, argv, 3, 0xFFFFu, &passes))) {
        return false;
    }
    if (!check(cli, pod_cmd_rom_crc(cli->cmd, (uint16_t)start, (uint16_t)end, (uint16_t)passes))) {
        return false;
    }
    return follow_test(cli, (uint16_t)passes);
}

static bool cmd_rdloop(cli_t *cli, int argc, char **argv) {
    uint32_t ba;
    uint32_t n;
    uint32_t passes = 0;
    if (argc < 3 || argc > 4) {
        return usage(cli, "rdloop ba n [passes]");
    }
    if (!arg_ba(cli, argv, 1, &ba) || !arg_num(cli, argv, 2, 0x10000u, &n) ||
        (argc == 4 && !arg_num(cli, argv, 3, 0xFFFFu, &passes))) {
        return false;
    }
    if (!check(cli, pod_cmd_read_loop(cli->cmd, ba, n, (uint16_t)passes))) {
        return false;
    }
    return follow_test(cli, (uint16_t)passes);
}

static bool cmd_wrloop(cli_t *cli, int argc, char **argv) {
    static const char u[] = "wrloop ba n value [passes] [alt]";
    uint32_t ba;
    uint32_t n;
    uint32_t v;
    uint32_t passes = 0;
    bool alt = false;
    if (argc < 4 || argc > 6) {
        return usage(cli, u);
    }
    if (!arg_ba(cli, argv, 1, &ba) || !arg_num(cli, argv, 2, 0x10000u, &n) ||
        !arg_num(cli, argv, 3, 0xFFu, &v)) {
        return false;
    }
    for (int i = 4; i < argc; i++) {
        if (strcmp(argv[i], "alt") == 0) {
            alt = true;
        } else if (i != 4 || !arg_num(cli, argv, i, 0xFFFFu, &passes)) {
            return usage(cli, u);
        }
    }
    if (!check(cli, pod_cmd_write_loop(cli->cmd, ba, n, (uint16_t)passes, (uint8_t)v, alt))) {
        return false;
    }
    return follow_test(cli, (uint16_t)passes);
}

static bool cmd_tstat(cli_t *cli, bool stop) {
    pod_test_status_t st;
    pod_result_t r =
        stop ? pod_cmd_stop_test(cli->cmd, &st) : pod_cmd_get_test_status(cli->cmd, &st);
    if (!check(cli, r)) {
        return false;
    }
    print_test_status(cli, &st);
    return true;
}

static bool cmd_terrs(cli_t *cli) {
    pod_test_err_t errs[PODT_LOG_DEPTH];
    size_t n;
    if (!check(cli, pod_cmd_get_test_errors(cli->cmd, errs, PODT_LOG_DEPTH, &n))) {
        return false;
    }
    cli_printf(cli, "%u logged errors\r\n", (unsigned)n);
    for (size_t i = 0; i < n; i++) {
        print_err(cli, "  ", errs[i]);
    }
    return true;
}

static bool cmd_echo(cli_t *cli, int argc, char **argv) {
    uint32_t words = 8;
    uint32_t count = 1;
    if (argc > 3 || (argc >= 2 && !arg_num(cli, argv, 1, POD_MAX_PAYLOAD_WORDS, &words)) ||
        (argc == 3 && !arg_num(cli, argv, 2, UINT32_MAX, &count))) {
        return argc > 3 ? usage(cli, "echo [words] [count]") : false;
    }
    uint32_t p[POD_MAX_PAYLOAD_WORDS];
    uint32_t ok = 0;
    uint32_t i;
    uint32_t t0 = now_us(cli);
    for (i = 0; i < count; i++) {
        for (uint32_t k = 0; k < words; k++) {
            p[k] = (i << 16) ^ (k * 0x9E3779B9u);
        }
        pod_result_t r = pod_cmd_echo(cli->cmd, p, (uint8_t)words);
        if (r == POD_RES_OK) {
            ok++;
        } else {
            cli_printf(cli, "round %" PRIu32 ": ", i);
            cli_report_error(cli, r);
        }
        if (aborted(cli)) {
            i++;
            break;
        }
    }
    uint32_t dt = now_us(cli) - t0;
    cli_printf(cli, "%" PRIu32 "/%" PRIu32 " ok, %" PRIu32 " us per round trip\r\n", ok, i,
               i ? dt / i : 0u);
    return ok == i;
}

// ---- Line handling --------------------------------------------------------------------------

bool cli_exec(cli_t *cli, char *line) {
    char *argv[CLI_ARGS_MAX];
    int argc = split(line, argv);
    if (argc == 0) {
        return true;
    }
    const char *c = argv[0];
    bool ok;
    if (cli->io.extra != NULL && cli->io.extra(cli, argc, argv)) {
        return true;
    } else if (strcmp(c, "help") == 0 || strcmp(c, "?") == 0) {
        out(cli, kHelp);
        if (cli->io.extra_help != NULL) {
            out(cli, cli->io.extra_help);
        }
        ok = true;
    } else if (strcmp(c, "status") == 0) {
        ok = cmd_status(cli);
    } else if (strcmp(c, "mode") == 0) {
        ok = cmd_mode(cli, argc, argv);
    } else if (strcmp(c, "clock") == 0) {
        ok = cmd_clock(cli);
    } else if (strcmp(c, "clkcfg") == 0) {
        ok = cmd_clkcfg(cli, argc, argv);
    } else if (strcmp(c, "bus") == 0) {
        ok = cmd_bus(cli, argc, argv);
    } else if (strcmp(c, "rd") == 0) {
        ok = cmd_rd(cli, argc, argv);
    } else if (strcmp(c, "wr") == 0) {
        ok = cmd_wr(cli, argc, argv);
    } else if (strcmp(c, "fill") == 0) {
        ok = cmd_fill(cli, argc, argv);
    } else if (strcmp(c, "ramtest") == 0) {
        ok = cmd_ramtest(cli, argc, argv);
    } else if (strcmp(c, "romcrc") == 0) {
        ok = cmd_romcrc(cli, argc, argv);
    } else if (strcmp(c, "rdloop") == 0) {
        ok = cmd_rdloop(cli, argc, argv);
    } else if (strcmp(c, "wrloop") == 0) {
        ok = cmd_wrloop(cli, argc, argv);
    } else if (strcmp(c, "tstat") == 0) {
        ok = cmd_tstat(cli, false);
    } else if (strcmp(c, "tstop") == 0) {
        ok = cmd_tstat(cli, true);
    } else if (strcmp(c, "terrs") == 0) {
        ok = cmd_terrs(cli);
    } else if (strcmp(c, "echo") == 0) {
        ok = cmd_echo(cli, argc, argv);
    } else {
        cli_printf(cli, "unknown command '%s', try help\r\n", c);
        ok = false;
    }
    if (!ok) {
        cli->errors++;
    }
    return ok;
}

void cli_input(cli_t *cli, char c) {
    if (c == '\n' && cli->last_cr) {
        cli->last_cr = false;
        return;
    }
    cli->last_cr = c == '\r';
    if (c == '\r' || c == '\n') {
        out(cli, "\r\n");
        cli->line[cli->len] = '\0';
        cli->len = 0;
        cli_exec(cli, cli->line);
        cli_prompt(cli);
    } else if (c == '\b' || c == 0x7F) {
        if (cli->len > 0) {
            cli->len--;
            out(cli, "\b \b");
        }
    } else if (c == 0x03) {  // Ctrl-C
        cli->len = 0;
        out(cli, "^C\r\n");
        cli_prompt(cli);
    } else if (c >= 0x20 && c < 0x7F && cli->len < CLI_LINE_MAX - 1u) {
        cli->line[cli->len++] = c;
        cli->io.write(cli->io.ctx, &c, 1);
    }
}
