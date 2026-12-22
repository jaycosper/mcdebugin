// fw_bank hardware for the RP2350 bench port: console self-update is not implemented yet (the
// RP2350 boot ROM's A/B partitions will take the STM32 dual-bank's place). Erase/program refuse,
// so "update" can still update the pod but reports a console image as an error. The watchdog
// and reset are real.
#ifndef FLASH_BANK_HW_H
#define FLASH_BANK_HW_H

#include "fw_bank.h"

// Hardware ops and the trial record (uninitialised RAM, kept across resets).
const fw_bank_hw_t *flash_bank_hw(void);
fw_bank_trial_t *flash_bank_trial(void);

// Reload the watchdog. No effect until fw_bank starts it.
void flash_bank_watchdog_kick(void);

#endif  // FLASH_BANK_HW_H
