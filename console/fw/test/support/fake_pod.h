// Host model of the pod behind a pod_transport_t (protocol/pod-link-protocol.md §4, §7 and
// protocol/pod-commands.md v0.2). Each send() is one idle-terminated frame. The fake validates it
// the way the pod does (silently dropping bad ones) and answers like the v0.2 command dispatcher:
// ECHO, status/mode/clock/bus get and set, READ/WRITE/FILL on a 64 KB memory and I/O space
// (0xFF until written; no target clock, so BS reports INTERNAL), the background tests and loops
// (RAM test, ROM CRC, read/write loop, as pod_test.sv), idle watchdog kicks (pod_idle.sv; the
// DRAM refresh setting is stored but has no visible effect), GET_PINS, the pin short test
// (pin_test.sv) and signature analysis (pod_sig.sv) with a modelled probe, error responses
// otherwise. Target power is off by default, like the dev kit (PIN_SHORT_TEST -> NO_POWER).
// Faults can be injected. Time is simulated: every now_us() call advances it by tick_us, and a
// running test issues test_cycles_per_us bus cycles per simulated microsecond.
//
// Differences from the pod, which tests must not depend on: bus cycles complete at once (the pod
// has up to 2 in flight, so after a stop or stop-on-error it may check 2 more cycles and log up
// to 2 more errors), and STOP_TEST takes effect immediately.
#ifndef FAKE_POD_H
#define FAKE_POD_H

#include "pod_client.h"

#define FAKE_POD_QUEUE 8

typedef struct {
    size_t nbytes;
    uint32_t words[POD_MSG_MAX_WORDS + 2];
    uint32_t ready_at_us;
} fake_pod_frame_t;

#define FAKE_POD_LOG_DEPTH 32

// Background test engine state (protocol/pod-commands.md §6).
typedef struct {
    // parameters
    uint8_t kind;  // 0 none, 1 RAM, 2 ROM CRC, 3 read loop, 4 write loop
    uint16_t base;
    uint32_t count;  // bytes per sweep
    uint8_t space;
    bool fixed;
    uint16_t passes;  // 0 = until stopped
    uint8_t ram_tests;
    bool stop_on_err;
    uint32_t seed;
    uint8_t wvalue;
    bool walt;
    // progress
    uint32_t iss_pass;
    uint32_t idx;
    uint8_t sub;
    uint8_t bitn;
    bool rw;
    uint32_t rng;
    uint32_t crc;
    // status, as GET_TEST_STATUS reports it
    bool busy, done, err_stopped, crc_changed;
    uint32_t passes_done, err_count, first_err, last_err, crc_last, crc_first;
    uint32_t log[FAKE_POD_LOG_DEPTH];
    unsigned log_count;
} fake_pod_test_t;

// What the probe touches: a fixed level, or one bit of each bus cycle's data or address.
enum fake_probe_src { FAKE_PROBE_LOW, FAKE_PROBE_HIGH, FAKE_PROBE_DATA, FAKE_PROBE_ADDR };

// Signature analysis state (pod_sig.sv)
typedef struct {
    bool en, aq;
    uint16_t start, stop;
    uint8_t delay;
    bool open;
    uint16_t lfsr;
    uint32_t n;
    bool valid, stable, changed;
    uint16_t sig_last, sig_first;
    uint32_t n_last, windows;
} fake_pod_sig_t;

// Field firmware update model (pod/docs/fw-update.md, pod-commands.md §9a): the Trion pod's
// configuration flash, the updater (golden image) and its boot policy, FPGA reloads (the link is
// silent while the FPGA loads) and the pod's power. With flash == NULL the pod is a MAX 10 build:
// FW_ENTER_UPDATER -> NOT_IMPL. The running application reports the version words stored in the
// first 8 bytes of the image it was booted from (LSB first: GET_STATUS w0, w1); test images put
// them there.
typedef struct {
    uint8_t *flash;  // POD_FW_FLASH_SIZE bytes owned by the test, or NULL
    uint8_t image;   // POD_IMAGE_APP or POD_IMAGE_UPDATER, once loaded
    bool powered;    // default true
    bool loading;    // FPGA configuration in progress: no answers
    uint8_t loading_image;
    uint32_t load_done_at;
    uint32_t answer_at;       // updater: checks done, answers from here
    uint32_t boot_at;         // updater: automatic boot from here, if armed and not kept
    bool boot_armed;          // updater: record valid and slot CRC matched at start
    bool kept;                // updater: a FW_* command arrived
    bool img_ok;              // FW_INFO w3 bit 1
    uint32_t app_w0, app_w1;  // GET_STATUS w0/w1 of the running application
    uint32_t upd_w0, upd_w1;  // ... and of the updater

    // timing, us
    uint32_t jedec;    // FW_INFO w0: the configuration flash's JEDEC ID (default W25Q16JV)
    uint32_t load_us;  // FPGA configuration (default 300 ms)
    // Updater start-up checks: CRC of the committed image at 256 ns per byte (0.174 s for a
    // 678,650-byte image), under 1 ms without a valid record. A FW_* command received meanwhile
    // is handled after them and keeps the updater.
    uint32_t window_us;  // boot window after the checks (default 100 ms)
    uint32_t reject_us;  // a rejected image falls back to the updater after this (default 2 s)

    // faults
    bool app_dead;      // the application never answers
    bool reject_image;  // the FPGA rejects application images (bad bitstream)
    // After a fallback, every reload goes to the updater until the pod's power cycles (seen on
    // the T20 kit, 2026-12-21). Default on, as the hardware; locked = in that state now.
    bool fallback_lock, locked;
    unsigned erase_fail;     // next erases fail: ERR_FLASH 2
    unsigned write_corrupt;  // next writes program one bit wrong (CRC mismatch later)
    unsigned enter_ignored;  // the application drops the next FW_ENTER_UPDATER commands
    bool fw_unknown;  // pod firmware older than the FW_* commands: UNKNOWN_CMD for all of them

    // counts
    unsigned erases_4k, erases_64k, writes, power_cycles, boots;
} fake_pod_fw_t;

