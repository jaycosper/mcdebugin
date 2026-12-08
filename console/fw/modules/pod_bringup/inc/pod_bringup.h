// Link bring-up tests (protocol/pod-link-protocol.md §7) against the pod's firmware (v0.1 and
// later).
//
// Echo tests use the ECHO command (0x7F), which returns any 0..64-word payload unchanged. The
// command checks expect the EK-10M08E144 dev kit with no target attached (no target clock,
// reads return 0xFF). Platform-independent: all I/O goes through pod_client / pod_cmd.
#ifndef POD_BRINGUP_H
#define POD_BRINGUP_H

#include "pod_cmd.h"

// Test 1: the CRC function against the spec's test vectors. Returns true if all match.
bool pod_bringup_crc_selftest(pod_crc_fn crc);

// Test 2: ECHO of known payloads: empty, the test-vector payload, and a full 64-word ramp.
pod_result_t pod_bringup_echo_known(pod_cmd_t *cmd);

typedef struct {
    uint32_t rounds;
    uint32_t ok;
    uint32_t mismatches;
    uint32_t timeouts;
    uint32_t other_errors;
} pod_bringup_stats_t;

// Test 3: rounds ECHOs with random length 0..64 and random payload. *seed is a xorshift32 state
// (non-zero), updated so successive calls continue the sequence.
void pod_bringup_random(pod_cmd_t *cmd, uint32_t rounds, uint32_t *seed,
                        pod_bringup_stats_t *stats);

typedef enum {
    POD_FAULT_BAD_CRC,     // CRC word corrupted
    POD_FAULT_BAD_MARKER,  // header marker not 0xA5
    POD_FAULT_BAD_LENGTH,  // payload_length = POD_MAX_PAYLOAD_WORDS + 1
    POD_FAULT_TRUNCATED,   // header says 4 words, only half the message is sent, then idle
    POD_FAULT_COUNT
} pod_fault_t;

const char *pod_fault_str(pod_fault_t fault);

// Test 4: send one deliberately bad message directly on the transport, check that nothing comes
// back within wait_us, then that a good ECHO works. POD_RES_OK if both hold, POD_RES_MISMATCH
// if the pod answered the bad message, else the result of the follow-up ECHO.
pod_result_t pod_bringup_fault(pod_cmd_t *cmd, pod_fault_t fault, uint32_t wait_us);

// Test 5: command checks. Each is POD_RES_OK, POD_RES_MISMATCH if the pod answered with
// unexpected values, or the command's error.
typedef struct {
    pod_result_t status;   // GET_STATUS: pod type 1 (Z80)
    pod_result_t clock;    // GET_CLOCK: no target clock, running on internal, tick 125 MHz
    pod_result_t read;     // READ 128 bytes of memory at 0: all 0xFF
    pod_result_t unknown;  // unassigned code 0x7E: error response ERR_UNKNOWN_CMD
    pod_result_t rom_crc;  // background ROM_CRC of 0x0000-0x00FF, 2 passes: done, CRC of 0xFFs
    pod_status_info_t status_info;
    pod_test_status_t test_status;
    pod_clock_info_t clock_info;
} pod_bringup_cmd_results_t;

// POD_RES_OK if every check passed, else the first failure.
pod_result_t pod_bringup_commands(pod_cmd_t *cmd, pod_bringup_cmd_results_t *out);

#endif  // POD_BRINGUP_H
