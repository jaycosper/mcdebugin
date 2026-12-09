#include <stdlib.h>
#include <string.h>

#include "fw_bank.h"
#include "mcd_test.h"
#include "pod_link.h"

// Model: two physical banks, BFB2, the bank swap, and the bootloader's choice (AN2606 fig. 53).
static uint8_t bank[3][FW_BANK_SIZE];  // [1], [2]
static uint8_t active;
static bool bfb2;
static unsigned resets, wd_starts, erases;
static bool fail_erase, fail_program, fail_option, corrupt_program;
static fw_bank_trial_t trial;  // survives the model's resets, like .noinit RAM

static bool valid(uint8_t b) {
    uint32_t sp;
    memcpy(&sp, bank[b], 4);
    return sp >= FW_BANK_SRAM_START && sp <= FW_BANK_SRAM_END;
}

static uint8_t hw_active(void *c) {
    (void)c;
    return active;
}
static bool hw_erase(void *c, uint8_t b, uint8_t s) {
    (void)c;
    if (fail_erase || b == active) return false;  // erasing the running bank would be fatal
    memset(bank[b] + fw_bank_sector_offset(s), 0xFF, fw_bank_sector_size(s));
    erases++;
    return true;
}
static bool hw_program(void *c, uint32_t off, const void *d, uint32_t n) {
    (void)c;
    if (fail_program || (n & 3u) || off + n > FW_BANK_SIZE) return false;
    uint8_t *dst = bank[active == 1 ? 2 : 1] + off;
    const uint8_t *src = d;
    for (uint32_t i = 0; i < n; i++) dst[i] &= src[i];
    if (corrupt_program && off > 1000u) {
        dst[0] ^= 0x10u;
        corrupt_program = false;
    }
    return true;
}
static const uint8_t *hw_inactive(void *c) {
    (void)c;
    return bank[active == 1 ? 2 : 1];
}
static bool hw_boot_bank(void *c, uint8_t b) {
    (void)c;
    if (fail_option) return false;
    bfb2 = b == 2;
    return true;
}
static void hw_reset(void *c) {
    (void)c;
    resets++;
    // bootloader: BFB2 -> Bank 2 if valid, else Bank 1; BFB2 = 0 -> Bank 1
    active = (bfb2 && valid(2)) ? 2 : 1;
}
static void hw_wd(void *c) {
    (void)c;
    wd_starts++;
}

static const fw_bank_hw_t hw = {NULL,        hw_active,    hw_erase, hw_program,
                                hw_inactive, hw_boot_bank, hw_reset, hw_wd};

#define IMG_LEN 200003u
static uint8_t img_bytes[IMG_LEN];
static bool img_read(void *c, uint32_t off, void *buf, uint32_t n) {
    (void)c;
    memcpy(buf, img_bytes + off, n);
    return true;
}
static fw_bank_image_t img;

static void setup(void) {
    memset(bank, 0xFF, sizeof bank);
    memset(&trial, 0, sizeof trial);
    // old firmware in bank 1, running
    uint32_t vec[2] = {0x20030000u, 0x08000199u};
    memcpy(bank[1], vec, 8);
    memset(bank[1] + 8, 0x42, 50000);
    active = 1;
    bfb2 = false;
    resets = wd_starts = erases = 0;
    fail_erase = fail_program = fail_option = corrupt_program = false;
    for (uint32_t i = 0; i < IMG_LEN; i++) img_bytes[i] = (uint8_t)(i * 7u + 3u);
    uint32_t nvec[2] = {0x2002FF00u, 0x08000201u};
    memcpy(img_bytes, nvec, 8);
    img = (fw_bank_image_t){IMG_LEN,   pod_fw_crc(POD_CRC_INIT, img_bytes, IMG_LEN),
                            0x000200u, 0x1234567Fu,
                            NULL,      img_read};
}

static void test_install_and_confirm(void) {
    setup();
    TEST_ASSERT_EQ_INT(FW_BANK_OK, fw_bank_install(&hw, &trial, &img, NULL, NULL));
    TEST_ASSERT_EQ_U32(1, resets);
    TEST_ASSERT_EQ_U32(2, active);  // the bootloader took bank 2
    TEST_ASSERT(bfb2);
    TEST_ASSERT_EQ_MEM(img_bytes, bank[2], IMG_LEN);
    TEST_ASSERT_EQ_U32(6, erases);  // 200003 bytes: 4 x 16 KB + 64 KB + 128 KB
    TEST_ASSERT_EQ_INT(FW_BANK_BOOT_TRIAL, fw_bank_boot(&hw, &trial));
    TEST_ASSERT_EQ_U32(1, wd_starts);
    fw_bank_confirm(&trial);
    hw_reset(NULL);  // later resets: stays on bank 2, nothing pending
    TEST_ASSERT_EQ_U32(2, active);
    TEST_ASSERT_EQ_INT(FW_BANK_BOOT_NORMAL, fw_bank_boot(&hw, &trial));

    // and the next update goes back into bank 1 (BFB2 = 0)
    img_bytes[100] ^= 0xFFu;
    img.crc = pod_fw_crc(POD_CRC_INIT, img_bytes, IMG_LEN);
    TEST_ASSERT_EQ_INT(FW_BANK_OK, fw_bank_install(&hw, &trial, &img, NULL, NULL));
    TEST_ASSERT(!bfb2);
    TEST_ASSERT_EQ_U32(1, active);
    TEST_ASSERT_EQ_MEM(img_bytes, bank[1], IMG_LEN);
    TEST_ASSERT_EQ_INT(FW_BANK_BOOT_TRIAL, fw_bank_boot(&hw, &trial));
}

