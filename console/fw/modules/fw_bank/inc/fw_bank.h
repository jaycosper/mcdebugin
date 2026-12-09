// Console self-update on the STM32F42x's two flash banks (pod/docs/fw-update.md §5.1).
//
// The running bank always appears at 0x08000000 and the other one at 0x08100000: the system
// bootloader sets the bank swap (SYSCFG UFB_MODE) to the bank it boots (AN2606, figure 53), so one
// image linked at 0x08000000 runs from either bank. Boot selection: option bit BFB2 = 1 boots Bank
// 2 if its first word (stack pointer) points into SRAM, else Bank 1; BFB2 = 0 boots Bank 1.
//
// Install: erase the inactive bank's sectors for the image, program it, check its CRC from flash,
// write a trial record (RAM that survives a reset), point BFB2 at the new bank, reset.
// Boot (fw_bank_boot, early in main): a trial record means this is the new image's first boot:
// start the watchdog; the application calls fw_bank_confirm() once it runs properly. A second
// boot without a confirm (watchdog reset or a crash) switches BFB2 back to the old bank and
// resets; the old firmware then reports the rollback.
//
// The flash, option bytes, watchdog and reset are reached through fw_bank_hw_t (BSP on target,
// a model in the tests).
#ifndef FW_BANK_H
#define FW_BANK_H

#include <stdbool.h>
#include <stdint.h>

#define FW_BANK_SIZE       0x100000u  // 1 MB per bank
#define FW_BANK_SECTORS    12u        // 4 x 16 KB, 64 KB, 7 x 128 KB
#define FW_BANK_SRAM_START 0x20000000u
#define FW_BANK_SRAM_END   0x20030000u
#define FW_BANK_FLASH_BASE 0x08000000u

typedef struct {
    void *ctx;
    uint8_t (*active_bank)(void *ctx);  // physical bank running at 0x08000000: 1 or 2
    bool (*erase_sector)(void *ctx, uint8_t bank, uint8_t sector);  // physical bank, 0-11
    // Program n bytes (a multiple of 4) at offset into the inactive bank (0x08100000 + offset).
    bool (*program)(void *ctx, uint32_t offset, const void *data, uint32_t n);
    const uint8_t *(*inactive)(void *ctx);           // the inactive bank, readable (0x08100000)
    bool (*set_boot_bank)(void *ctx, uint8_t bank);  // BFB2 = (bank == 2)
    void (*reset)(void *ctx);                        // does not return on target
    void (*watchdog_start)(void *ctx);
} fw_bank_hw_t;

typedef struct {
    uint32_t length;
    uint32_t crc;  // CRC-32/MPEG-2 over the bytes (pod_fw_crc)
    uint32_t version;
    uint32_t git_id;
    void *ctx;
    bool (*read)(void *ctx, uint32_t offset, void *buf, uint32_t n);
} fw_bank_image_t;

#define FW_BANK_TRIAL_MAGIC 0x4D434454u  // "TDCM"

enum fw_bank_trial_state {
    FW_BANK_ST_NONE = 0,
    FW_BANK_ST_TRIAL,
    FW_BANK_ST_ROLLED_BACK,
    FW_BANK_ST_NOT_STARTED
};

// Kept in RAM that is not cleared at reset (on target: CCM RAM); valid only with the magic.
typedef struct {
    uint32_t magic;
    uint32_t state;  // enum fw_bank_trial_state
    uint32_t boots;  // boots of the new image so far
    uint32_t from_bank, to_bank;
    uint32_t version, git_id;  // the new image's
    uint32_t check;            // ~(magic ^ state ^ boots ^ from ^ to)
} fw_bank_trial_t;

typedef enum {
    FW_BANK_OK = 0,
    FW_BANK_ERR_SIZE,   // empty or larger than a bank
    FW_BANK_ERR_IMAGE,  // not a console image (vector table)
    FW_BANK_ERR_READ,   // the package could not be read
    FW_BANK_ERR_ERASE,
    FW_BANK_ERR_PROGRAM,
    FW_BANK_ERR_VERIFY,  // CRC from flash differs
    FW_BANK_ERR_OPTION,  // BFB2 could not be written
} fw_bank_result_t;

typedef void (*fw_bank_progress_fn)(void *ctx, const char *step, uint32_t done, uint32_t total);

// Install img into the inactive bank and reset into it (returns only on error, or on host).
fw_bank_result_t fw_bank_install(const fw_bank_hw_t *hw, fw_bank_trial_t *trial,
                                 const fw_bank_image_t *img, fw_bank_progress_fn progress,
                                 void *progress_ctx);

typedef enum {
    FW_BANK_BOOT_NORMAL,       // no update pending
    FW_BANK_BOOT_TRIAL,        // first boot of a new image: watchdog on, confirm when healthy
    FW_BANK_BOOT_ROLLED_BACK,  // the new image failed; this is the old one again
    FW_BANK_BOOT_NOT_STARTED,  // the bootloader did not start the new image (not valid)
} fw_bank_boot_t;

// Early in main. Does not return when it rolls back (reset).
fw_bank_boot_t fw_bank_boot(const fw_bank_hw_t *hw, fw_bank_trial_t *trial);

// The new image runs properly: keep it.
void fw_bank_confirm(fw_bank_trial_t *trial);

// Offset and size of sector s (0-11) within a bank.
uint32_t fw_bank_sector_offset(uint8_t s);
uint32_t fw_bank_sector_size(uint8_t s);

const char *fw_bank_result_str(fw_bank_result_t r);

#endif  // FW_BANK_H
