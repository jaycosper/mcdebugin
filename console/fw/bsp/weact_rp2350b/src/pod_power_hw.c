#include "pod_power_hw.h"

#include "bsp.h"
#include "bsp_pins.h"
#include "hardware/adc.h"
#include "hardware/gpio.h"
#include "pod_uart.h"

#define ADC_FIRST_PIN 40u  // RP2350B: ADC0-7 on GP40-GP47
#define CC_SAMPLES    4u
#define VREF_MV       3300u
#define ADC_FULL      4095u

static void set_link(void *ctx, bool on) {
    (void)ctx;
    pod_uart_link_enable(on);
}

static void set_switch(void *ctx, bool on) {
    (void)ctx;
    gpio_put(PIN_POD_EN, on);
}

static bool switch_fault(void *ctx) {
    (void)ctx;
    return !gpio_get(PIN_POD_FLT);
}

static uint16_t read_mv(uint pin) {
    adc_select_input(pin - ADC_FIRST_PIN);
    uint32_t sum = 0;
    for (unsigned i = 0; i < CC_SAMPLES; i++) {
        sum += adc_read();
    }
    return (uint16_t)(sum * VREF_MV / (ADC_FULL * CC_SAMPLES));
}

static void read_cc(void *ctx, uint16_t mv[2]) {
    (void)ctx;
    mv[0] = read_mv(PIN_CC1);
    mv[1] = read_mv(PIN_CC2);
}

static void delay(void *ctx, uint32_t us) {
    (void)ctx;
    bsp_delay_us(us);
}

static const pod_power_hw_t kHw = {
    .ctx = NULL,
    .set_link = set_link,
    .set_switch = set_switch,
    .switch_fault = switch_fault,
    .read_cc = read_cc,
    .delay_us = delay,
};

void pod_power_hw_init(void) {
    gpio_init(PIN_POD_EN);
    gpio_put(PIN_POD_EN, false);
    gpio_set_dir(PIN_POD_EN, GPIO_OUT);
    gpio_init(PIN_POD_FLT);
    gpio_pull_up(PIN_POD_FLT);
    adc_init();
    adc_gpio_init(PIN_CC1);
    adc_gpio_init(PIN_CC2);
}

const pod_power_hw_t *pod_power_hw(void) { return &kHw; }

bool pod_power_hw_switch_on(void) { return gpio_get_out_level(PIN_POD_EN); }
