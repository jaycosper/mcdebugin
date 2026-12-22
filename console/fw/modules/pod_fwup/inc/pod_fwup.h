// Pod field firmware update over the link: pod/docs/fw-update.md §5.2 (sequence) and §5.3
// (recovery), commands in protocol/pod-commands.md §9a.
//
// The updater in the field can never be replaced, so this sequence and its time-outs are frozen:
//   1. GET_STATUS: the pod type must match; same version and git id in the application = current.
//   2. FW_ENTER_UPDATER every 20 ms (5 ms time-out, one attempt) for up to 3 s, until GET_STATUS
//      shows the updater (image 1, mode UPDATE). NOT_IMPL (a MAX 10 pod) or UNKNOWN_CMD (older pod
//      firmware): not updatable. If the updater never shows, cycle the pod power (off 0.5 s) and
//      try once more (recovery).
//   3. FW_INFO: a plausible flash ID of at least 2 MB (pod board W25Q16JV 0xEF4015, T20 kit
//      W25Q32JV 0xEF4016), slot 0x100000, slot size >= image.
//   4. FW_ERASE the image's range: 64 KB blocks while one fits, then 4 KB sectors (2.5 s / 0.5 s).
//   5. FW_WRITE 128-byte chunks at 128-byte boundaries (10 ms), all-0xFF chunks skipped.
//   6. FW_CRC (1 s) must equal the image CRC; on a mismatch erase and write again, once.
//   7. FW_COMMIT (1.5 s). 8. FW_BOOT 1, then GET_STATUS every 20 ms for up to 45 s until the
//      application answers with the new version. If the updater answers instead, power-cycle
//      the pod (off 0.5 s) and wait up to 45 s for the application: on the T20 the FPGA stays on
//      image 0 after a fallback until it powers up (the updater is back within ~0.7 s, not after
//      the ~38 s of retries), and at power-up the updater boots the committed image. Without a
//      pod power switch, or if the image is still not running: image rejected.
//      The spec says every 50 ms, but after a rejected image the updater answers only between
//      the end of its checks (~0.17 s) and its next boot attempt (0.2 s), so 50 ms polls can
//      miss it; GET_STATUS does not stop the boot, so polling faster changes nothing else.
//
// Blocking; time passes through ops->delay_us and the transport's clock. The image comes through
// a read callback (a package entry on the microSD, see fw_pkg).
#ifndef POD_FWUP_H
#define POD_FWUP_H

#include "pod_cmd.h"

#define POD_FWUP_JEDEC_W25Q16JV 0xEF4015u  // the pod board's configuration flash
#define POD_FWUP_CHUNK          128u

// Time-outs and intervals (us), fw-update.md §5.2
#define POD_FWUP_ENTER_EVERY_US   20000u
#define POD_FWUP_ENTER_TIMEOUT_US 5000u
#define POD_FWUP_ENTER_LIMIT_US   3000000u
#define POD_FWUP_POWER_OFF_US     500000u
#define POD_FWUP_INFO_TIMEOUT_US  20000u
#define POD_FWUP_ERASE64_US       2500000u
#define POD_FWUP_ERASE4_US        500000u
#define POD_FWUP_WRITE_US         10000u
#define POD_FWUP_CRC_US           1000000u
#define POD_FWUP_COMMIT_US        1500000u
#define POD_FWUP_POLL_EVERY_US    20000u  // spec: 50 ms; see below
#define POD_FWUP_POLL_TIMEOUT_US  5000u
#define POD_FWUP_BOOT_LIMIT_US    45000000u
#define POD_FWUP_STUCK_US         2000000u

// Version word as in the update package: major << 16 | minor << 8 | patch.
#define POD_FWUP_VERSION(maj, min, pat) \
    (((uint32_t)(maj) << 16) | ((uint32_t)(min) << 8) | (uint32_t)(pat))

typedef struct {
    uint8_t pod_type;  // GET_STATUS w0 [7:0]
    uint32_t version;  // POD_FWUP_VERSION layout
    uint32_t git_id;   // GET_STATUS w1
    uint32_t length;   // bytes
    uint32_t crc;      // image CRC (pod_fw_crc)
    void *ctx;
    bool (*read)(void *ctx, uint32_t offset, void *buf, uint32_t n);
} pod_fwup_image_t;

typedef enum {
    POD_FWUP_PH_CHECK,
    POD_FWUP_PH_ENTER,
    POD_FWUP_PH_RECOVER,  // pod power cycle
    POD_FWUP_PH_INFO,
    POD_FWUP_PH_ERASE,
    POD_FWUP_PH_WRITE,
    POD_FWUP_PH_VERIFY,
    POD_FWUP_PH_COMMIT,
    POD_FWUP_PH_BOOT,
    POD_FWUP_PH_RESTART,  // the updater came back after FW_BOOT: pod power cycle
} pod_fwup_phase_t;

