// Debug command line for driving the pod by hand over a serial console.
//
// Platform-independent: characters come in through cli_input(), text goes out through the
// write callback, and the pod is reached through pod_cmd. The target app adds its own commands
// (link statistics, LEDs, ...) through the optional extra callback.
//
// Numbers are hex (an optional 0x is accepted); prefix # for decimal (#100 = 0x64). Frequencies
// are decimal with an optional k or M suffix. A bus address is [io:|m1:]addr[!]: io: and m1:
// select I/O or opcode-fetch space (default memory), a trailing ! repeats the same address.
// Type "help" for the command list.
#ifndef CLI_H
#define CLI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pod_cmd.h"

#define CLI_LINE_MAX 96
#define CLI_ARGS_MAX 40

typedef struct cli cli_t;

typedef struct {
    void *ctx;
    void (*write)(void *ctx, const char *s, size_t n);
    // Optional: polled while a command waits (test runs, echo/soak loops); true stops it. Should
    // not consume other type-ahead (the board and sim stop on Esc / Ctrl-C only).
    bool (*abort_requested)(void *ctx);
    // Optional: app commands, tried before the built-in ones. Return false if argv[0] is not
    // one of them. Errors are reported by the command itself.
    bool (*extra)(cli_t *cli, int argc, char **argv);
    // Optional: lines appended to "help".
    const char *extra_help;
    // Test poll interval in microseconds (default 20000).
    uint32_t poll_us;
} cli_io_t;

struct cli {
    cli_io_t io;
    pod_cmd_t *cmd;
    pod_link_base_t *link_base;  // optional: status shows link counts since this baseline
    char line[CLI_LINE_MAX];
    size_t len;
    bool last_cr;
    unsigned errors;  // commands that failed, for tests and LEDs
};

void cli_init(cli_t *cli, const cli_io_t *io, pod_cmd_t *cmd);

// Print the prompt.
void cli_prompt(cli_t *cli);

// Feed one received character: echo, backspace/DEL, Ctrl-C (discard line), CR or LF (run the
// line, then prompt; CR LF counts once).
void cli_input(cli_t *cli, char c);

// Run one command line (modified in place). Returns true on success.
bool cli_exec(cli_t *cli, char *line);

int cli_printf(cli_t *cli, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

// Report a failed pod_cmd call: transport result, or the pod's error code and detail.
void cli_report_error(cli_t *cli, pod_result_t r);

// Number syntax as above. False on garbage or overflow.
bool cli_parse_num(const char *s, uint32_t *out);
bool cli_parse_freq(const char *s, uint32_t *hz);
// Bus address word (POD_BA) from [io:|m1:]addr[!].
bool cli_parse_ba(const char *s, uint32_t *ba);

// Pin word line names (bit 0 = A0 ... bit 31 = /BUSACK) and the reverse (case-insensitive,
// leading / optional).
const char *cli_pin_name(unsigned bit);
bool cli_parse_pin(const char *s, unsigned *bit);

#endif  // CLI_H
