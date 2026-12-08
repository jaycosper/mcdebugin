#include "pod_uart.h"

#include <string.h>

#include "bsp.h"
#include "gpio.h"
#include "stm32f4xx.h"

void USART6_IRQHandler(void);

// One word more than the largest message, so an overlong frame is visible as
// > POD_MSG_MAX_BYTES (264) bytes.
#define RX_DMA_BYTES (POD_MSG_MAX_BYTES + 4u)
#define DMA_CHANNEL  5u  // USART6 on DMA2: RX Stream1 Ch5, TX Stream6 Ch5 (RM0090 table 43)
#define RX_STREAM    DMA2_Stream1
#define TX_STREAM    DMA2_Stream6
#define RX_FLAGS \
    (DMA_LIFCR_CTCIF1 | DMA_LIFCR_CHTIF1 | DMA_LIFCR_CTEIF1 | DMA_LIFCR_CDMEIF1 | DMA_LIFCR_CFEIF1)
#define TX_FLAGS \
    (DMA_HIFCR_CTCIF6 | DMA_HIFCR_CHTIF6 | DMA_HIFCR_CTEIF6 | DMA_HIFCR_CDMEIF6 | DMA_HIFCR_CFEIF6)

// Transceiver enables (console/docs/hw-spec.md §1.5)
#define PHY_PORT      GPIOF
#define PHY_DE_PIN    15u  // active high
#define PHY_RE_PIN    14u  // active low
#define PHY_SETTLE_US 10u  // enable/disable times are tens of ns; generous

// DMA buffers must be in SRAM (not CCM): .bss is.
static uint32_t tx_buf[POD_MSG_MAX_WORDS];
static uint32_t rx_dma[RX_DMA_BYTES / 4u];
static uint32_t mailbox[RX_DMA_BYTES / 4u];
static volatile size_t mailbox_len;
static volatile pod_uart_stats_t stats;

static void rx_arm(void) {
    DMA2->LIFCR = RX_FLAGS;
    RX_STREAM->M0AR = (uint32_t)rx_dma;
    RX_STREAM->NDTR = RX_DMA_BYTES;
    RX_STREAM->CR |= DMA_SxCR_EN;
}

static void phy_init(void) {
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOFEN;
    (void)RCC->AHB1ENR;
    // output levels first, so the pins come up with driver off and receiver off
    PHY_PORT->BSRR = (1u << (PHY_DE_PIN + 16u)) | (1u << PHY_RE_PIN);
    gpio_config(PHY_PORT, PHY_DE_PIN, GPIO_MODE_OUT, 0, GPIO_PULL_NONE, GPIO_SPEED_LOW);
    gpio_config(PHY_PORT, PHY_RE_PIN, GPIO_MODE_OUT, 0, GPIO_PULL_NONE, GPIO_SPEED_LOW);
}

void pod_uart_init(void) {
    phy_init();
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOGEN | RCC_AHB1ENR_DMA2EN;
    RCC->APB2ENR |= RCC_APB2ENR_USART6EN;
    (void)RCC->APB2ENR;

    gpio_config(GPIOG, 14, GPIO_MODE_AF, 8, GPIO_PULL_NONE, GPIO_SPEED_VERY_HIGH);  // TX
    gpio_config(GPIOG, 9, GPIO_MODE_AF, 8, GPIO_PULL_UP, GPIO_SPEED_VERY_HIGH);     // RX

    // OVER8 = 1: USARTDIV = fck / (8 * baud) = 90 MHz / 80 MHz = 1.125
    //   mantissa 1, fraction 0.125 * 8 = 1 (BRR[3] must stay 0 with OVER8)
    USART6->CR1 = 0;
    USART6->BRR = (1u << USART_BRR_DIV_Mantissa_Pos) | 1u;
    USART6->CR3 = USART_CR3_DMAR | USART_CR3_DMAT;
    USART6->CR1 = USART_CR1_OVER8 | USART_CR1_TE | USART_CR1_RE | USART_CR1_IDLEIE;

    // RX: peripheral -> memory, bytes, memory increment, very high priority
    RX_STREAM->CR = 0;
    while (RX_STREAM->CR & DMA_SxCR_EN) {
    }
    RX_STREAM->PAR = (uint32_t)&USART6->DR;
    RX_STREAM->CR = (DMA_CHANNEL << DMA_SxCR_CHSEL_Pos) | DMA_SxCR_PL | DMA_SxCR_MINC;

    // TX: memory -> peripheral, bytes, memory increment, high priority
    TX_STREAM->CR = 0;
    while (TX_STREAM->CR & DMA_SxCR_EN) {
    }
    TX_STREAM->PAR = (uint32_t)&USART6->DR;
    TX_STREAM->CR =
        (DMA_CHANNEL << DMA_SxCR_CHSEL_Pos) | DMA_SxCR_PL_1 | DMA_SxCR_MINC | DMA_SxCR_DIR_0;
    DMA2->HIFCR = TX_FLAGS;

    rx_arm();
    USART6->CR1 |= USART_CR1_UE;

    NVIC_SetPriority(USART6_IRQn, 1);
    NVIC_EnableIRQ(USART6_IRQn);
}

