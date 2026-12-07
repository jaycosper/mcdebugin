#include "pod_power_hw.h"

#include "bsp.h"
#include "gpio.h"
#include "pod_uart.h"
#include "stm32f4xx.h"

#define EN_PORT  GPIOE
#define EN_PIN   13u
#define FLT_PORT GPIOE
#define FLT_PIN  11u

#define CC1_CHANNEL 3u   // PA3
#define CC2_CHANNEL 10u  // PC0
#define CC_SAMPLES  4u
#define VDDA_MV     3300u  // Nucleo: VDDA = 3.3 V
#define ADC_FULL    4095u

static void set_link(void *ctx, bool on) {
    (void)ctx;
    pod_uart_link_enable(on);
}

static void set_switch(void *ctx, bool on) {
    (void)ctx;
    EN_PORT->BSRR = on ? (1u << EN_PIN) : (1u << (EN_PIN + 16u));
}

static bool switch_fault(void *ctx) {
    (void)ctx;
    return (FLT_PORT->IDR & (1u << FLT_PIN)) == 0u;
}

static uint32_t adc_read(uint32_t channel) {
    ADC1->SQR3 = channel;
    ADC1->SR = 0;
    ADC1->CR2 |= ADC_CR2_SWSTART;
    while ((ADC1->SR & ADC_SR_EOC) == 0u) {
    }
    return ADC1->DR & 0xFFFu;
}

static uint16_t read_mv(uint32_t channel) {
    uint32_t sum = 0;
    for (unsigned i = 0; i < CC_SAMPLES; i++) {
        sum += adc_read(channel);
    }
    return (uint16_t)(sum * VDDA_MV / (ADC_FULL * CC_SAMPLES));
}

static void read_cc(void *ctx, uint16_t mv[2]) {
    (void)ctx;
    mv[0] = read_mv(CC1_CHANNEL);
    mv[1] = read_mv(CC2_CHANNEL);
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
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOAEN | RCC_AHB1ENR_GPIOCEN | RCC_AHB1ENR_GPIOEEN;
    RCC->APB2ENR |= RCC_APB2ENR_ADC1EN;
    (void)RCC->APB2ENR;

    EN_PORT->BSRR = 1u << (EN_PIN + 16u);  // off before it becomes an output
    gpio_config(EN_PORT, EN_PIN, GPIO_MODE_OUT, 0, GPIO_PULL_NONE, GPIO_SPEED_LOW);
    gpio_config(FLT_PORT, FLT_PIN, GPIO_MODE_IN, 0, GPIO_PULL_UP, GPIO_SPEED_LOW);
    gpio_config(GPIOA, 3, GPIO_MODE_ANALOG, 0, GPIO_PULL_NONE, GPIO_SPEED_LOW);
    gpio_config(GPIOC, 0, GPIO_MODE_ANALOG, 0, GPIO_PULL_NONE, GPIO_SPEED_LOW);

    // ADCCLK = PCLK2 / 4 = 22.5 MHz (max 36); 480-cycle sampling (21 us) for the 56 kΩ source
    ADC->CCR = (ADC->CCR & ~ADC_CCR_ADCPRE) | ADC_CCR_ADCPRE_0;
    ADC1->CR1 = 0;  // 12 bit
    ADC1->CR2 = 0;
    ADC1->SMPR2 = (ADC1->SMPR2 & ~(7u << (3u * CC1_CHANNEL))) | (7u << (3u * CC1_CHANNEL));
    ADC1->SMPR1 =
        (ADC1->SMPR1 & ~(7u << (3u * (CC2_CHANNEL - 10u)))) | (7u << (3u * (CC2_CHANNEL - 10u)));
    ADC1->SQR1 = 0;  // one conversion
    ADC1->CR2 = ADC_CR2_ADON;
    bsp_delay_us(10);  // tSTAB
}

const pod_power_hw_t *pod_power_hw(void) { return &kHw; }

bool pod_power_hw_switch_on(void) { return (EN_PORT->ODR & (1u << EN_PIN)) != 0u; }
