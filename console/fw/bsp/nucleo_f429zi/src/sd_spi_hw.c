// SPI2 master, mode 0, 8 bit, polled (RM0090 §28).
#include "sd_spi_hw.h"

#include <stddef.h>

#include "bsp.h"
#include "gpio.h"
#include "stm32f4xx.h"

void sd_spi_hw_init(void) {
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOBEN | RCC_AHB1ENR_GPIOCEN;
    RCC->APB1ENR |= RCC_APB1ENR_SPI2EN;
    (void)RCC->APB1ENR;
    GPIOB->BSRR = 1u << 12;  // CS high
    gpio_config(GPIOB, 12, GPIO_MODE_OUT, 0, GPIO_PULL_NONE, GPIO_SPEED_MEDIUM);
    gpio_config(GPIOB, 13, GPIO_MODE_AF, 5, GPIO_PULL_NONE, GPIO_SPEED_HIGH);
    gpio_config(GPIOB, 15, GPIO_MODE_AF, 5, GPIO_PULL_NONE, GPIO_SPEED_HIGH);
    gpio_config(GPIOC, 2, GPIO_MODE_AF, 5, GPIO_PULL_UP, GPIO_SPEED_HIGH);
    SPI2->CR1 = 0;
}

static void set_clock(void *ctx, uint32_t hz) {
    (void)ctx;
    uint32_t br = 0;
    while (br < 7u && (BSP_PCLK1_HZ >> (br + 1u)) > hz) br++;
    SPI2->CR1 = 0;
    SPI2->CR1 = SPI_CR1_MSTR | SPI_CR1_SSM | SPI_CR1_SSI | (br << SPI_CR1_BR_Pos);
    SPI2->CR1 |= SPI_CR1_SPE;
}

static void select(void *ctx, bool on) {
    (void)ctx;
    while (SPI2->SR & SPI_SR_BSY) {
    }
    GPIOB->BSRR = on ? (1u << (12 + 16)) : (1u << 12);
}

static uint8_t xfer(void *ctx, uint8_t out) {
    (void)ctx;
    while ((SPI2->SR & SPI_SR_TXE) == 0u) {
    }
    *(volatile uint8_t *)&SPI2->DR = out;
    while ((SPI2->SR & SPI_SR_RXNE) == 0u) {
    }
    return *(volatile uint8_t *)&SPI2->DR;
}

static void recv(void *ctx, uint8_t *buf, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) buf[i] = xfer(ctx, 0xFF);
}

static void delay(void *ctx, uint32_t us) {
    (void)ctx;
    bsp_delay_us(us);
}

static const sd_spi_bus_t bus = {NULL, set_clock, select, xfer, recv, delay};

const sd_spi_bus_t *sd_spi_hw_bus(void) { return &bus; }
