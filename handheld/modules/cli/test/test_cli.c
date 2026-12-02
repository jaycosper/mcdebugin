#include "cli.h"

#include "crc32_mpeg2.h"
#include "fake_pod.h"
#include "mcd_test.h"

static fake_pod_t pod;
static pod_client_t client;
static pod_cmd_t cmd;
static cli_t cli;

static char outbuf[16384];
static size_t outlen;
static unsigned abort_after;  // abort_requested() returns true on this call (0 = never)
static unsigned abort_calls;

static void cap_write(void *ctx, const char *s, size_t n) {
    (void)ctx;
    if (outlen + n < sizeof outbuf) {
        memcpy(outbuf + outlen, s, n);
        outlen += n;
        outbuf[outlen] = '\0';
    }
}

static bool cap_abort(void *ctx) {
    (void)ctx;
    abort_calls++;
    return abort_after != 0 && abort_calls >= abort_after;
}

static bool extra(cli_t *c, int argc, char **argv) {
    if (strcmp(argv[0], "hello") == 0) {
        cli_printf(c, "hi %d\r\n", argc);
        return true;
    }
    return false;
}

static void setup(void) {
    fake_pod_init(&pod);
    pod_client_config_t cfg = {.timeout_us = 2000, .max_attempts = 3};
    pod_client_init(&client, &pod.transport, crc32_mpeg2_words, &cfg);
    pod_cmd_init(&cmd, &client);
    cli_io_t io = {
        .write = cap_write,
        .abort_requested = cap_abort,
        .extra = extra,
        .extra_help = "  hello\r\n",
        .poll_us = 100,
    };
    cli_init(&cli, &io, &cmd);
    outlen = 0;
    outbuf[0] = '\0';
    abort_after = 0;
    abort_calls = 0;
}

// Run a line through cli_input as if typed, then return the output since the last call.
static const char *type(const char *line) {
    outlen = 0;
    outbuf[0] = '\0';
    for (const char *p = line; *p; p++) cli_input(&cli, *p);
    cli_input(&cli, '\r');
    return outbuf;
}

#define TEST_ASSERT_HAS(haystack, needle)                                 \
    do {                                                                  \
        if (strstr((haystack), (needle)) == NULL)                         \
            TEST_FAIL_("output lacks \"%s\":\n%s", (needle), (haystack)); \
    } while (0)

static void test_parse_numbers(void) {
    uint32_t v;
    TEST_ASSERT(cli_parse_num("ff", &v));
    TEST_ASSERT_EQ_U32(0xFFu, v);
    TEST_ASSERT(cli_parse_num("0x1A", &v));
    TEST_ASSERT_EQ_U32(0x1Au, v);
    TEST_ASSERT(cli_parse_num("#100", &v));
    TEST_ASSERT_EQ_U32(100u, v);
    TEST_ASSERT(cli_parse_num("FFFFFFFF", &v));
    TEST_ASSERT(!cli_parse_num("100000000", &v));
    TEST_ASSERT(!cli_parse_num("12g", &v));
    TEST_ASSERT(!cli_parse_num("#1a", &v));
    TEST_ASSERT(!cli_parse_num("", &v));
    TEST_ASSERT(!cli_parse_num("0x", &v));
    TEST_ASSERT(cli_parse_freq("4M", &v));
    TEST_ASSERT_EQ_U32(4000000u, v);
    TEST_ASSERT(cli_parse_freq("2500k", &v));
    TEST_ASSERT_EQ_U32(2500000u, v);
    TEST_ASSERT(cli_parse_freq("1000", &v));
    TEST_ASSERT_EQ_U32(1000u, v);
    TEST_ASSERT(!cli_parse_freq("5000M", &v));
    TEST_ASSERT(!cli_parse_freq("M", &v));
}

static void test_parse_ba(void) {
    uint32_t ba;
    TEST_ASSERT(cli_parse_ba("8000", &ba));
    TEST_ASSERT_EQ_U32(POD_BA(0x8000, POD_SPACE_MEM, 0), ba);
    TEST_ASSERT(cli_parse_ba("io:40!", &ba));
    TEST_ASSERT_EQ_U32(POD_BA(0x40, POD_SPACE_IO, 1), ba);
    TEST_ASSERT(cli_parse_ba("m1:0", &ba));
    TEST_ASSERT_EQ_U32(POD_BA(0, POD_SPACE_M1, 0), ba);
    TEST_ASSERT(!cli_parse_ba("10000", &ba));
    TEST_ASSERT(!cli_parse_ba("xx:10", &ba));
    TEST_ASSERT(!cli_parse_ba("io:", &ba));
}

