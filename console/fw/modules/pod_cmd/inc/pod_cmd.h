// Typed handheld API for the pod command set v0.2 (protocol/pod-commands.md).
//
// Each call runs one command through pod_client (time-out and retry included) and checks the
// response: the command's own code with the documented payload length gives POD_RES_OK; the
// error form (code | 0x80, one word) gives POD_RES_POD_ERROR with the pod's error code and detail
// in cmd->err / cmd->err_detail; anything else gives POD_RES_BAD_RESPONSE.
//
// Bus commands (READ/WRITE/FILL) get a longer time-out that scales with the number of bus cycles
// (POD_CMD_US_PER_CYCLE each), since the pod responds only once all cycles are done.
#ifndef POD_CMD_H
#define POD_CMD_H

#include "pod_client.h"

// Time-out allowance per bus cycle: a 3-4 T-state machine cycle at >= ~0.5 MHz.
#define POD_CMD_US_PER_CYCLE 8u

typedef struct {
    pod_client_t *client;
    uint8_t err;         // enum pod_err of the last POD_RES_POD_ERROR, else 0
    uint8_t err_detail;  // e.g. offending payload word index for POD_ERR_BAD_PARAM
    pod_response_t rsp;  // last raw response
} pod_cmd_t;

void pod_cmd_init(pod_cmd_t *cmd, pod_client_t *client);

// Any command. expect_words < 0 accepts any success payload length. timeout_us = 0 keeps the
// client's configured time-out.
pod_result_t pod_cmd_raw(pod_cmd_t *cmd, uint8_t code, const uint32_t *payload, uint8_t len_words,
                         int expect_words, uint32_t timeout_us);

const char *pod_err_str(uint8_t err);

// ---- Pod and mode -------------------------------------------------------------------------

typedef struct {
    uint8_t pod_type;  // 1 = Z80
    uint8_t fw_major, fw_minor, fw_patch;
    uint32_t git_hash;  // 28 bits
    uint8_t git_state;  // 0 clean, 0xF dirty
    uint8_t mode;       // enum pod_mode
    bool clk_present;
    bool clk_internal;
    bool test_running;
    bool tgt_power;
    uint16_t tgt_mv;
    uint8_t link_rx_errors;
    uint8_t link_dropped_cmds;
    uint8_t link_dropped_rsps;
} pod_status_info_t;

pod_result_t pod_cmd_get_status(pod_cmd_t *cmd, pod_status_info_t *out);

// Baseline for the pod's link counters (GET_STATUS w3: 8-bit, wrapping), so they can be shown as
// counts since a known point, e.g. after the bring-up tests, whose deliberate faults the pod
// counts as dropped commands (4 per run).
typedef struct {
    bool valid;
    uint8_t rx_errors;
    uint8_t dropped_cmds;
    uint8_t dropped_rsps;
} pod_link_base_t;

void pod_link_base_set(pod_link_base_t *b, const pod_status_info_t *raw);
// Turns st's raw link counters into counts since the baseline (nothing if b is NULL or not
// valid). A count below its baseline means the pod restarted (reprogrammed or power cycled): the
// baseline is cleared to 0 and the raw counts are shown. (After 256 or more new events a
// counter can also wrap below its baseline; then it reads low but not 0.)
void pod_link_base_apply(pod_link_base_t *b, pod_status_info_t *st);
pod_result_t pod_cmd_get_mode(pod_cmd_t *cmd, uint8_t *mode);
// *now (may be NULL) receives the mode in effect afterwards.
pod_result_t pod_cmd_set_mode(pod_cmd_t *cmd, uint8_t mode, uint8_t *now);

// Idle behaviours in TEST mode: watchdog kick (one write every period) and DRAM refresh.
typedef struct {
    bool wd_en;
    bool refresh_en;
    uint8_t wd_space;  // POD_SPACE_MEM or POD_SPACE_IO
    uint8_t wd_value;
    uint16_t wd_addr;
    uint16_t refresh_addr;  // M1 fetch address of the refresh cycles (point it at ROM)
    uint32_t wd_period_us;  // 0 = no kicks
    uint32_t kicks;         // GET_IDLE only: kicks since SET_IDLE
} pod_idle_cfg_t;

