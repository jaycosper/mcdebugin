#include "pod_uart.h"

#include <string.h>

#include "bsp.h"
#include "bsp_pins.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/pio.h"
#include "pod_link.pio.h"

#define PHY_SETTLE_US  10u  // transceiver enable/disable: tens of ns; generous
#define CYCLES_PER_BIT 15u  // pod_link.pio
#define RX_BYTES       (POD_MSG_MAX_WORDS * 4u + 64u)  // one frame, with room to spot an oversize

static PIO const pio = pio0;
static uint sm_tx, sm_rx;
static int dma_tx, dma_rx;

static uint8_t tx_buf[POD_MSG_MAX_WORDS * 4u] __attribute__((aligned(4)));
static uint8_t rx_buf[RX_BYTES] __attribute__((aligned(4)));
static uint32_t rx_seen;     // bytes received at the last receive() call
static uint32_t rx_seen_us;  // when that count last changed
static pod_uart_stats_t stats;

static uint32_t rx_count(void) {
    return (uint32_t)(dma_channel_hw_addr((uint)dma_rx)->write_addr - (uintptr_t)rx_buf);
}

static void rx_arm(void) {
    dma_channel_abort((uint)dma_rx);
    // drop bytes still in the RX FIFO: they belong to the frame just taken (or to noise)
    while (!pio_sm_is_rx_fifo_empty(pio, sm_rx)) {
        (void)pio_sm_get(pio, sm_rx);
    }
    dma_channel_set_write_addr((uint)dma_rx, rx_buf, false);
    dma_channel_set_trans_count((uint)dma_rx, RX_BYTES, true);
    rx_seen = 0;
}

// Framing errors (IRQ flag 0) and RX stalls (FIFO full: bytes lost), into the counters.
static void rx_check_errors(void) {
    if (pio->irq & 1u) {
        pio->irq = 1u;
        stats.framing_errors++;
    }
    const uint32_t stall = 1u << (PIO_FDEBUG_RXSTALL_LSB + sm_rx);
    if (pio->fdebug & stall) {
        pio->fdebug = stall;
        stats.overruns++;
    }
}

static void pins_init(void) {
    gpio_init(PIN_POD_DE);
    gpio_put(PIN_POD_DE, false);  // driver off
    gpio_set_dir(PIN_POD_DE, GPIO_OUT);
    gpio_init(PIN_POD_RE_N);
    gpio_put(PIN_POD_RE_N, true);  // receiver off
    gpio_set_dir(PIN_POD_RE_N, GPIO_OUT);
}

void pod_uart_init(void) {
    pins_init();
    const float div = (float)clock_get_hz(clk_sys) / (float)(POD_UART_BAUD * CYCLES_PER_BIT);

    // TX: line high before the pin goes to the PIO
    sm_tx = (uint)pio_claim_unused_sm(pio, true);
    uint off = pio_add_program(pio, &pod_tx_program);
    pio_sm_set_pins_with_mask(pio, sm_tx, 1u << PIN_POD_TX, 1u << PIN_POD_TX);
    pio_sm_set_pindirs_with_mask(pio, sm_tx, 1u << PIN_POD_TX, 1u << PIN_POD_TX);
    pio_gpio_init(pio, PIN_POD_TX);
    pio_sm_config c = pod_tx_program_get_default_config(off);
    sm_config_set_out_shift(&c, true, false, 32);
    sm_config_set_out_pins(&c, PIN_POD_TX, 1);
    sm_config_set_sideset_pins(&c, PIN_POD_TX);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_TX);
    sm_config_set_clkdiv(&c, div);
    pio_sm_init(pio, sm_tx, off, &c);
    pio_sm_set_enabled(pio, sm_tx, true);

    // RX: pull-up so an unconnected line idles high
    sm_rx = (uint)pio_claim_unused_sm(pio, true);
    off = pio_add_program(pio, &pod_rx_program);
    pio_sm_set_consecutive_pindirs(pio, sm_rx, PIN_POD_RX, 1, false);
    pio_gpio_init(pio, PIN_POD_RX);
    gpio_pull_up(PIN_POD_RX);
    c = pod_rx_program_get_default_config(off);
    sm_config_set_in_pins(&c, PIN_POD_RX);
    sm_config_set_jmp_pin(&c, PIN_POD_RX);
    sm_config_set_in_shift(&c, true, false, 32);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_RX);
    sm_config_set_clkdiv(&c, div);
    pio_sm_init(pio, sm_rx, off, &c);
    pio_sm_set_enabled(pio, sm_rx, true);

    // DMA: bytes to the TX FIFO, bytes from bits 31:24 of the RX FIFO
    dma_tx = dma_claim_unused_channel(true);
    dma_channel_config d = dma_channel_get_default_config((uint)dma_tx);
    channel_config_set_transfer_data_size(&d, DMA_SIZE_8);
    channel_config_set_read_increment(&d, true);
    channel_config_set_write_increment(&d, false);
    channel_config_set_dreq(&d, pio_get_dreq(pio, sm_tx, true));
    dma_channel_configure((uint)dma_tx, &d, &pio->txf[sm_tx], tx_buf, 0, false);

    dma_rx = dma_claim_unused_channel(true);
    d = dma_channel_get_default_config((uint)dma_rx);
    channel_config_set_transfer_data_size(&d, DMA_SIZE_8);
    channel_config_set_read_increment(&d, false);
    channel_config_set_write_increment(&d, true);
    channel_config_set_dreq(&d, pio_get_dreq(pio, sm_rx, false));
    channel_config_set_high_priority(&d, true);
    dma_channel_configure((uint)dma_rx, &d, rx_buf, (const volatile uint8_t *)&pio->rxf[sm_rx] + 3,
                          RX_BYTES, false);
    rx_arm();
}

