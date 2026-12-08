// Pod link transport: USART6 at 10 Mbit/s 8N1 (OVER8), DMA2 for both directions.
//
// TX: DMA2 Stream6 Ch5 sends a whole message in one transfer, so there are no gaps inside it.
// RX: DMA2 Stream1 Ch5 fills a buffer; the USART idle-line interrupt ends the frame, copies it
//     into a one-frame mailbox and re-arms the DMA. Poll-only means at most one response is in
//     flight, so one mailbox is enough; a frame that arrives before the previous one was read
//     replaces it (counted in dropped_frames).
//
// LVDS transceiver (SN65LVDS180, console/docs/hw-spec.md §1.5) enables:
//   PF15 (Zio D2, CN10-12) -> DE, active high: driver on
//   PF14 (Zio D4, CN10-8)  -> RE, active low: receiver output on (off = high-Z; the PG9 pull-up
//                             then holds RX idle)
// pod_uart_init() leaves both off; pod_uart_link_enable(true) turns the receiver on first, then
// the driver (TX idles high, so the pod sees a clean idle line), and discards anything received
// while switching. Without a transceiver (bench wiring) the pins do nothing.
#ifndef POD_UART_H
#define POD_UART_H

#include <stdbool.h>
#include <stdint.h>

#include "pod_client.h"

#define POD_UART_BAUD 10000000u

void pod_uart_init(void);

// Turn the transceiver on (receiver, then driver) or off (driver, then receiver).
void pod_uart_link_enable(bool on);
// Individual control, for bring-up.
void pod_uart_set_driver(bool on);
void pod_uart_set_receiver(bool on);
bool pod_uart_driver_on(void);
bool pod_uart_receiver_on(void);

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