pod_result_t pod_cmd_get_idle(pod_cmd_t *cmd, pod_idle_cfg_t *out);
// Restarts the watchdog period and clears the kick count (cfg->kicks is ignored).
pod_result_t pod_cmd_set_idle(pod_cmd_t *cmd, const pod_idle_cfg_t *cfg);

// ---- Pins -----------------------------------------------------------------------------------

typedef struct {
    uint32_t lines;      // pin word (POD_PIN_*): A0-A15, D0-D7, CPU outputs; 1 = high
    uint8_t inputs;      // POD_PINS_WAIT ... POD_PINS_PROBE (GET_PINS w2)
    uint32_t lines_act;  // activity (w3/w4), same layout: 1 = changed since the last GET_PINS
    uint8_t inputs_act;  // activity of the inputs (w5)
} pod_pins_t;

// Command set v0.3: 6 response words (levels w0-w2, activity w3-w5). State of a line for
// display: pod_pin_state(level, activity, mask) from pod_link.h.

pod_result_t pod_cmd_get_pins(pod_cmd_t *cmd, pod_pins_t *out);

typedef struct {
    uint32_t read_low;    // lines read low in a pattern that drove them high
    uint32_t read_high;   // lines read high in a pattern that drove them low
    uint8_t nfail;        // failing patterns, 0 = all lines good
    uint8_t first_k;      // first failing pattern (pod_pst_pattern(k) is what was driven)
    uint32_t first_read;  // lines as read in pattern first_k
} pod_pst_result_t;

// Needs TEST mode and target power (else POD_ERR_NO_POWER).
pod_result_t pod_cmd_pin_short_test(pod_cmd_t *cmd, pod_pst_result_t *out);

// ---- Signature analysis ---------------------------------------------------------------------

typedef struct {
    bool enable;
    bool addr_qual;  // window from start to stop address, else one window per pass
    uint16_t start;
    uint16_t stop;
    uint8_t delay;  // sample delay, pod ticks, 0..POD_SIG_DELAY_MAX
} pod_sig_cfg_t;

typedef struct {
    uint16_t sig;  // last completed window; show with pod_sig_hp()
    bool valid;    // at least one window completed
    bool stable;   // the last two windows matched
    bool changed;  // some window differed from the first (sticky)
    bool overrun;
    bool enabled;
    bool open;         // a window is open
    uint32_t samples;  // in the last window
    uint32_t windows;
    uint16_t first;  // signature of the first window
} pod_sig_info_t;

// Clears the signature results gathered so far.
pod_result_t pod_cmd_sig_config(pod_cmd_t *cmd, const pod_sig_cfg_t *cfg);
pod_result_t pod_cmd_get_signature(pod_cmd_t *cmd, pod_sig_info_t *out);

// ---- Clock ----------------------------------------------------------------------------------

typedef struct {
    bool present;
    bool valid;
    bool internal;
    uint8_t losses;
    uint16_t glitches;
    uint32_t period;  // pod ticks, window average
    uint32_t high;
    uint32_t low;
    uint32_t min_period;
    uint32_t max_period;
    uint32_t tick_hz;  // pod tick frequency
} pod_clock_info_t;

pod_result_t pod_cmd_get_clock(pod_cmd_t *cmd, pod_clock_info_t *out);

// Target clock frequency in Hz from a GET_CLOCK result, 0 if not measured.
uint32_t pod_clock_hz(const pod_clock_info_t *clk);

typedef struct {
    uint8_t source;         // enum pod_clk_src
    uint32_t nco_step;      // internal clock, see pod_nco_step()
    uint32_t loss_timeout;  // ticks, 0 = never
} pod_clock_cfg_t;

pod_result_t pod_cmd_get_clock_cfg(pod_cmd_t *cmd, pod_clock_cfg_t *out);
pod_result_t pod_cmd_set_clock_cfg(pod_cmd_t *cmd, const pod_clock_cfg_t *cfg, bool clear_counts);

pod_result_t pod_cmd_get_bus(pod_cmd_t *cmd, uint16_t *wait_limit, uint8_t *i_reg);
pod_result_t pod_cmd_set_bus(pod_cmd_t *cmd, uint16_t wait_limit, uint8_t i_reg);

// ---- Bus access (TEST mode) ----------------------------------------------------------------
// ba: POD_BA(addr, space, fixed). *bs (may be NULL) receives the bus status word.