static void test_line_editing(void) {
    setup();
    // backspace, DEL and CR LF; the LF after CR is not a second (empty) command
    const char *o = type("helxx\b\x7Flo a b\n");
    TEST_ASSERT_HAS(o, "hi 3\r\n");
    TEST_ASSERT_EQ_U32(0u, cli.errors);
    // Ctrl-C discards the line
    outlen = 0;
    for (const char *p = "status"; *p; p++) cli_input(&cli, *p);
    cli_input(&cli, 0x03);
    TEST_ASSERT_HAS(outbuf, "^C");
    TEST_ASSERT_EQ_U32(0u, cli.len);
    // overlong lines are cut, not overflowed
    char longline[200];
    memset(longline, 'x', sizeof longline - 1);
    longline[sizeof longline - 1] = '\0';
    o = type(longline);
    TEST_ASSERT_HAS(o, "unknown command");
    TEST_ASSERT_EQ_U32(1u, cli.errors);
    o = type("");
    TEST_ASSERT_HAS(o, "> ");
    TEST_ASSERT_EQ_U32(1u, cli.errors);
}

static void test_help_and_unknown(void) {
    setup();
    const char *o = type("help");
    TEST_ASSERT_HAS(o, "ramtest start end");
    TEST_ASSERT_HAS(o, "  hello");
    o = type("frobnicate");
    TEST_ASSERT_HAS(o, "unknown command 'frobnicate'");
    TEST_ASSERT_EQ_U32(1u, cli.errors);
}

static void test_status_mode_clock_bus(void) {
    setup();
    const char *o = type("status");
    TEST_ASSERT_HAS(o, "pod type 1, firmware 0.1.0");
    TEST_ASSERT_HAS(o, "mode test");
    o = type("mode stop");
    TEST_ASSERT_HAS(o, "mode stop");
    TEST_ASSERT_EQ_U32(POD_MODE_STOP, pod.mode);
    o = type("rd 0");
    TEST_ASSERT_HAS(o, "error: pod: wrong mode");
    o = type("mode run");
    TEST_ASSERT_HAS(o, "not implemented");
    o = type("mode test");
    TEST_ASSERT_HAS(o, "mode test");
    o = type("clock");
    TEST_ASSERT_HAS(o, "target clock absent");
    TEST_ASSERT_HAS(o, "source auto, internal 4000000 Hz");
    o = type("clkcfg internal 2M");
    TEST_ASSERT_HAS(o, "source internal, internal 2000000 Hz");
    TEST_ASSERT_EQ_U32(pod_nco_step(2000000u, 125000000u), pod.clock_cfg[1]);
    o = type("clkcfg bogus");
    TEST_ASSERT_HAS(o, "usage: clkcfg");
    o = type("bus");
    TEST_ASSERT_HAS(o, "wait limit 1024, I register 00");
    o = type("bus 0 3f");
    TEST_ASSERT_HAS(o, "wait limit 0 (none), I register 3F");
    TEST_ASSERT_EQ_U32(0x3F0000u, pod.bus_cfg);
}

static void test_read_write_fill(void) {
    setup();
    const char *o = type("wr 8000 48 65 6c 6c 6f");
    TEST_ASSERT_EQ_U32(0u, cli.errors);
    TEST_ASSERT_EQ_U32(0x48u, pod.mem[0x8000]);
    TEST_ASSERT_EQ_U32(0x6Fu, pod.mem[0x8004]);
    o = type("rd 8000 5");
    TEST_ASSERT_HAS(o, "8000: 48 65 6C 6C 6F");
    TEST_ASSERT_HAS(o, "Hello");
    // more than one READ (128 bytes each), 16 per line
    o = type("rd 7ff0 #300");
    TEST_ASSERT_HAS(o, "7FF0: FF FF");
    TEST_ASSERT_HAS(o, "8000: 48 65");
    TEST_ASSERT_HAS(o, "8110: FF");  // 0x7FF0 + 288
    TEST_ASSERT(strstr(o, "8120:") == NULL);
    o = type("fill io:10 4 aa");
    TEST_ASSERT_EQ_U32(0xAAu, pod.io[0x13]);
    TEST_ASSERT_EQ_U32(0xFFu, pod.io[0x14]);
    // fixed address: every line labelled with the same port
    pod.io[0x10] = 0x5A;
    o = type("rd io:10! 20");
    TEST_ASSERT_HAS(o, "0010: 5A 5A");
    TEST_ASSERT(strstr(o, "0020:") == NULL);
    TEST_ASSERT_EQ_U32(0u, cli.errors);
    // argument errors
    o = type("wr m1:0 1");
    TEST_ASSERT_HAS(o, "bad parameter");
    o = type("wr 0 100");
    TEST_ASSERT_HAS(o, "bad number '100'");
    o = type("rd 0 10001");
    TEST_ASSERT_HAS(o, "bad number");
    o = type("rd");
    TEST_ASSERT_HAS(o, "usage: rd");
    o = type("fill zz:0 1 1");
    TEST_ASSERT_HAS(o, "bad bus address");
    TEST_ASSERT_EQ_U32(5u, cli.errors);
}

