#include "flash_bank_hw.h"

#include "hardware/watchdog.h"
#include "pico/platform/sections.h"

#define WATCHDOG_MS 8000u  // the RP2350 maximum is ~16.7 s

static fw_bank_trial_t __uninitialized_ram(trial);
static bool watchdog_running;

static uint8_t active_bank(void *ctx) {
    (void)ctx;
    return 1u;
}

static bool refuse_erase(void *ctx, uint8_t bank, uint8_t sector) {
    (void)ctx;
    (void)bank;
    (void)sector;
    return false;  // console self-update: not on this board yet
}

static bool refuse_program(void *ctx, uint32_t offset, const void *data, uint32_t n) {
    (void)ctx;
    (void)offset;
    (void)data;
    (void)n;
    return false;
}

static const uint8_t *no_inactive(void *ctx) {
    (void)ctx;
    static const uint8_t kEmpty[4] = {0xFF, 0xFF, 0xFF, 0xFF};
    return kEmpty;
}

static bool refuse_boot_bank(void *ctx, uint8_t bank) {
    (void)ctx;
    (void)bank;
    return false;
}

static void reset(void *ctx) {
    (void)ctx;
    watchdog_reboot(0, 0, 1);
    for (;;) {
    }
}

static void watchdog_start(void *ctx) {
    (void)ctx;
    watchdog_enable(WATCHDOG_MS, true);
    watchdog_running = true;
}

static const fw_bank_hw_t kHw = {
    .ctx = NULL,
    .active_bank = active_bank,
    .erase_sector = refuse_erase,
    .program = refuse_program,
    .inactive = no_inactive,
    .set_boot_bank = refuse_boot_bank,
    .reset = reset,
    .watchdog_start = watchdog_start,
};

const fw_bank_hw_t *flash_bank_hw(void) { return &kHw; }

fw_bank_trial_t *flash_bank_trial(void) { return &trial; }

void flash_bank_watchdog_kick(void) {
    if (watchdog_running) {
        watchdog_update();
    }
}