static void test_rollback(void) {
    setup();
    TEST_ASSERT_EQ_INT(FW_BANK_OK, fw_bank_install(&hw, &trial, &img, NULL, NULL));
    TEST_ASSERT_EQ_INT(FW_BANK_BOOT_TRIAL, fw_bank_boot(&hw, &trial));
    hw_reset(NULL);  // watchdog: the new image hung before confirming
    TEST_ASSERT_EQ_INT(FW_BANK_BOOT_ROLLED_BACK, fw_bank_boot(&hw, &trial));
    TEST_ASSERT_EQ_U32(1, active);  // old firmware again
    TEST_ASSERT(!bfb2);
    TEST_ASSERT_EQ_INT(FW_BANK_BOOT_ROLLED_BACK, fw_bank_boot(&hw, &trial));  // it reports it
    TEST_ASSERT_EQ_INT(FW_BANK_BOOT_NORMAL, fw_bank_boot(&hw, &trial));       // once
}

static void test_errors(void) {
    setup();
    memset(img_bytes, 0, 4);  // stack pointer outside SRAM
    TEST_ASSERT_EQ_INT(FW_BANK_ERR_IMAGE, fw_bank_install(&hw, &trial, &img, NULL, NULL));
    setup();
    img.length = FW_BANK_SIZE + 4u;
    TEST_ASSERT_EQ_INT(FW_BANK_ERR_SIZE, fw_bank_install(&hw, &trial, &img, NULL, NULL));
    setup();
    corrupt_program = true;
    TEST_ASSERT_EQ_INT(FW_BANK_ERR_VERIFY, fw_bank_install(&hw, &trial, &img, NULL, NULL));
    TEST_ASSERT_EQ_U32(0, resets);
    TEST_ASSERT(!bfb2);
    setup();
    fail_erase = true;
    TEST_ASSERT_EQ_INT(FW_BANK_ERR_ERASE, fw_bank_install(&hw, &trial, &img, NULL, NULL));
    setup();
    fail_option = true;
    TEST_ASSERT_EQ_INT(FW_BANK_ERR_OPTION, fw_bank_install(&hw, &trial, &img, NULL, NULL));
    TEST_ASSERT_EQ_INT(FW_BANK_BOOT_NORMAL, fw_bank_boot(&hw, &trial));
}

static void test_cut_short_image_never_boots(void) {
    // Power lost during programming: the vector table head is written last, so the new bank
    // is not valid and BFB2 still points at the old one.
    setup();
    fail_program = true;
    TEST_ASSERT_EQ_INT(FW_BANK_ERR_PROGRAM, fw_bank_install(&hw, &trial, &img, NULL, NULL));
    TEST_ASSERT(!valid(2));
    bfb2 = true;  // even with BFB2 set, the bootloader falls back to bank 1
    hw_reset(NULL);
    TEST_ASSERT_EQ_U32(1, active);
}

static void test_not_started(void) {
    setup();
    TEST_ASSERT_EQ_INT(FW_BANK_OK, fw_bank_install(&hw, &trial, &img, NULL, NULL));
    memset(bank[2], 0xFF, 16);  // as if bank 2 were invalid after all
    hw_reset(NULL);
    TEST_ASSERT_EQ_U32(1, active);
    TEST_ASSERT_EQ_INT(FW_BANK_BOOT_NOT_STARTED, fw_bank_boot(&hw, &trial));
    TEST_ASSERT(!bfb2);
    TEST_ASSERT_EQ_INT(FW_BANK_BOOT_NORMAL, fw_bank_boot(&hw, &trial));  // reported once
}

static void test_garbage_ram(void) {
    setup();
    memset(&trial, 0x5A, sizeof trial);  // power-up RAM content
    TEST_ASSERT_EQ_INT(FW_BANK_BOOT_NORMAL, fw_bank_boot(&hw, &trial));
    TEST_ASSERT_EQ_U32(0, wd_starts);
}

int main(void) {
    RUN_TEST(test_install_and_confirm);
    RUN_TEST(test_rollback);
    RUN_TEST(test_errors);
    RUN_TEST(test_cut_short_image_never_boots);
    RUN_TEST(test_not_started);
    RUN_TEST(test_garbage_ram);
    return TEST_REPORT();
}
