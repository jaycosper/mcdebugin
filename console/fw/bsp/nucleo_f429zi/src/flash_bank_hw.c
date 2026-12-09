// Register-level flash driver for fw_bank (RM0090 §3: dual-bank flash, sector erase, x32
// programming, option bytes; §21 IWDG).
//
// The running bank is the one at 0x08000000; SYSCFG UFB_MODE says which physical bank that is.
// Erase uses physical sector numbers (bank 2: SNB 16-27); programming and reading go through the
// address 0x08100000, which always shows the other bank. The bank swap remaps addresses, not
// erase sector numbers (ST community reports; RM0090 does not say it outright): check on the
// first board run that erasing the inactive bank leaves the running one intact. With two banks the
// code keeps running from the active bank while the other is erased or programmed
// (read-while-write).
#include "flash_bank_hw.h"

#include <stddef.h>

#include "stm32f4xx.h"

#define INACTIVE_BASE 0x08100000u
#define FLASH_KEY1    0x45670123u
#define FLASH_KEY2    0xCDEF89ABu
#define OPT_KEY1      0x08192A3Bu
#define OPT_KEY2      0x4C5D6E7Fu
#define SR_ERRORS                                                                           \
    (FLASH_SR_SOP | FLASH_SR_WRPERR | FLASH_SR_PGAERR | FLASH_SR_PGPERR | FLASH_SR_PGSERR | \
     FLASH_SR_RDERR)

// CCM RAM: not cleared by the startup code, and the system bootloader (which runs before the
// application when BFB2 = 1) only uses SRAM 0x20000000-0x20002FFF (AN2606).
static fw_bank_trial_t trial __attribute__((section(".ccmram")));

static void wait_idle(void) {
    while (FLASH->SR & FLASH_SR_BSY) {
    }
}

static void unlock(void) {
    if (FLASH->CR & FLASH_CR_LOCK) {
        FLASH->KEYR = FLASH_KEY1;
        FLASH->KEYR = FLASH_KEY2;
    }
    wait_idle();
    FLASH->SR = SR_ERRORS | FLASH_SR_EOP;  // write 1 to clear
}

static bool finish(void) {
    wait_idle();
    bool ok = (FLASH->SR & SR_ERRORS) == 0u;
    FLASH->CR = FLASH_CR_LOCK;
    // The data cache may hold the old content of the programmed area: flush it.
    FLASH->ACR &= ~FLASH_ACR_DCEN;
    FLASH->ACR |= FLASH_ACR_DCRST;
    FLASH->ACR &= ~FLASH_ACR_DCRST;
    FLASH->ACR |= FLASH_ACR_DCEN;
    return ok;
}

static uint8_t hw_active(void *ctx) {
    (void)ctx;
    RCC->APB2ENR |= RCC_APB2ENR_SYSCFGEN;
    (void)RCC->APB2ENR;
    return (SYSCFG->MEMRMP & SYSCFG_MEMRMP_UFB_MODE) ? 2u : 1u;
}

static bool hw_erase(void *ctx, uint8_t bank, uint8_t sector) {
    if (sector >= FW_BANK_SECTORS || bank == hw_active(ctx)) return false;  // never the running one
    uint32_t snb = (bank == 2u ? 16u : 0u) + sector;
    unlock();
    FLASH->CR = FLASH_CR_PSIZE_1 | FLASH_CR_SER | (snb << FLASH_CR_SNB_Pos);
    FLASH->CR |= FLASH_CR_STRT;
    return finish();
}

static bool hw_program(void *ctx, uint32_t offset, const void *data, uint32_t n) {
    (void)ctx;
    if ((offset & 3u) || (n & 3u) || offset > FW_BANK_SIZE || n > FW_BANK_SIZE - offset)
        return false;
    const uint8_t *src = data;
    volatile uint32_t *dst = (volatile uint32_t *)(INACTIVE_BASE + offset);
    unlock();
    FLASH->CR = FLASH_CR_PSIZE_1 | FLASH_CR_PG;
    for (uint32_t i = 0; i < n; i += 4u) {
        uint32_t w = (uint32_t)src[i] | ((uint32_t)src[i + 1] << 8) | ((uint32_t)src[i + 2] << 16) |
                     ((uint32_t)src[i + 3] << 24);
        *dst++ = w;
        wait_idle();
        if (FLASH->SR & SR_ERRORS) break;
    }
    return finish();
}

static const uint8_t *hw_inactive(void *ctx) {
    (void)ctx;
    return (const uint8_t *)INACTIVE_BASE;
}

static bool hw_boot_bank(void *ctx, uint8_t bank) {
    (void)ctx;
    wait_idle();
    if (FLASH->OPTCR & FLASH_OPTCR_OPTLOCK) {
        FLASH->OPTKEYR = OPT_KEY1;
        FLASH->OPTKEYR = OPT_KEY2;
    }
    uint32_t v = FLASH->OPTCR;
    v = bank == 2u ? (v | FLASH_OPTCR_BFB2) : (v & ~FLASH_OPTCR_BFB2);
    FLASH->OPTCR = v;
    FLASH->OPTCR = v | FLASH_OPTCR_OPTSTRT;
    wait_idle();
    bool ok =
        (FLASH->SR & SR_ERRORS) == 0u && ((FLASH->OPTCR & FLASH_OPTCR_BFB2) != 0u) == (bank == 2u);
    FLASH->OPTCR |= FLASH_OPTCR_OPTLOCK;
    return ok;
}

static void hw_reset(void *ctx) {
    (void)ctx;
    NVIC_SystemReset();
}

static void hw_watchdog(void *ctx) {
    (void)ctx;
    // LSI ~32 kHz / 256 = 125 Hz, reload 4095: ~33 s. Long operations (the pod update) kick it
    // from their progress and delay callbacks.
    IWDG->KR = 0xCCCCu;
    IWDG->KR = 0x5555u;
    IWDG->PR = 6u;
    IWDG->RLR = 0xFFFu;
    while (IWDG->SR != 0u) {
    }
    IWDG->KR = 0xAAAAu;
}

void flash_bank_watchdog_kick(void) { IWDG->KR = 0xAAAAu; }

static const fw_bank_hw_t hw = {NULL,        hw_active,    hw_erase, hw_program,
                                hw_inactive, hw_boot_bank, hw_reset, hw_watchdog};

const fw_bank_hw_t *flash_bank_hw(void) { return &hw; }
fw_bank_trial_t *flash_bank_trial(void) { return &trial; }