static bool uart_send(void *ctx, const uint32_t *words, size_t nwords) {
    (void)ctx;
    if (nwords == 0 || nwords > POD_MSG_MAX_WORDS || dma_channel_is_busy((uint)dma_tx)) {
        return false;
    }
    memcpy(tx_buf, words, nwords * sizeof(uint32_t));
    dma_channel_transfer_from_buffer_now((uint)dma_tx, tx_buf, nwords * sizeof(uint32_t));
    return true;
}

// A frame is complete once bytes have arrived and the count has not moved for POD_UART_IDLE_US.
static size_t uart_receive(void *ctx, uint32_t *buf, size_t max_bytes) {
    (void)ctx;
    rx_check_errors();
    const uint32_t now = bsp_now_us();
    const uint32_t n = rx_count();
    if (n != rx_seen) {
        rx_seen = n;
        rx_seen_us = now;
        if (n < RX_BYTES) {
            return 0;
        }
        stats.dropped_frames++;  // buffer full: hand over what there is (an oversize frame)
    } else if (n == 0 || now - rx_seen_us < POD_UART_IDLE_US) {
        return 0;
    }
    memcpy(buf, rx_buf, n < max_bytes ? n : max_bytes);
    stats.frames++;
    rx_arm();
    return n;
}

static void uart_flush_rx(void *ctx) {
    (void)ctx;
    rx_arm();
}

void pod_uart_set_driver(bool on) { gpio_put(PIN_POD_DE, on); }

void pod_uart_set_receiver(bool on) { gpio_put(PIN_POD_RE_N, !on); }

bool pod_uart_driver_on(void) { return gpio_get_out_level(PIN_POD_DE); }

bool pod_uart_receiver_on(void) { return !gpio_get_out_level(PIN_POD_RE_N); }

void pod_uart_link_enable(bool on) {
    if (on) {
        pod_uart_set_receiver(true);
        bsp_delay_us(PHY_SETTLE_US);
        pod_uart_set_driver(true);
    } else {
        pod_uart_set_driver(false);
        bsp_delay_us(PHY_SETTLE_US);
        pod_uart_set_receiver(false);
    }
    // anything that arrived while the receiver output was switching is not a response
    bsp_delay_us(PHY_SETTLE_US);
    uart_flush_rx(NULL);
}

static uint32_t uart_now_us(void *ctx) {
    (void)ctx;
    return bsp_now_us();
}

static const pod_transport_t kTransport = {
    .ctx = NULL,
    .send = uart_send,
    .receive = uart_receive,
    .flush_rx = uart_flush_rx,
    .now_us = uart_now_us,
};

const pod_transport_t *pod_uart_transport(void) { return &kTransport; }

void pod_uart_get_stats(pod_uart_stats_t *out) {
    rx_check_errors();
    *out = stats;
}
