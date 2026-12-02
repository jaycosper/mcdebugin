// Link bring-up tests against the pod's echo loopback (docs/pod-link-protocol.md §7).
//
// The pod currently answers every valid command with the same header and payload. These checks
// run on the target over the real link and on host against fake_pod. Platform-independent: all
// I/O goes through pod_client / pod_transport_t.
#ifndef POD_BRINGUP_H
#define POD_BRINGUP_H

#include "pod_client.h"

// Test 1: the CRC function against the spec's test vectors. Returns true if all match.
bool pod_bringup_crc_selftest(pod_crc_fn crc);

// One echo round trip; checks the response code, length and payload against the command.
// POD_ERR_MISMATCH if the echo differs.
pod_status_t pod_bringup_echo(pod_client_t *c, uint8_t code, const uint32_t *payload,
                              uint8_t len_words);

// Test 2: echo of the two test-vector messages.
pod_status_t pod_bringup_echo_vectors(pod_client_t *c);

typedef struct {
    uint32_t rounds;
    uint32_t ok;
    uint32_t mismatches;
    uint32_t timeouts;
    uint32_t other_errors;
} pod_bringup_stats_t;

// Test 3: rounds echoes with random length 0..32, random code and payload. *seed is a
// xorshift32 state (non-zero), updated so successive calls continue the sequence.
void pod_bringup_random(pod_client_t *c, uint32_t rounds, uint32_t *seed,
                        pod_bringup_stats_t *stats);

typedef enum {
    POD_FAULT_BAD_CRC,    // CRC word corrupted
    POD_FAULT_BAD_MARKER, // header marker not 0xA5
    POD_FAULT_BAD_LENGTH, // payload_length 33
    POD_FAULT_TRUNCATED,  // header says 4 words, only half the message is sent, then idle
    POD_FAULT_COUNT
} pod_fault_t;

const char *pod_fault_str(pod_fault_t fault);

// Test 4: send one deliberately bad message directly on the transport, check that nothing comes
// back within wait_us, then that a good echo works. POD_OK if both hold, POD_ERR_MISMATCH if the
// pod answered the bad message, else the status of the follow-up echo.
pod_status_t pod_bringup_fault(pod_client_t *c, pod_fault_t fault, uint32_t wait_us);

#endif  // POD_BRINGUP_H
