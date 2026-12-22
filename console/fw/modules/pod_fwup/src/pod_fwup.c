#include "pod_fwup.h"

#include <string.h>

#include "pod_link.h"

typedef struct {
    pod_cmd_t *cmd;
    const pod_fwup_image_t *img;
    const pod_fwup_ops_t *ops;
    pod_fwup_report_t *rep;
} run_t;

static uint32_t now_us(const run_t *r) {
    const pod_transport_t *t = r->cmd->client->transport;
    return t->now_us(t->ctx);
}

static void progress(const run_t *r, pod_fwup_phase_t ph, uint32_t done, uint32_t total) {
    r->rep->phase = ph;
    if (r->ops->progress) r->ops->progress(r->ops->ctx, ph, done, total);
}

// Wait until interval_us after start (nothing if that has passed).
static void wait_from(const run_t *r, uint32_t start, uint32_t interval_us) {
    uint32_t spent = now_us(r) - start;
    if (spent < interval_us) r->ops->delay_us(r->ops->ctx, interval_us - spent);
}

// One command with a time-out and a number of attempts; records the result in the report.
static pod_result_t cmd(const run_t *r, uint8_t code, const uint32_t *w, uint8_t n, int expect,
                        uint32_t timeout_us, uint8_t attempts) {
    pod_client_t *c = r->cmd->client;
    uint8_t saved = c->cfg.max_attempts;
    c->cfg.max_attempts = attempts;
    pod_result_t res = pod_cmd_raw(r->cmd, code, w, n, expect, timeout_us);
    c->cfg.max_attempts = saved;
    r->rep->link = res;
    r->rep->pod_err = r->cmd->err;
    r->rep->pod_detail = r->cmd->err_detail;
    return res;
}

uint32_t pod_fwup_status_version(uint32_t w0) {
    return POD_FWUP_VERSION((w0 >> 8) & 0xFFu, (w0 >> 16) & 0xFFu, (w0 >> 24) & 0xFFu);
}

// GET_STATUS, short time-out, one attempt. *image = POD_ST_IMAGE of w2.
static pod_result_t poll_status(const run_t *r, uint32_t *image) {
    pod_result_t res = cmd(r, POD_CMD_GET_STATUS, NULL, 0, 4, POD_FWUP_POLL_TIMEOUT_US, 1);
    if (res == POD_RES_OK) *image = POD_ST_IMAGE(r->cmd->rsp.payload[2]);
    return res;
}

// Step 2: FW_ENTER_UPDATER every 20 ms until the updater shows, for up to 3 s.
// Returns POD_FWUP_OK, POD_FWUP_NOT_UPDATABLE, or POD_FWUP_ERR_ENTER / _LINK.
static pod_fwup_result_t enter_window(const run_t *r) {
    uint32_t t0 = now_us(r);
    bool fixed_mode = false;
    for (;;) {
        uint32_t start = now_us(r);
        pod_result_t res =
            cmd(r, POD_CMD_FW_ENTER_UPDATER, NULL, 0, 0, POD_FWUP_ENTER_TIMEOUT_US, 1);
        if (res == POD_RES_POD_ERROR) {
            uint8_t e = r->cmd->err;
            // NOT_IMPL: a MAX 10 pod; UNKNOWN_CMD: pod firmware older than the FW_* commands
            if (e == POD_ERR_NOT_IMPL || e == POD_ERR_UNKNOWN_CMD) return POD_FWUP_NOT_UPDATABLE;
            if ((e == POD_ERR_WRONG_MODE || e == POD_ERR_BUSY) && !fixed_mode) {
                // RUN / STOP or a test running: back to TEST mode, then go on
                fixed_mode = true;
                if (e == POD_ERR_BUSY) cmd(r, POD_CMD_STOP_TEST, NULL, 0, -1, 0, 3);
                uint32_t m = POD_MODE_TEST;
                cmd(r, POD_CMD_SET_MODE, &m, 1, 1, 0, 3);
                continue;
            }
            if (e != POD_ERR_WRONG_MODE && e != POD_ERR_BUSY) return POD_FWUP_ERR_LINK;
        } else if (res == POD_RES_OK) {
            uint32_t image;
            if (poll_status(r, &image) == POD_RES_OK && image == POD_IMAGE_UPDATER &&
                POD_ST_MODE(r->cmd->rsp.payload[2]) == POD_MODE_UPDATE) {
                return POD_FWUP_OK;
            }
        }
        if (now_us(r) - t0 >= POD_FWUP_ENTER_LIMIT_US) return POD_FWUP_ERR_ENTER;
        wait_from(r, start, POD_FWUP_ENTER_EVERY_US);
    }
}

