#include "fw_update.h"

#include <stdarg.h>
#include <stdio.h>

typedef struct {
    const fw_update_cfg_t *cfg;
    fw_pkg_t pkg;
    const fw_pkg_entry_t *entry;
    pod_fwup_phase_t last_phase;
    uint32_t last_pct;
} upd_t;

__attribute__((format(printf, 2, 3))) static void out(const upd_t *u, const char *fmt, ...) {
    char buf[120];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n > 0)
        u->cfg->write(u->cfg->ctx, buf, (size_t)n < sizeof buf ? (size_t)n : sizeof buf - 1u);
}

static void ver_str(char *s, size_t n, uint32_t v, uint32_t git) {
    snprintf(s, n, "%u.%u.%u (%07lx%s)", (unsigned)(v >> 16 & 0xFFu), (unsigned)(v >> 8 & 0xFFu),
             (unsigned)(v & 0xFFu), (unsigned long)(git >> 4), (git & 0xFu) ? "-dirty" : "");
}

// cppcheck-suppress constParameterCallback
static bool entry_read(void *ctx, uint32_t off, void *buf, uint32_t n) {
    const upd_t *u = ctx;
    return fw_pkg_read(&u->pkg, u->entry, off, buf, n);
}

static void bank_progress(void *ctx, const char *step, uint32_t done, uint32_t total) {
    upd_t *u = ctx;
    if (u->cfg->tick) u->cfg->tick(u->cfg->ctx);
    uint32_t pct = total ? (uint32_t)((uint64_t)done * 100u / total) : 100u;
    if (pct / 25u != u->last_pct / 25u || done == 0u)
        out(u, "  console: %s %lu%%\r\n", step, (unsigned long)pct);
    u->last_pct = pct;
}

static void pod_progress(void *ctx, pod_fwup_phase_t ph, uint32_t done, uint32_t total) {
    upd_t *u = ctx;
    const pod_fwup_ops_t *o = u->cfg->pod_ops;
    if (o->progress) o->progress(o->ctx, ph, done, total);
    if (u->cfg->tick) u->cfg->tick(u->cfg->ctx);
    uint32_t pct = total ? (uint32_t)((uint64_t)done * 100u / total) : 0u;
    if (ph != u->last_phase) {
        out(u, "  pod: %s%s\r\n", pod_fwup_phase_str(ph),
            ph == POD_FWUP_PH_RESTART ? ": pod power cycle (bench kit: press CRESET)" : "");
        u->last_phase = ph;
        u->last_pct = 0;
    } else if (total && pct / 10u != u->last_pct / 10u) {
        out(u, "  pod: %s %lu%%\r\n", pod_fwup_phase_str(ph), (unsigned long)pct);
        u->last_pct = pct;
    }
}

static void pod_delay(void *ctx, uint32_t us) {
    const pod_fwup_ops_t *o = ((upd_t *)ctx)->cfg->pod_ops;
    o->delay_us(o->ctx, us);
}

static void pod_power(void *ctx, bool on) {
    const pod_fwup_ops_t *o = ((upd_t *)ctx)->cfg->pod_ops;
    o->pod_power(o->ctx, on);
}

static fw_update_result_t console_step(upd_t *u) {
    const fw_update_cfg_t *c = u->cfg;
    const fw_pkg_entry_t *e = fw_pkg_find(&u->pkg, FW_PKG_CONSOLE, 0);
    char a[32], b[32];
    if (!e) {
        out(u, "console: no entry\r\n");
        return FW_UPDATE_NOTHING;
    }
    ver_str(a, sizeof a, c->console_version, c->console_git_id);
    ver_str(b, sizeof b, e->version, e->git_id);
    if (!c->force && e->version == c->console_version && e->git_id == c->console_git_id) {
        out(u, "console: %s, current\r\n", a);
        return FW_UPDATE_NOTHING;
    }
    out(u, "console: %s -> %s\r\n", a, b);
    if (c->check_only) return FW_UPDATE_NOTHING;
    if (!c->bank_hw) {
        out(u, "console: no self-update here, skipped\r\n");
        return FW_UPDATE_NOTHING;
    }
    u->entry = e;
    fw_bank_image_t img = {e->length, e->crc, e->version, e->git_id, u, entry_read};
    u->last_pct = 0;
    out(u, "console: installing into the other bank, then reset\r\n");
    fw_bank_result_t r = fw_bank_install(c->bank_hw, c->trial, &img, bank_progress, u);
    if (r != FW_BANK_OK) {
        out(u, "console: failed: %s\r\n", fw_bank_result_str(r));
        return FW_UPDATE_CONSOLE_FAILED;
    }
    return FW_UPDATE_DONE;  // host only: the target has reset
}

