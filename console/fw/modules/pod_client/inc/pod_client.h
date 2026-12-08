// Handheld side of the poll-only request/response model (protocol/pod-link-protocol.md §4, §5).
//
// One command is outstanding at a time. The pod silently drops bad messages, so the client times
// out and resends with a new tag, up to max_attempts sends in total. Responses that fail
// validation or carry another tag (e.g. a late response to an earlier attempt) are counted and
// ignored; the wait continues until the time-out.
//
// Non-blocking: pod_client_start() sends, pod_client_poll() advances. pod_client_transact() is a
// blocking wrapper. Hardware is reached only through pod_transport_t, so this module runs
// unchanged on host (unit tests with a fake pod) and on the STM32.
#ifndef POD_CLIENT_H
#define POD_CLIENT_H

#include "pod_msg.h"

// Byte transport with line-idle framing, implemented by the USART/DMA driver on target.
typedef struct {
    void *ctx;
    // Start sending nwords words (LSB byte first) with no internal gaps. The implementation must
    // copy the words or finish with them before returning. Returns false if it cannot send now.
    bool (*send)(void *ctx, const uint32_t *words, size_t nwords);
    // If a frame (bytes between line-idle events) has been received, copy up to max_bytes of it
    // into buf and return its full length (which may exceed max_bytes: the caller then sees a
    // framing error). Return 0 if no frame is pending. Each frame is returned once.
    size_t (*receive)(void *ctx, uint32_t *buf, size_t max_bytes);
    // Drop any frame received but not yet returned.
    void (*flush_rx)(void *ctx);
    // Free-running microsecond counter; wraps at 2^32.
    uint32_t (*now_us)(void *ctx);
} pod_transport_t;

typedef struct {
    uint32_t timeout_us;   // per attempt, measured from the start of the send
    uint8_t max_attempts;  // total sends per command, >= 1
} pod_client_config_t;

#define POD_CLIENT_DEFAULT_TIMEOUT_US 2000u
#define POD_CLIENT_DEFAULT_ATTEMPTS   3u

typedef struct {
    uint32_t commands;   // pod_client_start() calls accepted
    uint32_t sends;      // messages sent, including retries
    uint32_t retries;    // sends after a time-out
    uint32_t ok;         // commands completed with a valid response
    uint32_t failed;     // commands that ran out of attempts
    uint32_t timeouts;   // attempts that timed out
    uint32_t send_busy;  // transport refused a send
    uint32_t rx_frames;  // frames received
    uint32_t rx_short;
    uint32_t rx_marker;
    uint32_t rx_length;
    uint32_t rx_framing;
    uint32_t rx_crc;
    uint32_t rx_stale;       // valid message with the wrong tag
    uint32_t rx_unexpected;  // valid message while no command was outstanding
} pod_client_stats_t;

typedef struct {
    uint8_t code;  // response code
    uint8_t tag;
    uint8_t len_words;
    uint32_t payload[POD_MAX_PAYLOAD_WORDS];
} pod_response_t;

typedef struct {
    const pod_transport_t *transport;
    pod_crc_fn crc;
    pod_client_config_t cfg;
    bool busy;
    uint8_t next_tag;
    uint8_t tag;  // tag of the outstanding attempt
    uint8_t attempts;
    uint32_t sent_at_us;
    size_t tx_words;
    uint32_t tx[POD_MSG_MAX_WORDS];
    uint32_t rx[POD_MSG_MAX_WORDS + 1];  // one spare word so overlong frames show as framing
    pod_client_stats_t stats;
} pod_client_t;

// cfg may be NULL for the defaults.
void pod_client_init(pod_client_t *c, const pod_transport_t *transport, pod_crc_fn crc,
                     const pod_client_config_t *cfg);

// Send a command. POD_RES_BUSY if one is outstanding or the transport refused the first send
// (nothing is outstanding then), POD_RES_ARG if len_words > POD_MAX_PAYLOAD_WORDS.
pod_result_t pod_client_start(pod_client_t *c, uint8_t code, const uint32_t *payload,
                              uint8_t len_words);

// Advance the outstanding command. Returns POD_RES_PENDING while waiting, POD_RES_OK with *rsp
// filled when a valid response with the matching tag arrives, or POD_RES_TIMEOUT after the last
// attempt timed out. With nothing outstanding it drains (and counts) stray frames and returns
// POD_RES_ARG.
pod_result_t pod_client_poll(pod_client_t *c, pod_response_t *rsp);

// Blocking start + poll.
pod_result_t pod_client_transact(pod_client_t *c, uint8_t code, const uint32_t *payload,
                                 uint8_t len_words, pod_response_t *rsp);

#endif  // POD_CLIENT_H