// Line idle after at least one byte: end of frame. Responses are sent without gaps and the pod
// stays silent until the next command, so stopping and re-arming the DMA here loses nothing.
void USART6_IRQHandler(void) {
    uint32_t sr = USART6->SR;
    if ((sr & USART_SR_IDLE) == 0) {
        return;
    }
    (void)USART6->DR;  // SR then DR read clears IDLE, ORE, NE, FE
    if (sr & USART_SR_ORE) stats.overruns++;
    if (sr & USART_SR_FE) stats.framing_errors++;
    if (sr & USART_SR_NE) stats.noise_errors++;

    RX_STREAM->CR &= ~DMA_SxCR_EN;
    while (RX_STREAM->CR & DMA_SxCR_EN) {
    }
    size_t n = RX_DMA_BYTES - RX_STREAM->NDTR;
    if (n != 0) {
        if (mailbox_len != 0) {
            stats.dropped_frames++;
        }
        memcpy(mailbox, rx_dma, n);
        mailbox_len = n;
        stats.frames++;
    }
    rx_arm();
}

static bool uart_send(void *ctx, const uint32_t *words, size_t nwords) {
    (void)ctx;
    if (nwords == 0 || nwords > POD_MSG_MAX_WORDS || (TX_STREAM->CR & DMA_SxCR_EN)) {
        return false;
    }
    memcpy(tx_buf, words, nwords * sizeof(uint32_t));
    DMA2->HIFCR = TX_FLAGS;  // flags must be clear before the stream is enabled
    TX_STREAM->M0AR = (uint32_t)tx_buf;
    TX_STREAM->NDTR = nwords * sizeof(uint32_t);
    __DMB();
    TX_STREAM->CR |= DMA_SxCR_EN;
    return true;
}

static size_t uart_receive(void *ctx, uint32_t *buf, size_t max_bytes) {
    (void)ctx;
    NVIC_DisableIRQ(USART6_IRQn);
    size_t n = mailbox_len;
    if (n != 0) {
        memcpy(buf, mailbox, n < max_bytes ? n : max_bytes);
        mailbox_len = 0;
    }
    NVIC_EnableIRQ(USART6_IRQn);
    return n;
}

static void uart_flush_rx(void *ctx) {
    (void)ctx;
    NVIC_DisableIRQ(USART6_IRQn);
    mailbox_len = 0;
    NVIC_EnableIRQ(USART6_IRQn);
}

void pod_uart_set_driver(bool on) {
    PHY_PORT->BSRR = on ? (1u << PHY_DE_PIN) : (1u << (PHY_DE_PIN + 16u));
}

void pod_uart_set_receiver(bool on) {
    PHY_PORT->BSRR = on ? (1u << (PHY_RE_PIN + 16u)) : (1u << PHY_RE_PIN);
}

bool pod_uart_driver_on(void) { return (PHY_PORT->ODR & (1u << PHY_DE_PIN)) != 0; }

bool pod_uart_receiver_on(void) { return (PHY_PORT->ODR & (1u << PHY_RE_PIN)) == 0; }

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
    NVIC_DisableIRQ(USART6_IRQn);
    out->frames = stats.frames;
    out->dropped_frames = stats.dropped_frames;
    out->overruns = stats.overruns;
    out->framing_errors = stats.framing_errors;
    out->noise_errors = stats.noise_errors;
    NVIC_EnableIRQ(USART6_IRQn);
}
