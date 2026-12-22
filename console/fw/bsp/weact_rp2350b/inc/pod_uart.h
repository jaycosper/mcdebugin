// Pod link transport: a PIO UART at 10 Mbit/s 8N1 (PIO0, src/pod_link.pio: 15 PIO clocks per bit
// at 150 MHz), one DMA channel per direction.
//
// TX: DMA feeds the TX state machine a whole message, so there are no gaps inside it.
// RX: DMA fills a buffer from the RX state machine. A frame ends when the line has been idle for
//     POD_UART_IDLE_US (checked in receive(); the pod sends a response without gaps and is then
//     silent until the next command), then the buffer is handed over and the DMA re-armed.
//
// LVDS transceiver (SN65LVDS180) enables: GP4 -> DE (active high), GP5 -> RE (active low).
// pod_uart_init() leaves both off; pod_uart_link_enable(true) turns the receiver on first, then
// the driver. Without a transceiver (bench wiring) the pins do nothing.
#ifndef POD_UART_H
#define POD_UART_H

#include <stdbool.h>
#include <stdint.h>

#include "pod_client.h"

#define POD_UART_BAUD    10000000u
#define POD_UART_IDLE_US 5u  // 50 bit times; the pod's own receiver uses 40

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
    uint32_t dropped_frames;  // frames longer than the receive buffer (cut)
    uint32_t overruns;        // RX state machine stalled on a full FIFO (bytes lost)
    uint32_t framing_errors;  // stop bit low
    uint32_t noise_errors;    // not detected by the PIO receiver: always 0
} pod_uart_stats_t;

void pod_uart_get_stats(pod_uart_stats_t *stats);

#endif  // POD_UART_H