typedef struct {
    void *ctx;
    void (*delay_us)(void *ctx, uint32_t us);
    // Pod power for recovery (pod_power); NULL: no power cycle.
    void (*pod_power)(void *ctx, bool on);
    // Progress, may be NULL: done of total (bytes for erase/write, else 0 of 0).
    void (*progress)(void *ctx, pod_fwup_phase_t phase, uint32_t done, uint32_t total);
} pod_fwup_ops_t;

typedef enum {
    POD_FWUP_OK = 0,         // updated, the new application runs
    POD_FWUP_CURRENT,        // nothing to do: the pod runs this version
    POD_FWUP_NOT_UPDATABLE,  // MAX 10 pod (FW_ENTER_UPDATER -> NOT_IMPL)
    POD_FWUP_ERR_IMAGE,      // image too long for the slot, or empty
    POD_FWUP_ERR_POD_TYPE,   // the pod is another CPU's
    POD_FWUP_ERR_ENTER,      // the updater never answered, even after a power cycle
    POD_FWUP_ERR_FLASH_ID,   // FW_INFO: unexpected flash or slot
    POD_FWUP_ERR_ERASE,
    POD_FWUP_ERR_WRITE,
    POD_FWUP_ERR_READ,    // the image could not be read (microSD)
    POD_FWUP_ERR_VERIFY,  // FW_CRC mismatch twice
    POD_FWUP_ERR_COMMIT,
    POD_FWUP_ERR_REJECTED,      // FW_BOOT: the FPGA fell back to the updater
    POD_FWUP_ERR_BOOT_TIMEOUT,  // nothing answered within 45 s of FW_BOOT
    POD_FWUP_ERR_VERSION,       // the application runs but reports another version
    POD_FWUP_ERR_LINK,          // a command failed (time-out, bad response, pod error)
} pod_fwup_result_t;

typedef struct {
    pod_fwup_phase_t phase;  // where it ended
    pod_result_t link;       // last command's result
    uint8_t pod_err;         // POD_RES_POD_ERROR: error code and detail
    uint8_t pod_detail;
    unsigned recoveries;  // pod power cycles
    bool boot_stuck;      // the updater came back within POD_FWUP_STUCK_US of FW_BOOT
    unsigned rewrites;    // erase + write repeated after a verify mismatch
    uint32_t chunks_written;
    uint32_t chunks_skipped;  // all 0xFF
    uint32_t old_version;     // application before the update (if it answered), version layout
    uint32_t old_git_id;
} pod_fwup_report_t;

// Run the update. force: update even if the pod already runs this version.
pod_fwup_result_t pod_fwup_run(pod_cmd_t *cmd, const pod_fwup_image_t *img,
                               const pod_fwup_ops_t *ops, bool force, pod_fwup_report_t *rep);

// Start-up (fw-update.md §5.3): after power-on the pod's updater checks the application and
// boots it ~0.2 s later, so the application answers about 1 s after the FPGA starts loading.
// Poll GET_STATUS (every POD_FWUP_POLL_EVERY_US, never FW_*, which would keep the updater) until
// the application answers or limit_us passes.
typedef enum {
    POD_FWUP_WAIT_APP,      // the application answers
    POD_FWUP_WAIT_UPDATER,  // only the updater answers: no valid application, run an update
    POD_FWUP_WAIT_NONE,     // no answer
} pod_fwup_wait_t;

#define POD_FWUP_WAIT_LIMIT_US 3000000u

// FW_INFO w0 accepted (fw-update.md §5.2 step 3): a plausible JEDEC ID, not 0x000000 or
// 0xFFFFFF (a flash that does not answer), with a capacity code >= 0x15 (2 MB: room for the slot
// and the record at 0x1FF000). Pod board: W25Q16JV 0xEF4015; T20 kit: W25Q32JV 0xEF4016.
bool pod_fwup_flash_ok(uint32_t jedec);

pod_fwup_wait_t pod_fwup_wait_app(pod_cmd_t *cmd, const pod_fwup_ops_t *ops, uint32_t limit_us);

// Version (POD_FWUP_VERSION layout) from GET_STATUS w0.
uint32_t pod_fwup_status_version(uint32_t w0);

const char *pod_fwup_result_str(pod_fwup_result_t r);
const char *pod_fwup_phase_str(pod_fwup_phase_t p);

#endif  // POD_FWUP_H
