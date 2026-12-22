#include "lcd_spi.h"

#include "bsp.h"
#include "bsp_pins.h"
#include "hardware/gpio.h"
#include "hardware/spi.h"

#define LCD_SPI spi1

static void out_pin(uint pin, bool level) {
    gpio_init(pin);
    gpio_put(pin, level);
    gpio_set_dir(pin, GPIO_OUT);
}

static void bus_write(void *ctx, bool data, const uint8_t *bytes, size_t n) {
    (void)ctx;
    gpio_put(PIN_LCD_DC, data);
    gpio_put(PIN_LCD_CS, false);
    spi_write_blocking(LCD_SPI, bytes, n);  // returns once the last bit is out
    gpio_put(PIN_LCD_CS, true);
}

static void bus_reset(void *ctx, bool active) {
    (void)ctx;
    gpio_put(PIN_LCD_RST, !active);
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
    out_pin(PIN_LCD_CS, true);
    out_pin(PIN_LCD_DC, true);
    out_pin(PIN_LCD_RST, true);
    const uint hz = spi_init(LCD_SPI, max_hz);  // mode 0, 8 bit, MSB first
    gpio_set_function(PIN_LCD_SCK, GPIO_FUNC_SPI);
    gpio_set_function(PIN_LCD_MOSI, GPIO_FUNC_SPI);
    return hz;
}

const display_bus_t *lcd_spi_bus(void) { return &kBus; }