static pod_fwup_result_t enter_updater(const run_t *r) {
    progress(r, POD_FWUP_PH_ENTER, 0, 0);
    pod_fwup_result_t res = enter_window(r);
    if (res != POD_FWUP_ERR_ENTER || !r->ops->pod_power) return res;
    // Recovery (fw-update.md §5.3): power cycle; the updater's boot window is caught by the
    // FW_ENTER_UPDATER stream that starts right away.
    progress(r, POD_FWUP_PH_RECOVER, 0, 0);
    r->rep->recoveries++;
    r->ops->pod_power(r->ops->ctx, false);
    r->ops->delay_us(r->ops->ctx, POD_FWUP_POWER_OFF_US);
    r->ops->pod_power(r->ops->ctx, true);
    progress(r, POD_FWUP_PH_ENTER, 0, 0);
    return enter_window(r);
}

static pod_fwup_result_t erase(const run_t *r) {
    uint32_t end =
        POD_FW_SLOT_BASE + ((r->img->length + POD_FW_SECTOR - 1u) & ~(POD_FW_SECTOR - 1u));
    uint32_t total = end - POD_FW_SLOT_BASE;
    for (uint32_t a = POD_FW_SLOT_BASE; a < end;) {
        bool block = (a & (POD_FW_BLOCK - 1u)) == 0u && end - a >= POD_FW_BLOCK;
        const uint32_t w[2] = {a, block ? POD_FW_BLOCK : POD_FW_SECTOR};
        uint32_t t = block ? POD_FWUP_ERASE64_US : POD_FWUP_ERASE4_US;
        progress(r, POD_FWUP_PH_ERASE, a - POD_FW_SLOT_BASE, total);
        pod_result_t res = cmd(r, POD_CMD_FW_ERASE, w, 2, 0, t, 3);
        if (res == POD_RES_POD_ERROR && r->cmd->err == POD_ERR_FLASH &&
            r->cmd->err_detail == POD_FW_ERR_TIMEOUT) {
            res = cmd(r, POD_CMD_FW_ERASE, w, 2, 0, t, 3);  // retry once
        }
        if (res != POD_RES_OK) return POD_FWUP_ERR_ERASE;
        a += w[1];
    }
    progress(r, POD_FWUP_PH_ERASE, total, total);
    return POD_FWUP_OK;
}

static pod_fwup_result_t write(const run_t *r) {
    uint32_t len = r->img->length;
    for (uint32_t off = 0; off < len; off += POD_FWUP_CHUNK) {
        uint32_t n = len - off < POD_FWUP_CHUNK ? len - off : POD_FWUP_CHUNK;
        uint32_t w[2 + POD_FWUP_CHUNK / 4u];
        memset(w, 0xFF, sizeof w);
        if (!r->img->read(r->img->ctx, off, &w[2], n)) return POD_FWUP_ERR_READ;
        bool blank = true;
        const uint8_t *b = (const uint8_t *)&w[2];
        for (uint32_t i = 0; i < n && blank; i++) blank = b[i] == 0xFFu;
        if ((off & 0x3FFFu) == 0u) progress(r, POD_FWUP_PH_WRITE, off, len);
        if (blank) {
            r->rep->chunks_skipped++;
            continue;
        }
        w[0] = POD_FW_SLOT_BASE + off;
        w[1] = n;
        if (cmd(r, POD_CMD_FW_WRITE, w, (uint8_t)(2u + (n + 3u) / 4u), 0, POD_FWUP_WRITE_US, 3) !=
            POD_RES_OK) {
            return POD_FWUP_ERR_WRITE;
        }
        r->rep->chunks_written++;
    }
    progress(r, POD_FWUP_PH_WRITE, len, len);
    return POD_FWUP_OK;
}

static pod_fwup_result_t app_version(const run_t *r) {
    const uint32_t *w = r->cmd->rsp.payload;
    bool same = pod_fwup_status_version(w[0]) == r->img->version && w[1] == r->img->git_id;
    return same ? POD_FWUP_OK : POD_FWUP_ERR_VERSION;
}

