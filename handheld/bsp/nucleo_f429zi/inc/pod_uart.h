// Pod link transport: USART6 at 10 Mbit/s 8N1 (OVER8), DMA2 for both directions.
//
// TX: DMA2 Stream6 Ch5 sends a whole message in one transfer, so there are no gaps inside it.
// RX: DMA2 Stream1 Ch5 fills a buffer; the USART idle-line interrupt ends the frame, copies it
//     into a one-frame mailbox and re-arms the DMA. Poll-only means at most one response is in
//     flight, so one mailbox is enough; a frame that arrives before the previous one was read
//     replaces it (counted in dropped_frames).
#ifndef POD_UART_H
#define POD_UART_H

#include <stdint.h>

#include "pod_client.h"

#define POD_UART_BAUD 10000000u

void pod_uart_init(void);

// Transport for pod_client_init(); valid after pod_uart_init().
const pod_transport_t *pod_uart_transport(void);

typedef struct {
    uint32_t frames;          // idle-terminated frames received
    uint32_t dropped_frames;  // frames overwritten before receive() read them
    uint32_t overruns;        // USART ORE (bytes after the DMA buffer filled)
    uint32_t framing_errors;  // USART FE
    uint32_t noise_errors;    // USART NE
} pod_uart_stats_t;

void pod_uart_get_stats(pod_uart_stats_t *stats);

#endif  // POD_UART_H
