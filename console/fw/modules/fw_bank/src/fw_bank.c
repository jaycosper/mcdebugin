#include "fw_bank.h"

#include <stddef.h>
#include <string.h>

#include "pod_link.h"

#define CHUNK 256u

uint32_t fw_bank_sector_offset(uint8_t s) {
    if (s < 4u) return (uint32_t)s * 0x4000u;
    if (s == 4u) return 0x10000u;
    return 0x20000u * (uint32_t)(s - 4u);
}

uint32_t fw_bank_sector_size(uint8_t s) {
    if (s < 4u) return 0x4000u;
    if (s == 4u) return 0x10000u;
    return 0x20000u;
}

static uint32_t check_of(const fw_bank_trial_t *t) {
    return ~(t->magic ^ t->state ^ t->boots ^ t->from_bank ^ t->to_bank);
}

static void trial_set(fw_bank_trial_t *t, uint32_t state) {
    t->magic = FW_BANK_TRIAL_MAGIC;
    t->state = state;
    t->check = check_of(t);
}

static bool trial_valid(const fw_bank_trial_t *t) {
    return t->magic == FW_BANK_TRIAL_MAGIC && t->check == check_of(t) &&
           (t->from_bank == 1u || t->from_bank == 2u) && (t->to_bank == 1u || t->to_bank == 2u);
}

static void trial_clear(fw_bank_trial_t *t) { memset(t, 0, sizeof *t); }

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

fw_bank_result_t fw_bank_install(const fw_bank_hw_t *hw, fw_bank_trial_t *trial,
                                 const fw_bank_image_t *img, fw_bank_progress_fn progress,
                                 void *pctx) {
    if (img->length < 8u || img->length > FW_BANK_SIZE) return FW_BANK_ERR_SIZE;
    uint8_t vec[8];
    if (!img->read(img->ctx, 0, vec, sizeof vec)) return FW_BANK_ERR_READ;
    uint32_t sp = le32(vec), rv = le32(vec + 4);
    if (sp < FW_BANK_SRAM_START || sp > FW_BANK_SRAM_END || (rv & 1u) == 0u ||
        rv < FW_BANK_FLASH_BASE || rv >= FW_BANK_FLASH_BASE + img->length) {
        return FW_BANK_ERR_IMAGE;
    }

    uint8_t from = hw->active_bank(hw->ctx);
    uint8_t to = from == 1u ? 2u : 1u;
    if (trial_valid(trial)) trial_clear(trial);

    // Erase the sectors the image needs (sector 0 first: the bank stops being bootable at once).
    for (uint8_t s = 0; s < FW_BANK_SECTORS && fw_bank_sector_offset(s) < img->length; s++) {
        if (progress) progress(pctx, "erase", fw_bank_sector_offset(s), img->length);
        if (!hw->erase_sector(hw->ctx, to, s)) return FW_BANK_ERR_ERASE;
    }
    // Program; the first 8 bytes (vector table head) last, so a cut-short image is never valid.
    uint8_t buf[CHUNK];
    for (uint32_t off = 0; off < img->length; off += CHUNK) {
        uint32_t n = img->length - off < CHUNK ? img->length - off : CHUNK;
        memset(buf, 0xFF, sizeof buf);
        if (!img->read(img->ctx, off, buf, n)) return FW_BANK_ERR_READ;
        uint32_t skip = off == 0u ? 8u : 0u;
        uint32_t m = (n + 3u) & ~3u;
        if ((off & 0x3FFFu) == 0u && progress) progress(pctx, "write", off, img->length);
        if (!hw->program(hw->ctx, off + skip, buf + skip, m - skip)) return FW_BANK_ERR_PROGRAM;
    }
    if (!hw->program(hw->ctx, 0, vec, 8)) return FW_BANK_ERR_PROGRAM;
    if (progress) progress(pctx, "verify", img->length, img->length);
    if (pod_fw_crc(POD_CRC_INIT, hw->inactive(hw->ctx), img->length) != img->crc)
        return FW_BANK_ERR_VERIFY;

    trial->boots = 0;
    trial->from_bank = from;
    trial->to_bank = to;
    trial->version = img->version;
    trial->git_id = img->git_id;
    trial_set(trial, FW_BANK_ST_TRIAL);
    if (!hw->set_boot_bank(hw->ctx, to)) {
        trial_clear(trial);
        return FW_BANK_ERR_OPTION;
    }
    hw->reset(hw->ctx);
    return FW_BANK_OK;
}

fw_bank_boot_t fw_bank_boot(const fw_bank_hw_t *hw, fw_bank_trial_t *trial) {
    if (!trial_valid(trial)) {
        trial_clear(trial);
        return FW_BANK_BOOT_NORMAL;
    }
    uint8_t active = hw->active_bank(hw->ctx);
    switch (trial->state) {
        case FW_BANK_ST_TRIAL:
            if (active != trial->to_bank) {
                // The bootloader did not take the new bank: point BFB2 back at this one.
                hw->set_boot_bank(hw->ctx, active);
                trial_set(trial, FW_BANK_ST_NOT_STARTED);
                break;
            }
            trial->boots++;
            trial_set(trial, FW_BANK_ST_TRIAL);
            if (trial->boots > 1u) {
                // Booted again without a confirm: back to the old image.
                trial_set(trial, FW_BANK_ST_ROLLED_BACK);
                hw->set_boot_bank(hw->ctx, (uint8_t)trial->from_bank);
                hw->reset(hw->ctx);
                return FW_BANK_BOOT_ROLLED_BACK;  // host only
            }
            hw->watchdog_start(hw->ctx);
            return FW_BANK_BOOT_TRIAL;
        default: break;
    }
    fw_bank_boot_t r = trial->state == FW_BANK_ST_ROLLED_BACK   ? FW_BANK_BOOT_ROLLED_BACK
                       : trial->state == FW_BANK_ST_NOT_STARTED ? FW_BANK_BOOT_NOT_STARTED
                                                                : FW_BANK_BOOT_NORMAL;
    trial_clear(trial);
    return r;
}

void fw_bank_confirm(fw_bank_trial_t *trial) {
    if (trial_valid(trial) && trial->state == FW_BANK_ST_TRIAL) trial_clear(trial);
}

const char *fw_bank_result_str(fw_bank_result_t r) {
    switch (r) {
        case FW_BANK_OK: return "ok";
        case FW_BANK_ERR_SIZE: return "image size";
        case FW_BANK_ERR_IMAGE: return "not a console image";
        case FW_BANK_ERR_READ: return "read error";
        case FW_BANK_ERR_ERASE: return "flash erase failed";
        case FW_BANK_ERR_PROGRAM: return "flash program failed";
        case FW_BANK_ERR_VERIFY: return "verify failed (CRC)";
        case FW_BANK_ERR_OPTION: return "option bytes (BFB2) failed";
    }
    return "?";
}