typedef struct {
    // simulated clock
    uint32_t now;
    uint32_t tick_us;            // advance per now_us() call (default 1)
    uint32_t response_delay_us;  // time from send to response becoming receivable (default 20)

    // fault injection, each consumed one event at a time
    unsigned drop_commands;      // commands lost on the way to the pod
    unsigned drop_responses;     // responses lost on the way back
    unsigned corrupt_responses;  // responses with one bit flipped (CRC error)
    unsigned stale_responses;    // send an extra valid response with the previous tag first
    unsigned refuse_sends;       // transport send() returns false
    unsigned rewrite_response;   // apply rewrite_xor to the next response payload word 0 (and
    uint32_t rewrite_xor;        //   recompute the CRC, so it is valid but wrong)

    // target faults, seen by bus reads (READ, tests): byte = (mem & ~stuck0) | stuck1, and
    // addresses are ANDed with addr_mask (aliasing, e.g. a broken address line) for both reads
    // and writes. flaky_addr (if flaky) reads back a different value on every read.
    uint8_t stuck0;
    uint8_t stuck1;
    uint16_t addr_mask;
    bool flaky;
    uint16_t flaky_addr;
    uint8_t flaky_count;

    unsigned test_cycles_per_us;  // default 1
    fake_pod_test_t test;

    // target power (GET_STATUS w2; PIN_SHORT_TEST needs it)
    bool tgt_power;
    uint16_t tgt_mv;

    // pin faults in the pin word layout (POD_PIN_*), seen by PIN_SHORT_TEST and GET_PINS. The
    // data-bus faults stuck0/stuck1 above apply to D0-D7 here too. pin_short: lines short_a and
    // short_b (bit numbers) are shorted together, wired AND (the low driver wins).
    uint32_t pin_stuck0;
    uint32_t pin_stuck1;
    bool pin_short;
    uint8_t short_a, short_b;
    uint16_t last_addr;  // address of the last bus cycle (GET_PINS: the pod drives it)
    uint32_t pin_act;    // GET_PINS activity since the last GET_PINS (lines; inputs never change)

    // probe level from the console (signature analysis, GET_PINS w2 bit 6)
    uint8_t probe_src;  // enum fake_probe_src
    uint8_t probe_bit;  // FAKE_PROBE_DATA / _ADDR: which bit of the bus cycle

    // idle behaviours (SET_IDLE words as stored, GET_IDLE w3)
    uint32_t idle[3];
    uint32_t kicks;
    uint32_t idle_us_left;
    bool kick_pend;

    fake_pod_sig_t sig;

    fake_pod_fw_t fw;

    // pod state
    uint8_t mode;
    uint32_t clock_cfg[3];
    uint32_t bus_cfg;
    uint8_t mem[65536];
    uint8_t io[65536];

    // pod-side counters, like the pod's own
    unsigned rx_good;
    unsigned rx_crc_errors;
    unsigned rx_dropped;  // bad marker / length / short / framing
    unsigned last_tag_seen;

    // last frame as received, for byte-level checks
    size_t last_rx_bytes;
    uint32_t last_rx[POD_MSG_MAX_WORDS + 2];

    fake_pod_frame_t queue[FAKE_POD_QUEUE];  // sorted by ready_at_us
    unsigned q_count;

    pod_transport_t transport;
} fake_pod_t;

void fake_pod_init(fake_pod_t *p);

// Queue an arbitrary frame for the console to receive (ready immediately).
void fake_pod_inject_frame(fake_pod_t *p, const uint32_t *words, size_t nbytes);

// Run the test engine for n bus cycles now (no time passes). Tests use this to finish a
// background test without polling.
void fake_pod_run_test(fake_pod_t *p, unsigned n);

// Let us microseconds of simulated time pass (background tests and idle kicks run), as each
// now_us() call does for tick_us. Interactive hosts call it with real elapsed time while idle.
void fake_pod_advance(fake_pod_t *p, uint32_t us);

// Give the pod a configuration flash (POD_FW_FLASH_SIZE bytes) holding the image as its committed
// application (factory state), and run that application. flash == NULL: a MAX 10 pod.
void fake_pod_fw_factory(fake_pod_t *p, uint8_t *flash, const uint8_t *image, uint32_t len);

// Pod power (the console's TPS2553): off drops everything; on loads the updater, which then
// follows its boot policy.
void fake_pod_power(fake_pod_t *p, bool on);

#endif  // FAKE_POD_H