static void test_ramtest_and_errors(void) {
    setup();
    const char *o = type("ramtest 1000 10ff 2");
    TEST_ASSERT_HAS(o, "RAM test: done, 2 passes, 0 errors");
    TEST_ASSERT_EQ_U32(0u, cli.errors);
    pod.stuck0 = 0x10;  // D4 stuck low
    o = type("ramtest 1000 103f 1 w1");
    TEST_ASSERT_HAS(o, "RAM test: done, 1 passes, 64 errors");
    TEST_ASSERT_HAS(o, "first error at 1000: expected 10, read 00 (bits 10)");
    TEST_ASSERT_HAS(o, "last error at  103F");
    TEST_ASSERT_EQ_U32(1u, cli.errors);  // a test that finds errors counts as failed
    o = type("terrs");
    TEST_ASSERT_HAS(o, "32 logged errors");
    TEST_ASSERT_HAS(o, "  101F: expected 10, read 00");
    o = type("ramtest 1000 103f 0 stop");
    TEST_ASSERT_HAS(o, "running in the background");
    o = type("tstat");
    TEST_ASSERT_HAS(o, "RAM test: stopped on error");
    o = type("ramtest 2000 1000");
    TEST_ASSERT_HAS(o, "bad parameter (3, detail 1)");
    o = type("ramtest 0 1 1 bogus");
    TEST_ASSERT_HAS(o, "usage: ramtest");
}

static void test_romcrc_and_loops(void) {
    setup();
    for (unsigned i = 0; i < 0x100; i++) pod.mem[i] = (uint8_t)i;
    char want[32];
    snprintf(want, sizeof want, "CRC %08" PRIX32, crc32_mpeg2_bytes(pod.mem, 0x100));
    const char *o = type("romcrc 0 ff 3");
    TEST_ASSERT_HAS(o, "ROM CRC: done, 3 passes, 0 errors");
    TEST_ASSERT_HAS(o, want);
    pod.flaky = true;
    pod.flaky_addr = 0x80;
    o = type("romcrc 0 ff 2");
    TEST_ASSERT_HAS(o, "CHANGED between passes");
    TEST_ASSERT_HAS(o, "first pass CRC");
    pod.flaky = false;
    // background loop: bus commands are busy until tstop
    o = type("wrloop io:20! 1 55");
    TEST_ASSERT_HAS(o, "running in the background");
    o = type("rd 0");
    TEST_ASSERT_HAS(o, "error: pod: busy");
    o = type("tstop");
    TEST_ASSERT_HAS(o, "write loop: stopped");
    TEST_ASSERT_EQ_U32(0x55u, pod.io[0x20]);
    o = type("wrloop io:20! 1 55 2 alt");
    TEST_ASSERT_HAS(o, "write loop: done, 2 passes");
    TEST_ASSERT_EQ_U32(0xAAu, pod.io[0x20]);
    o = type("rdloop m1:0 10 1");
    TEST_ASSERT_HAS(o, "read loop: done, 1 passes");
    o = type("wrloop 0 1 1 2 x");
    TEST_ASSERT_HAS(o, "usage: wrloop");
}

static void test_wait_aborted_by_key(void) {
    setup();
    abort_after = 3;
    const char *o = type("romcrc 0 ffff 100");
    TEST_ASSERT_HAS(o, "ROM CRC: stopped,");
    TEST_ASSERT(!pod.test.busy);
}

static void test_echo(void) {
    setup();
    const char *o = type("echo");
    TEST_ASSERT_HAS(o, "1/1 ok");
    o = type("echo 40 #10");
    TEST_ASSERT_HAS(o, "10/10 ok");
    pod.drop_responses = 3;  // all attempts of one round lost
    o = type("echo 1 2");
    TEST_ASSERT_HAS(o, "round 0: error: timeout");
    TEST_ASSERT_HAS(o, "1/2 ok");
    o = type("echo 41");
    TEST_ASSERT_HAS(o, "bad number");
    abort_after = 1;
    o = type("echo 1 #1000");
    TEST_ASSERT_HAS(o, "1/1 ok");
}

int main(void) {
    RUN_TEST(test_parse_numbers);
    RUN_TEST(test_parse_ba);
    RUN_TEST(test_line_editing);
    RUN_TEST(test_help_and_unknown);
    RUN_TEST(test_status_mode_clock_bus);
    RUN_TEST(test_read_write_fill);
    RUN_TEST(test_ramtest_and_errors);
    RUN_TEST(test_romcrc_and_loops);
    RUN_TEST(test_wait_aborted_by_key);
    RUN_TEST(test_echo);
    return TEST_REPORT();
}