// n = 1..POD_MAX_RW_BYTES bytes into buf.
pod_result_t pod_cmd_read(pod_cmd_t *cmd, uint32_t ba, uint8_t *buf, uint16_t n, uint32_t *bs);
pod_result_t pod_cmd_write(pod_cmd_t *cmd, uint32_t ba, const uint8_t *buf, uint16_t n,
                           uint32_t *bs);
// count = 1..65536 write cycles of value.
pod_result_t pod_cmd_fill(pod_cmd_t *cmd, uint32_t ba, uint32_t count, uint8_t value, uint32_t *bs);

// ---- Tests and loops (protocol/pod-commands.md §6) ---------------------------------------------
// The start calls return as soon as the pod accepts the test; poll with pod_cmd_get_test_status
// or block in pod_cmd_test_wait. While a test runs, bus commands and SET_MODE get POD_ERR_BUSY.
// Field constants below are not (yet) in the shared pod_link.h, hence the local PODT_ prefix.

enum podt_kind {
    PODT_NONE = 0,
    PODT_RAM = 1,
    PODT_ROM_CRC = 2,
    PODT_READ_LOOP = 3,
    PODT_WRITE_LOOP = 4,
};

// RAM_TEST flags (word 2)
#define PODT_RAM_WALK0       (1u << 0)
#define PODT_RAM_WALK1       (1u << 1)
#define PODT_RAM_RANDOM      (1u << 2)
#define PODT_RAM_ALL         (PODT_RAM_WALK0 | PODT_RAM_WALK1 | PODT_RAM_RANDOM)
#define PODT_RAM_STOP_ON_ERR (1u << 8)

#define PODT_LOG_DEPTH 32u  // errors kept by the pod for GET_TEST_ERRORS

typedef struct {
    uint16_t addr;
    uint8_t expected;
    uint8_t actual;
} pod_test_err_t;

typedef struct {
    uint8_t kind;  // enum podt_kind
    bool running;
    bool done;  // all requested passes completed
    bool err_stopped;
    bool crc_changed;
    uint32_t passes;  // completed
    uint32_t err_count;
    pod_test_err_t first_err;
    pod_test_err_t last_err;
    uint32_t crc_last;  // ROM CRC / read loop: CRC of the last complete pass
    uint32_t crc_first;
    uint32_t bs;  // bus status accumulated over the test
} pod_test_status_t;

pod_test_err_t pod_test_err_unpack(uint32_t w);

// start..end inclusive; flags PODT_RAM_*; passes 0 = until stopped.
pod_result_t pod_cmd_ram_test(pod_cmd_t *cmd, uint16_t start, uint16_t end, uint32_t flags,
                              uint16_t passes, uint32_t seed);
pod_result_t pod_cmd_rom_crc(pod_cmd_t *cmd, uint16_t start, uint16_t end, uint16_t passes);
// count = 1..65536 bytes per pass.
pod_result_t pod_cmd_read_loop(pod_cmd_t *cmd, uint32_t ba, uint32_t count, uint16_t passes);
pod_result_t pod_cmd_write_loop(pod_cmd_t *cmd, uint32_t ba, uint32_t count, uint16_t passes,
                                uint8_t value, bool alternate);

pod_result_t pod_cmd_get_test_status(pod_cmd_t *cmd, pod_test_status_t *out);
// Stops the running test (if any) and reports its final status.
pod_result_t pod_cmd_stop_test(pod_cmd_t *cmd, pod_test_status_t *out);
// Up to max of the first logged errors; *n receives how many.
pod_result_t pod_cmd_get_test_errors(pod_cmd_t *cmd, pod_test_err_t *errs, size_t max, size_t *n);

// Poll every poll_us until the test is no longer running. POD_RES_TIMEOUT after timeout_us
// (0 = wait forever); the test keeps running then. *out holds the last status read.
pod_result_t pod_cmd_test_wait(pod_cmd_t *cmd, pod_test_status_t *out, uint32_t poll_us,
                               uint32_t timeout_us);

const char *pod_test_kind_str(uint8_t kind);

// ---- Bring-up -----------------------------------------------------------------------------

// ECHO: payload comes back unchanged, else POD_RES_MISMATCH.
pod_result_t pod_cmd_echo(pod_cmd_t *cmd, const uint32_t *payload, uint8_t len_words);

#endif  // POD_CMD_H
