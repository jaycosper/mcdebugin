#include "console.h"

#include <stdarg.h>
#include <stdio.h>

#include "bsp.h"
#include "gpio.h"
#include "stm32f4xx.h"

#define CONSOLE_BAUD 115200u
#define RX_SIZE      256u  // power of two

// Receive ring, filled by the interrupt so input is not lost while the main loop is busy (a
// long command, or pasted lines). Single producer (IRQ), single consumer (console_getc).
static volatile uint8_t rx_buf[RX_SIZE];
static volatile uint32_t rx_head;  // written by the IRQ
static volatile uint32_t rx_tail;  // written by console_getc

void USART3_IRQHandler(void);

void console_init(void) {
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIODEN;
    RCC->APB1ENR |= RCC_APB1ENR_USART3EN;
    (void)RCC->APB1ENR;
    gpio_config(GPIOD, 8, GPIO_MODE_AF, 7, GPIO_PULL_NONE, GPIO_SPEED_MEDIUM);  // USART3_TX
    gpio_config(GPIOD, 9, GPIO_MODE_AF, 7, GPIO_PULL_UP, GPIO_SPEED_MEDIUM);    // USART3_RX
    // OVER8 = 0: BRR = fck / baud, rounded
    USART3->BRR = (BSP_PCLK1_HZ + CONSOLE_BAUD / 2u) / CONSOLE_BAUD;
    USART3->CR1 = USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE | USART_CR1_UE;
    NVIC_SetPriority(USART3_IRQn, 3);  // below the pod link (USART6, 1)
    NVIC_EnableIRQ(USART3_IRQn);
}

void USART3_IRQHandler(void) {
    uint32_t sr = USART3->SR;
    if (sr & (USART_SR_RXNE | USART_SR_ORE | USART_SR_FE | USART_SR_NE)) {
        uint8_t c = (uint8_t)USART3->DR;  // SR then DR read also clears the error flags
        uint32_t h = rx_head;
        if ((sr & USART_SR_RXNE) && h - rx_tail < RX_SIZE) {  // full: drop the character
            rx_buf[h % RX_SIZE] = c;
            rx_head = h + 1u;
        }
    }
}

void console_write(const char *s, size_t n) {
    for (size_t i = 0; i < n; i++) {
        while ((USART3->SR & USART_SR_TXE) == 0) {
        }
        USART3->DR = (uint8_t)s[i];
    }
}

int console_getc(void) {
    uint32_t t = rx_tail;
    if (t == rx_head) {
        return -1;
    }
    uint8_t c = rx_buf[t % RX_SIZE];
    rx_tail = t + 1u;
    return c;
}

bool console_abort_requested(void) {
    uint32_t head = rx_head;
    for (uint32_t t = rx_tail; t != head; t++) {
        uint8_t c = rx_buf[t % RX_SIZE];
        if (c == 0x1Bu || c == 0x03u) {
            // drop only this key: shift the earlier characters up by one, into the consumer's
            // part of the ring (the IRQ only writes at rx_head)
            for (uint32_t i = t; i != rx_tail; i--) {
                rx_buf[i % RX_SIZE] = rx_buf[(i - 1u) % RX_SIZE];
            }
            rx_tail = rx_tail + 1u;
            return true;
        }
    }
    return false;
}

int console_printf(const char *fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n > 0) {
        console_write(buf, (size_t)n < sizeof buf ? (size_t)n : sizeof buf - 1u);
    }
    return n;
}
