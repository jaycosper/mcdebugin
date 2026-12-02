#include <stddef.h>

#include "bsp.h"
#include "console.h"
#include "gpio.h"
#include "stm32f4xx.h"

static bool clock_from_hse;

// Busy-wait for (reg & mask) == want; false on time-out. Runs before any timer exists.
static bool wait_bits(volatile uint32_t *reg, uint32_t mask, uint32_t want, uint32_t spins) {
    while (spins--) {
        if ((*reg & mask) == want) {
            return true;
        }
    }
    return false;
}

// 180 MHz from the PLL (RM0090 §6.3, §5.1.4 over-drive sequence).
//   HSE 8 MHz / M 4  -> 2 MHz, or HSI 16 MHz / M 8 -> 2 MHz
//   * N 180 = 360 MHz VCO, / P 2 = 180 MHz SYSCLK, / Q 8 = 45 MHz (48 MHz domain unused)
static void clock_init(void) {
    RCC->APB1ENR |= RCC_APB1ENR_PWREN;
    (void)RCC->APB1ENR;
    PWR->CR |= PWR_CR_VOS;  // voltage scale 1

    // Nucleo-144: 8 MHz MCO from the ST-LINK on PH0 (HSE bypass), if the solder bridges allow
    RCC->CR |= RCC_CR_HSEBYP | RCC_CR_HSEON;
    clock_from_hse = wait_bits(&RCC->CR, RCC_CR_HSERDY, RCC_CR_HSERDY, 500000u);
    uint32_t src;
    uint32_t pllm;
    if (clock_from_hse) {
        src = RCC_PLLCFGR_PLLSRC_HSE;
        pllm = 4u;
    } else {
        RCC->CR &= ~(RCC_CR_HSEON | RCC_CR_HSEBYP);
        src = RCC_PLLCFGR_PLLSRC_HSI;
        pllm = 8u;
    }
    RCC->PLLCFGR = src | (pllm << RCC_PLLCFGR_PLLM_Pos) | (180u << RCC_PLLCFGR_PLLN_Pos) |
                   (0u << RCC_PLLCFGR_PLLP_Pos) /* P = 2 */ | (8u << RCC_PLLCFGR_PLLQ_Pos);
    RCC->CR |= RCC_CR_PLLON;
    wait_bits(&RCC->CR, RCC_CR_PLLRDY, RCC_CR_PLLRDY, 1000000u);

    // over-drive, needed above 168 MHz
    PWR->CR |= PWR_CR_ODEN;
    wait_bits(&PWR->CSR, PWR_CSR_ODRDY, PWR_CSR_ODRDY, 1000000u);
    PWR->CR |= PWR_CR_ODSWEN;
    wait_bits(&PWR->CSR, PWR_CSR_ODSWRDY, PWR_CSR_ODSWRDY, 1000000u);

    FLASH->ACR = FLASH_ACR_LATENCY_5WS | FLASH_ACR_PRFTEN | FLASH_ACR_ICEN | FLASH_ACR_DCEN;
    wait_bits(&FLASH->ACR, FLASH_ACR_LATENCY, FLASH_ACR_LATENCY_5WS, 1000u);

    RCC->CFGR = (RCC->CFGR & ~(RCC_CFGR_HPRE | RCC_CFGR_PPRE1 | RCC_CFGR_PPRE2)) |
                RCC_CFGR_HPRE_DIV1 | RCC_CFGR_PPRE1_DIV4 | RCC_CFGR_PPRE2_DIV2;
    RCC->CFGR = (RCC->CFGR & ~RCC_CFGR_SW) | RCC_CFGR_SW_PLL;
    wait_bits(&RCC->CFGR, RCC_CFGR_SWS, RCC_CFGR_SWS_PLL, 1000000u);

    SystemCoreClock = BSP_SYSCLK_HZ;
}

// TIM2 (APB1 timer clock = 2 * PCLK1 = 90 MHz) as a 32-bit 1 MHz counter; DWT cycle counter.
static void timebase_init(void) {
    RCC->APB1ENR |= RCC_APB1ENR_TIM2EN;
    (void)RCC->APB1ENR;
    TIM2->PSC = (2u * BSP_PCLK1_HZ / 1000000u) - 1u;
    TIM2->ARR = 0xFFFFFFFFu;
    TIM2->EGR = TIM_EGR_UG;  // load the prescaler
    TIM2->CR1 = TIM_CR1_CEN;

    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

static GPIO_TypeDef *const kLedPort[] = {GPIOB, GPIOB, GPIOB};
static const uint8_t kLedPin[] = {0, 7, 14};

static void gpio_init(void) {
    RCC->AHB1ENR |= RCC_AHB1ENR_GPIOBEN | RCC_AHB1ENR_GPIOCEN;
    (void)RCC->AHB1ENR;
    for (size_t i = 0; i < sizeof kLedPin; i++) {
        kLedPort[i]->BSRR = 1u << (kLedPin[i] + 16u);
        gpio_config(kLedPort[i], kLedPin[i], GPIO_MODE_OUT, 0, GPIO_PULL_NONE, GPIO_SPEED_LOW);
    }
    gpio_config(GPIOC, 13, GPIO_MODE_IN, 0, GPIO_PULL_NONE,
                GPIO_SPEED_LOW);  // B1, external pull-down
}

void bsp_init(void) {
    clock_init();
    timebase_init();
    gpio_init();
    console_init();
}

bool bsp_clock_from_hse(void) { return clock_from_hse; }

uint32_t bsp_now_us(void) { return TIM2->CNT; }

void bsp_delay_us(uint32_t us) {
    uint32_t start = bsp_now_us();
    while ((uint32_t)(bsp_now_us() - start) < us) {
    }
}

uint32_t bsp_cycles(void) { return DWT->CYCCNT; }

void bsp_led_set(bsp_led_t led, bool on) {
    kLedPort[led]->BSRR = on ? (1u << kLedPin[led]) : (1u << (kLedPin[led] + 16u));
}

void bsp_led_toggle(bsp_led_t led) { kLedPort[led]->ODR ^= 1u << kLedPin[led]; }

bool bsp_button_pressed(void) { return (GPIOC->IDR & (1u << 13)) != 0; }
