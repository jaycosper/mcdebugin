// STM32F429 dual-bank flash, BFB2 option bit, independent watchdog and reset for fw_bank
// (modules/fw_bank, pod/docs/fw-update.md §5.1).
#ifndef FLASH_BANK_HW_H
#define FLASH_BANK_HW_H

#include "fw_bank.h"

// Hardware ops and the trial record (CCM RAM, kept across resets).
const fw_bank_hw_t *flash_bank_hw(void);
fw_bank_trial_t *flash_bank_trial(void);

// Reload the independent watchdog. No effect until fw_bank starts it (first boot of a new image);
// once started it runs until the next reset, so the main loop calls this every pass.
void flash_bank_watchdog_kick(void);

#endif  // FLASH_BANK_HW_H
