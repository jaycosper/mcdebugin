#include "sd_spi_hw.h"

#include "bsp.h"
#include "bsp_pins.h"
#include "hardware/gpio.h"
#include "hardware/spi.h"

#define SD_SPI spi0

void sd_spi_hw_init(void) {
    gpio_init(PIN_SD_CS);
    gpio_put(PIN_SD_CS, true);
    gpio_set_dir(PIN_SD_CS, GPIO_OUT);
    spi_init(SD_SPI, 400000u);  // mode 0; sd_spi sets the clock it needs
    gpio_set_function(PIN_SD_SCK, GPIO_FUNC_SPI);
    gpio_set_function(PIN_SD_MOSI, GPIO_FUNC_SPI);
    gpio_set_function(PIN_SD_MISO, GPIO_FUNC_SPI);
    gpio_pull_up(PIN_SD_MISO);
}

static void set_clock(void *ctx, uint32_t hz) {
    (void)ctx;
    spi_set_baudrate(SD_SPI, hz);
}

static void select(void *ctx, bool on) {
    (void)ctx;
    gpio_put(PIN_SD_CS, !on);
}

static uint8_t xfer(void *ctx, uint8_t out) {
    (void)ctx;
    uint8_t in = 0xFF;
    spi_write_read_blocking(SD_SPI, &out, &in, 1);
    return in;
}

static void recv(void *ctx, uint8_t *buf, uint32_t n) {
    (void)ctx;
    spi_read_blocking(SD_SPI, 0xFF, buf, n);
}

static void delay(void *ctx, uint32_t us) {
    (void)ctx;
    bsp_delay_us(us);
}

static const sd_spi_bus_t bus = {NULL, set_clock, select, xfer, recv, delay};

const sd_spi_bus_t *sd_spi_hw_bus(void) { return &bus; }
