#include "lcd_spi.h"

#include "bsp.h"
#include "gpio.h"

#define CS_PORT  GPIOD
#define CS_PIN   14u
#define DC_PORT  GPIOD
#define DC_PIN   15u
#define RST_PORT GPIOF
#define RST_PIN  12u

static void pin_write(GPIO_TypeDef *port, unsigned pin, bool high) {
    port->BSRR = high ? (1u << pin) : (1u << (pin + 16u));
}

static void bus_write(void *ctx, bool data, const uint8_t *bytes, size_t n) {
    (void)ctx;
    pin_write(DC_PORT, DC_PIN, data);
    pin_write(CS_PORT, CS_PIN, false);
    for (size_t i = 0; i < n; i++) {
        while ((SPI1->SR & SPI_SR_TXE) == 0u) {
        }
        *(volatile uint8_t *)&SPI1->DR = bytes[i];
    }
    // the panel samples D/C with the last bit of each byte: keep it until the shifter is empty
    while ((SPI1->SR & SPI_SR_TXE) == 0u) {
    }
    while ((SPI1->SR & SPI_SR_BSY) != 0u) {
    }
    pin_write(CS_PORT, CS_PIN, true);
}

static void bus_reset(void *ctx, bool active) {
    (void)ctx;
    pin_write(RST_PORT, RST_PIN, !active);
}

static void bus_delay(void *ctx, uint32_t us) {
    (void)ctx;
    bsp_delay_us(us);
}

static const display_bus_t kBus = {
    .ctx = NULL,
    .write = bus_write,
    .reset = bus_reset,
    .delay_us = bus_delay,
};

uint32_t lcd_spi_init(uint32_t max_hz) {
    RCC->AHB1ENR |=
        RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOBEN | RCC_AHB1ENR_GPIODEN | RCC_AHB1ENR_GPIOFEN;
    RCC->APB2ENR |= RCC_APB2ENR_SPI1EN;
    (void)RCC->APB2ENR;

    // idle levels before the pins become outputs: CS high, reset released
    pin_write(CS_PORT, CS_PIN, true);
    pin_write(DC_PORT, DC_PIN, false);
    pin_write(RST_PORT, RST_PIN, true);
    gpio_config(CS_PORT, CS_PIN, GPIO_MODE_OUT, 0, GPIO_PULL_NONE, GPIO_SPEED_MEDIUM);
    gpio_config(DC_PORT, DC_PIN, GPIO_MODE_OUT, 0, GPIO_PULL_NONE, GPIO_SPEED_MEDIUM);
    gpio_config(RST_PORT, RST_PIN, GPIO_MODE_OUT, 0, GPIO_PULL_NONE, GPIO_SPEED_LOW);
    gpio_config(GPIOA, 5, GPIO_MODE_AF, 5, GPIO_PULL_NONE, GPIO_SPEED_HIGH);  // SPI1_SCK
    gpio_config(GPIOB, 5, GPIO_MODE_AF, 5, GPIO_PULL_NONE, GPIO_SPEED_HIGH);  // SPI1_MOSI

    uint32_t br = 0;  // SCK = PCLK2 / 2^(br + 1)
    while (br < 7u && (BSP_PCLK2_HZ >> (br + 1u)) > max_hz) {
        br++;
    }
    SPI1->CR1 = 0;
    SPI1->CR2 = 0;
    // master, software NSS, one-line transmit only (BIDIMODE + BIDIOE): no MISO pin, no overrun
    SPI1->CR1 = SPI_CR1_BIDIMODE | SPI_CR1_BIDIOE | SPI_CR1_SSM | SPI_CR1_SSI | SPI_CR1_MSTR |
                (br << SPI_CR1_BR_Pos);
    SPI1->CR1 |= SPI_CR1_SPE;
    return BSP_PCLK2_HZ >> (br + 1u);
}

const display_bus_t *lcd_spi_bus(void) { return &kBus; }
