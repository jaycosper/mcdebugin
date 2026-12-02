// Host model of the pod behind a pod_transport_t (docs/pod-link-protocol.md §4, §7 and
// docs/pod-commands.md v0.1). Each send() is one idle-terminated frame. The fake validates it the
// way the pod does (silently dropping bad ones) and answers like the v0.1 command dispatcher:
// ECHO, status/mode/clock/bus get and set, READ/WRITE/FILL on a 64 KB memory and I/O space
// (0xFF until written; no target clock, so BS reports INTERNAL), error responses otherwise.
// Faults can be injected. Time is simulated: every now_us() call advances it by tick_us.
#ifndef FAKE_POD_H
#define FAKE_POD_H

#include "pod_client.h"

#define FAKE_POD_QUEUE 8

typedef struct {
    size_t nbytes;
    uint32_t words[POD_MSG_MAX_WORDS + 2];
    uint32_t ready_at_us;
} fake_pod_frame_t;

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

// Queue an arbitrary frame for the handheld to receive (ready immediately).
void fake_pod_inject_frame(fake_pod_t *p, const uint32_t *words, size_t nbytes);

#endif  // FAKE_POD_H