// After the updater came back: power-cycle the pod and let the updater boot the committed image
// at start-up (its CRC matched). Waits up to POD_FWUP_BOOT_LIMIT_US for the application; the
// updater answering meanwhile is its start-up (or, late, a real rejection) and is ignored.
static pod_fwup_result_t restart(const run_t *r) {
    progress(r, POD_FWUP_PH_RESTART, 0, 0);
    r->rep->recoveries++;
    r->ops->pod_power(r->ops->ctx, false);
    r->ops->delay_us(r->ops->ctx, POD_FWUP_POWER_OFF_US);
    r->ops->pod_power(r->ops->ctx, true);
    uint32_t t0 = now_us(r);
    for (;;) {
        uint32_t start = now_us(r);
        uint32_t image;
        if (poll_status(r, &image) == POD_RES_OK && image == POD_IMAGE_APP) return app_version(r);
        if (now_us(r) - t0 >= POD_FWUP_BOOT_LIMIT_US) return POD_FWUP_ERR_REJECTED;
        wait_from(r, start, POD_FWUP_POLL_EVERY_US);
    }
}

static pod_fwup_result_t boot(const run_t *r) {
    progress(r, POD_FWUP_PH_BOOT, 0, 0);
    uint32_t one = 1;
    if (cmd(r, POD_CMD_FW_BOOT, &one, 1, 0, 0, 3) != POD_RES_OK) return POD_FWUP_ERR_LINK;
    uint32_t t0 = now_us(r);
    for (;;) {
        r->ops->delay_us(r->ops->ctx, POD_FWUP_POLL_EVERY_US);
        uint32_t image;
        if (poll_status(r, &image) == POD_RES_OK) {
            if (image == POD_IMAGE_APP) return app_version(r);
            // The updater again: within POD_FWUP_STUCK_US it never tried the image (the FPGA is
            // stuck on image 0 after an earlier fallback); later, the FPGA rejected the image.
            // Either way a power cycle starts the committed image if it is good.
            r->rep->boot_stuck = now_us(r) - t0 < POD_FWUP_STUCK_US;
            return r->ops->pod_power ? restart(r) : POD_FWUP_ERR_REJECTED;
        }
        if (now_us(r) - t0 >= POD_FWUP_BOOT_LIMIT_US) return POD_FWUP_ERR_BOOT_TIMEOUT;
    }
}

pod_fwup_result_t pod_fwup_run(pod_cmd_t *pc, const pod_fwup_image_t *img,
                               const pod_fwup_ops_t *ops, bool force, pod_fwup_report_t *rep) {
    memset(rep, 0, sizeof *rep);
    run_t r = {pc, img, ops, rep};
    if (img->length == 0u || img->length > POD_FW_SLOT_SIZE) return POD_FWUP_ERR_IMAGE;

    // 1. Need an update? (no answer: maybe a broken application; recovery follows in step 2)
    progress(&r, POD_FWUP_PH_CHECK, 0, 0);
    if (cmd(&r, POD_CMD_GET_STATUS, NULL, 0, 4, 0, 3) == POD_RES_OK) {
        const uint32_t *w = pc->rsp.payload;
        if ((uint8_t)w[0] != img->pod_type) return POD_FWUP_ERR_POD_TYPE;
        if (POD_ST_IMAGE(w[2]) == POD_IMAGE_APP) {
            rep->old_version = pod_fwup_status_version(w[0]);
            rep->old_git_id = w[1];
            if (!force && rep->old_version == img->version && rep->old_git_id == img->git_id)
                return POD_FWUP_CURRENT;
        }
    }

    // 2. Into the updater (with recovery)
    pod_fwup_result_t res = enter_updater(&r);
    if (res != POD_FWUP_OK) return res;

    // 3. Flash and slot
    progress(&r, POD_FWUP_PH_INFO, 0, 0);
    if (cmd(&r, POD_CMD_FW_INFO, NULL, 0, 6, POD_FWUP_INFO_TIMEOUT_US, 3) != POD_RES_OK)
        return POD_FWUP_ERR_LINK;
    const uint32_t *w = pc->rsp.payload;
    if (!pod_fwup_flash_ok(w[0]) || w[1] != POD_FW_SLOT_BASE || w[2] < img->length) {
        return POD_FWUP_ERR_FLASH_ID;
    }

    // 4.-6. Erase, write, verify (one more round after a mismatch)
    for (unsigned round = 0;; round++) {
        if ((res = erase(&r)) != POD_FWUP_OK) return res;
        if ((res = write(&r)) != POD_FWUP_OK) return res;
        progress(&r, POD_FWUP_PH_VERIFY, 0, 0);
        const uint32_t cw[2] = {POD_FW_SLOT_BASE, img->length};
        if (cmd(&r, POD_CMD_FW_CRC, cw, 2, 1, POD_FWUP_CRC_US, 3) != POD_RES_OK)
            return POD_FWUP_ERR_LINK;
        if (pc->rsp.payload[0] == img->crc) break;
        if (round == 1u) return POD_FWUP_ERR_VERIFY;
        rep->rewrites++;
    }

    // 7. Commit
    progress(&r, POD_FWUP_PH_COMMIT, 0, 0);
    const uint32_t cw[2] = {img->length, img->crc};
    if (cmd(&r, POD_CMD_FW_COMMIT, cw, 2, 0, POD_FWUP_COMMIT_US, 3) != POD_RES_OK)
        return POD_FWUP_ERR_COMMIT;

    // 8. Boot it
    return boot(&r);
}

