// Field update from a package (pod/docs/fw-update.md §5): check the whole package, update the
// console itself if its entry differs (fw_bank; the new firmware then runs this again and goes on
// to the pod), then the pod (pod_fwup). Text progress goes to a write callback.
#ifndef FW_UPDATE_H
#define FW_UPDATE_H

#include <stddef.h>

#include "fw_bank.h"
#include "fw_pkg.h"
#include "pod_fwup.h"

typedef struct {
    const fw_pkg_reader_t *pkg;
    pod_cmd_t *cmd;
    const pod_fwup_ops_t *pod_ops;  // delay, pod power; its progress is replaced by text output
    // Console self-update; NULL where there is none (host simulator): the entry is reported only.
    const fw_bank_hw_t *bank_hw;
    fw_bank_trial_t *trial;
    uint32_t console_version;  // FW_PKG_VERSION layout
    uint32_t console_git_id;
    bool force;       // update even when the versions match
    bool check_only;  // check the package and report what would change
    void *ctx;
    void (*write)(void *ctx, const char *s, size_t n);
    void (*tick)(void *ctx);  // optional: called at every progress step (watchdog)
} fw_update_cfg_t;

typedef enum {
    FW_UPDATE_DONE = 0,        // something was updated, all went well
    FW_UPDATE_NOTHING,         // everything is current (or check_only)
    FW_UPDATE_BAD_PACKAGE,     // nothing changed
    FW_UPDATE_CONSOLE_FAILED,  // the running firmware is untouched
    FW_UPDATE_POD_FAILED,      // see the message; rerun to retry (fw-update.md §5.3)
} fw_update_result_t;

fw_update_result_t fw_update_run(const fw_update_cfg_t *cfg);

#endif  // FW_UPDATE_H