static const fw_pkg_entry_t *pod_entry(upd_t *u) {
    const fw_pkg_entry_t *first = NULL;
    unsigned count = 0;
    for (uint32_t i = 0; i < u->pkg.count; i++) {
        if (u->pkg.entry[i].type != FW_PKG_POD) continue;
        if (!first) first = &u->pkg.entry[i];
        count++;
    }
    if (count <= 1u) return first;
    pod_status_info_t st;  // several pod types: take the attached pod's
    if (pod_cmd_get_status(u->cfg->cmd, &st) == POD_RES_OK) {
        const fw_pkg_entry_t *e = fw_pkg_find(&u->pkg, FW_PKG_POD, st.pod_type);
        if (e) return e;
    }
    return first;
}

static fw_update_result_t pod_step(upd_t *u) {
    const fw_update_cfg_t *c = u->cfg;
    const fw_pkg_entry_t *e = pod_entry(u);
    if (!e) {
        out(u, "pod: no entry\r\n");
        return FW_UPDATE_NOTHING;
    }
    char b[32];
    ver_str(b, sizeof b, e->version, e->git_id);
    if (c->check_only) {
        out(u, "pod: package has %s for pod type %lu\r\n", b, (unsigned long)e->target);
        return FW_UPDATE_NOTHING;
    }
    out(u, "pod: package has %s (%lu bytes)\r\n", b, (unsigned long)e->length);
    u->entry = e;
    pod_fwup_image_t img = {(uint8_t)e->target, e->version, e->git_id, e->length, e->crc, u,
                            entry_read};
    // Same delay and power, with the text progress in between (the app's progress still runs).
    pod_fwup_ops_t ops = {u, pod_delay, c->pod_ops->pod_power ? pod_power : NULL, pod_progress};
    pod_fwup_report_t rep;
    u->last_phase = (pod_fwup_phase_t)-1;
    pod_fwup_result_t r = pod_fwup_run(c->cmd, &img, &ops, c->force, &rep);
    if (r == POD_FWUP_OK || r == POD_FWUP_CURRENT || r == POD_FWUP_NOT_UPDATABLE) {
        char a[48] = "";
        if (r == POD_FWUP_OK && (rep.old_version || rep.old_git_id)) {
            char v[32];
            ver_str(v, sizeof v, rep.old_version, rep.old_git_id);
            snprintf(a, sizeof a, ", was %s", v);
        } else if (r == POD_FWUP_OK) {
            snprintf(a, sizeof a, ", was in its updater");
        }
        out(u, "pod: %s%s%s\r\n", pod_fwup_result_str(r), a,
            r == POD_FWUP_OK && rep.boot_stuck ? " (started after a pod power cycle)" : "");
        return r == POD_FWUP_OK ? FW_UPDATE_DONE : FW_UPDATE_NOTHING;
    }
    out(u, "pod: failed in %s: %s", pod_fwup_phase_str(rep.phase), pod_fwup_result_str(r));
    if (rep.link == POD_RES_POD_ERROR)
        out(u, " (pod error %s, detail %u)", pod_err_str(rep.pod_err), rep.pod_detail);
    out(u, "\r\n");
    return FW_UPDATE_POD_FAILED;
}

fw_update_result_t fw_update_run(const fw_update_cfg_t *cfg) {
    upd_t u = {.cfg = cfg};
    fw_pkg_result_t pr = fw_pkg_open(&u.pkg, cfg->pkg);
    if (pr != FW_PKG_OK) {
        out(&u, "package: %s", fw_pkg_result_str(pr));
        if (pr == FW_PKG_ERR_ENTRY_CRC || pr == FW_PKG_ERR_BOUNDS) {
            uint32_t i = u.pkg.bad_entry;
            uint32_t t = u.pkg.entry[i].type;
            out(&u, " (entry %lu, %s)", (unsigned long)i,
                t == FW_PKG_CONSOLE ? "console"
                : t == FW_PKG_POD   ? "pod"
                                    : "unknown type");
        }
        out(&u, "\r\n");
        return FW_UPDATE_BAD_PACKAGE;
    }
    out(&u, "package: %lu entries, ok\r\n", (unsigned long)u.pkg.count);
    fw_update_result_t rc = console_step(&u);
    if (rc != FW_UPDATE_NOTHING) return rc;
    fw_update_result_t rp = pod_step(&u);
    return rp;
}