pod_fwup_wait_t pod_fwup_wait_app(pod_cmd_t *cmd, const pod_fwup_ops_t *ops, uint32_t limit_us) {
    pod_fwup_report_t rep;
    const run_t r = {cmd, NULL, ops, &rep};
    pod_fwup_wait_t seen = POD_FWUP_WAIT_NONE;
    uint32_t t0 = now_us(&r);
    for (;;) {
        uint32_t start = now_us(&r);
        uint32_t image;
        if (poll_status(&r, &image) == POD_RES_OK) {
            if (image == POD_IMAGE_APP) return POD_FWUP_WAIT_APP;
            seen = POD_FWUP_WAIT_UPDATER;
        }
        if (now_us(&r) - t0 >= limit_us) return seen;
        wait_from(&r, start, POD_FWUP_POLL_EVERY_US);
    }
}

bool pod_fwup_flash_ok(uint32_t jedec) {
    jedec &= 0xFFFFFFu;
    return jedec != 0u && jedec != 0xFFFFFFu && (jedec & 0xFFu) >= 0x15u;
}

const char *pod_fwup_result_str(pod_fwup_result_t r) {
    switch (r) {
        case POD_FWUP_OK: return "updated";
        case POD_FWUP_CURRENT: return "already current";
        case POD_FWUP_NOT_UPDATABLE: return "pod has no field update (MAX 10 or old firmware)";
        case POD_FWUP_ERR_IMAGE: return "bad image length";
        case POD_FWUP_ERR_POD_TYPE: return "image is for another pod type";
        case POD_FWUP_ERR_ENTER: return "no answer from the pod (application or updater)";
        case POD_FWUP_ERR_FLASH_ID: return "unexpected pod flash";
        case POD_FWUP_ERR_ERASE: return "erase failed";
        case POD_FWUP_ERR_WRITE: return "write failed";
        case POD_FWUP_ERR_READ: return "image read error";
        case POD_FWUP_ERR_VERIFY: return "verify failed (CRC)";
        case POD_FWUP_ERR_COMMIT: return "commit failed";
        case POD_FWUP_ERR_REJECTED: return "FPGA rejected the image";
        case POD_FWUP_ERR_BOOT_TIMEOUT: return "no answer after boot";
        case POD_FWUP_ERR_VERSION: return "pod reports another version";
        case POD_FWUP_ERR_LINK: return "link error";
    }
    return "?";
}

const char *pod_fwup_phase_str(pod_fwup_phase_t p) {
    switch (p) {
        case POD_FWUP_PH_CHECK: return "check";
        case POD_FWUP_PH_ENTER: return "enter updater";
        case POD_FWUP_PH_RECOVER: return "power cycle";
        case POD_FWUP_PH_RESTART: return "restart";
        case POD_FWUP_PH_INFO: return "flash info";
        case POD_FWUP_PH_ERASE: return "erase";
        case POD_FWUP_PH_WRITE: return "write";
        case POD_FWUP_PH_VERIFY: return "verify";
        case POD_FWUP_PH_COMMIT: return "commit";
        case POD_FWUP_PH_BOOT: return "boot";
    }
    return "?";
}
