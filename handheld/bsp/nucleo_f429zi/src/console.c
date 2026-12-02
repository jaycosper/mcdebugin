#include "console.h"

#include <stdarg.h>
#include <stdio.h>

#include "bsp.h"
#include "gpio.h"
#include "stm32f4xx.h"

#define CONSOLE_BAUD 115200u

void console_init(void) {
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIODEN;
    RCC->APB1ENR |= RCC_APB1ENR_USART3EN;
    (void)RCC->APB1ENR;
    gpio_config(GPIOD, 8, GPIO_MODE_AF, 7, GPIO_PULL_NONE, GPIO_SPEED_MEDIUM);  // USART3_TX
    gpio_config(GPIOD, 9, GPIO_MODE_AF, 7, GPIO_PULL_UP, GPIO_SPEED_MEDIUM);    // USART3_RX
    // OVER8 = 0: BRR = fck / baud, rounded
    USART3->BRR = (BSP_PCLK1_HZ + CONSOLE_BAUD / 2u) / CONSOLE_BAUD;
    USART3->CR1 = USART_CR1_TE | USART_CR1_RE | USART_CR1_UE;
}

void console_write(const char *s, size_t n) {
    for (size_t i = 0; i < n; i++) {
        while ((USART3->SR & USART_SR_TXE) == 0) {
        }
        USART3->DR = (uint8_t)s[i];
    }
}

int console_getc(void) {
    uint32_t sr = USART3->SR;
    if (sr & (USART_SR_RXNE | USART_SR_ORE | USART_SR_FE | USART_SR_NE)) {
        uint8_t c = (uint8_t)USART3->DR;  // SR then DR read also clears the error flags
        if (sr & USART_SR_RXNE) {
            return c;
        }
    }
    return -1;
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
