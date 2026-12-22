#include <stdlib.h>
#include <string.h>

#include "crc32_mpeg2.h"
#include "fake_pod.h"
#include "mcd_test.h"
#include "pod_fwup.h"
#include "pod_link.h"

#define IMG_LEN 70001u  // not a multiple of 4 KB or of a chunk; has an all-0xFF stretch

static fake_pod_t pod;
static uint8_t flash[POD_FW_FLASH_SIZE];
static uint8_t old_img[IMG_LEN], new_img[IMG_LEN];
static pod_client_t client;
static pod_cmd_t pc;
static pod_fwup_report_t rep;
static pod_fwup_image_t img;
static unsigned read_fail_at;  // chunk offset + 1 at which the image read fails, 0 = never
static unsigned phases;        // bit per phase seen
static void (*hook)(pod_fwup_phase_t ph, uint32_t done, uint32_t total);

// Image whose first 8 bytes are the GET_STATUS w0/w1 the fake application reports.
static void make_image(uint8_t *b, uint8_t maj, uint8_t min, uint8_t pat, uint32_t git,
                       uint8_t seed) {
    for (uint32_t i = 0; i < IMG_LEN; i++) b[i] = (uint8_t)(seed + i * 31u + (i >> 9));
    memset(b + 20000, 0xFF, 3000);  // erased-looking stretch: whole chunks are skipped
    uint32_t w0 = 1u | ((uint32_t)maj << 8) | ((uint32_t)min << 16) | ((uint32_t)pat << 24);
    for (int i = 0; i < 4; i++) {
        b[i] = (uint8_t)(w0 >> (8 * i));
        b[4 + i] = (uint8_t)(git >> (8 * i));
    }
}

static bool img_read(void *ctx, uint32_t off, void *buf, uint32_t n) {
    (void)ctx;
    if (read_fail_at && off + 1u >= read_fail_at) return false;
    memcpy(buf, new_img + off, n);
    return true;
}

static void delay(void *ctx, uint32_t us) { fake_pod_advance(ctx, us); }
static void power(void *ctx, bool on) { fake_pod_power(ctx, on); }
static void prog(void *ctx, pod_fwup_phase_t ph, uint32_t done, uint32_t total) {
    (void)ctx;
    phases |= 1u << ph;
    if (hook) hook(ph, done, total);
}

static const pod_fwup_ops_t ops = {&pod, delay, power, prog};

static void setup(void) {
    fake_pod_init(&pod);
    pod.tick_us = 5;
    make_image(old_img, 0, 5, 0, 0x766EFC50u, 1);
    make_image(new_img, 0, 6, 2, 0xABCDEF00u, 7);
    fake_pod_fw_factory(&pod, flash, old_img, IMG_LEN);
    pod_client_init(&client, &pod.transport, crc32_mpeg2_words, NULL);
    pod_cmd_init(&pc, &client);
    img = (pod_fwup_image_t){1,
                             POD_FWUP_VERSION(0, 6, 2),
                             0xABCDEF00u,
                             IMG_LEN,
                             pod_fw_crc(POD_CRC_INIT, new_img, IMG_LEN),
                             NULL,
                             img_read};
    read_fail_at = 0;
    phases = 0;
    hook = NULL;
}

static bool slot_holds_new(void) { return memcmp(flash + POD_FW_SLOT_BASE, new_img, IMG_LEN) == 0; }

static void test_update(void) {
    setup();
    TEST_ASSERT_EQ_INT(POD_FWUP_OK, pod_fwup_run(&pc, &img, &ops, false, &rep));
    TEST_ASSERT(slot_holds_new());
    TEST_ASSERT_EQ_U32(POD_IMAGE_APP, pod.fw.image);
    TEST_ASSERT_EQ_U32(1u | (6u << 16) | (2u << 24), pod.fw.app_w0);
    TEST_ASSERT_EQ_U32(POD_FWUP_VERSION(0, 5, 0), rep.old_version);
    // 70001 bytes -> 72 KB: one 64 KB block and two 4 KB sectors
    TEST_ASSERT_EQ_U32(1, pod.fw.erases_64k);
    TEST_ASSERT_EQ_U32(2, pod.fw.erases_4k);
    TEST_ASSERT(rep.chunks_skipped >= 22u);
    TEST_ASSERT_EQ_U32((IMG_LEN + 127u) / 128u, rep.chunks_written + rep.chunks_skipped);
    TEST_ASSERT_EQ_U32(0, rep.recoveries);
    TEST_ASSERT_EQ_U32(1, pod.fw.boots);
    TEST_ASSERT(pod.fw.img_ok);
    unsigned want = (1u << POD_FWUP_PH_CHECK) | (1u << POD_FWUP_PH_ENTER) |
                    (1u << POD_FWUP_PH_INFO) | (1u << POD_FWUP_PH_ERASE) |
                    (1u << POD_FWUP_PH_WRITE) | (1u << POD_FWUP_PH_VERIFY) |
                    (1u << POD_FWUP_PH_COMMIT) | (1u << POD_FWUP_PH_BOOT);
    TEST_ASSERT_EQ_U32(want, phases);

    // Same package again: nothing to do, unless forced
    TEST_ASSERT_EQ_INT(POD_FWUP_CURRENT, pod_fwup_run(&pc, &img, &ops, false, &rep));
    TEST_ASSERT_EQ_INT(POD_FWUP_OK, pod_fwup_run(&pc, &img, &ops, true, &rep));
    TEST_ASSERT_EQ_U32(2, pod.fw.boots);
}

static void test_flash_id(void) {
    TEST_ASSERT(pod_fwup_flash_ok(POD_FWUP_JEDEC_W25Q16JV));
    TEST_ASSERT(pod_fwup_flash_ok(0xEF4016u));   // W25Q32JV (T20 kit)
    TEST_ASSERT(pod_fwup_flash_ok(0xC84015u));   // GD25Q16 (second source)
    TEST_ASSERT(!pod_fwup_flash_ok(0xEF4014u));  // 1 MB: no room for the slot
    TEST_ASSERT(!pod_fwup_flash_ok(0xFFFFFFu));  // flash not answering
    TEST_ASSERT(!pod_fwup_flash_ok(0x000000u));

    // The T20 kit's W25Q32JV updates as the pod board does
    setup();
    pod.fw.jedec = 0xEF4016u;
    TEST_ASSERT_EQ_INT(POD_FWUP_OK, pod_fwup_run(&pc, &img, &ops, false, &rep));
    TEST_ASSERT(slot_holds_new());

    // A flash that does not answer: refused after FW_INFO, before anything is erased
    setup();
    pod.fw.jedec = 0xFFFFFFu;
    TEST_ASSERT_EQ_INT(POD_FWUP_ERR_FLASH_ID, pod_fwup_run(&pc, &img, &ops, false, &rep));
    TEST_ASSERT_EQ_U32(0, pod.fw.erases_64k + pod.fw.erases_4k);
}

static void test_max10_and_type(void) {
    setup();
    pod.fw.flash = NULL;
    TEST_ASSERT_EQ_INT(POD_FWUP_NOT_UPDATABLE, pod_fwup_run(&pc, &img, &ops, false, &rep));
    setup();
    pod.fw.fw_unknown = true;  // firmware from before the FW_* commands (e.g. a 0.3 dev kit)
    TEST_ASSERT_EQ_INT(POD_FWUP_NOT_UPDATABLE, pod_fwup_run(&pc, &img, &ops, false, &rep));
    TEST_ASSERT_EQ_U32(0, rep.recoveries);  // no power cycle
    setup();
    img.pod_type = 2;
    TEST_ASSERT_EQ_INT(POD_FWUP_ERR_POD_TYPE, pod_fwup_run(&pc, &img, &ops, false, &rep));
    setup();
    img.length = POD_FW_SLOT_SIZE + 1u;
    TEST_ASSERT_EQ_INT(POD_FWUP_ERR_IMAGE, pod_fwup_run(&pc, &img, &ops, false, &rep));
}

static void revive(pod_fwup_phase_t ph, uint32_t done, uint32_t total) {
    (void)done;
    (void)total;
    if (ph == POD_FWUP_PH_ERASE) pod.fw.app_dead = false;  // the new image works
}

static void test_dead_application_recovered(void) {
    setup();
    pod.fw.app_dead = true;
    hook = revive;
    TEST_ASSERT_EQ_INT(POD_FWUP_OK, pod_fwup_run(&pc, &img, &ops, false, &rep));
    TEST_ASSERT_EQ_U32(1, rep.recoveries);
    TEST_ASSERT_EQ_U32(1, pod.fw.power_cycles);
    TEST_ASSERT(slot_holds_new());
}

static void test_enter_ignored_and_run_mode(void) {
    setup();
    pod.fw.enter_ignored = 5;
    TEST_ASSERT_EQ_INT(POD_FWUP_OK, pod_fwup_run(&pc, &img, &ops, false, &rep));
    TEST_ASSERT_EQ_U32(0, rep.recoveries);
    setup();
    pod.mode = POD_MODE_STOP;  // FW_ENTER_UPDATER -> WRONG_MODE: back to TEST first
    TEST_ASSERT_EQ_INT(POD_FWUP_OK, pod_fwup_run(&pc, &img, &ops, false, &rep));
}

static void test_verify_mismatch(void) {
    setup();
    pod.fw.write_corrupt = 1;  // one bad chunk: erase and write again
    TEST_ASSERT_EQ_INT(POD_FWUP_OK, pod_fwup_run(&pc, &img, &ops, false, &rep));
    TEST_ASSERT_EQ_U32(1, rep.rewrites);
    TEST_ASSERT(slot_holds_new());
    setup();
    pod.fw.write_corrupt = 100000;  // every write: give up, nothing committed
    TEST_ASSERT_EQ_INT(POD_FWUP_ERR_VERIFY, pod_fwup_run(&pc, &img, &ops, false, &rep));
    TEST_ASSERT(!pod.fw.img_ok);
    TEST_ASSERT_EQ_U32(POD_IMAGE_UPDATER, pod.fw.image);  // stays in the updater
}

static void test_erase_errors(void) {
    setup();
    pod.fw.erase_fail = 1;  // ERR_FLASH 2 once: retried
    TEST_ASSERT_EQ_INT(POD_FWUP_OK, pod_fwup_run(&pc, &img, &ops, false, &rep));
    setup();
    pod.fw.erase_fail = 2;
    TEST_ASSERT_EQ_INT(POD_FWUP_ERR_ERASE, pod_fwup_run(&pc, &img, &ops, false, &rep));
    TEST_ASSERT_EQ_INT(POD_RES_POD_ERROR, rep.link);
    TEST_ASSERT_EQ_U32(POD_ERR_FLASH, rep.pod_err);
    TEST_ASSERT_EQ_U32(POD_FW_ERR_TIMEOUT, rep.pod_detail);
}

static void test_boot_failures(void) {
    // A bad bitstream: rejected after the retries; the power cycle does not help either
    setup();
    pod.fw.reject_image = true;
    TEST_ASSERT_EQ_INT(POD_FWUP_ERR_REJECTED, pod_fwup_run(&pc, &img, &ops, false, &rep));
    TEST_ASSERT(!rep.boot_stuck);
    TEST_ASSERT_EQ_U32(1, rep.recoveries);
    TEST_ASSERT_EQ_U32(1, pod.fw.power_cycles);
    TEST_ASSERT_EQ_U32(POD_IMAGE_UPDATER, pod.fw.image);

    // Then a good image: the FPGA is still stuck on image 0 (FW_BOOT -> updater at once), so
    // the pod is power-cycled and the updater starts the new image at power-up
    pod.fw.reject_image = false;
    TEST_ASSERT(pod.fw.locked);
    TEST_ASSERT_EQ_INT(POD_FWUP_OK, pod_fwup_run(&pc, &img, &ops, false, &rep));
    TEST_ASSERT(rep.boot_stuck);
    TEST_ASSERT_EQ_U32(1, rep.recoveries);
    TEST_ASSERT_EQ_U32(POD_IMAGE_APP, pod.fw.image);
    TEST_ASSERT_EQ_U32(1u | (6u << 16) | (2u << 24), pod.fw.app_w0);

    // Stuck and no pod power switch (a bench kit): reported as rejected
    setup();
    pod.fw.locked = true;
    const pod_fwup_ops_t no_power = {&pod, delay, NULL, prog};
    TEST_ASSERT_EQ_INT(POD_FWUP_ERR_REJECTED, pod_fwup_run(&pc, &img, &no_power, false, &rep));
    TEST_ASSERT(rep.boot_stuck);
    TEST_ASSERT_EQ_U32(0, pod.fw.power_cycles);
    setup();
    img.version = POD_FWUP_VERSION(0, 6, 3);  // package says 0.6.3, the image reports 0.6.2
    TEST_ASSERT_EQ_INT(POD_FWUP_ERR_VERSION, pod_fwup_run(&pc, &img, &ops, false, &rep));
    setup();
    read_fail_at = 30000;
    TEST_ASSERT_EQ_INT(POD_FWUP_ERR_READ, pod_fwup_run(&pc, &img, &ops, false, &rep));
}

static void cut_power(pod_fwup_phase_t ph, uint32_t done, uint32_t total) {
    if (ph == POD_FWUP_PH_WRITE && done > total / 2u && pod.fw.powered) {
        fake_pod_power(&pod, false);
        fake_pod_advance(&pod, 100000);
        fake_pod_power(&pod, true);
    }
}

static void test_power_lost_during_write(void) {
    setup();
    hook = cut_power;
    TEST_ASSERT_EQ_INT(POD_FWUP_ERR_WRITE, pod_fwup_run(&pc, &img, &ops, false, &rep));
    // The pod comes back in the updater (no valid record) and stays there; run again.
    hook = NULL;
    fake_pod_advance(&pod, 2000000);
    TEST_ASSERT_EQ_U32(POD_IMAGE_UPDATER, pod.fw.image);
    TEST_ASSERT(!pod.fw.img_ok);
    TEST_ASSERT_EQ_INT(POD_FWUP_OK, pod_fwup_run(&pc, &img, &ops, false, &rep));
    TEST_ASSERT(slot_holds_new());
}

static void test_wait_app(void) {
    setup();
    fake_pod_power(&pod, false);
    fake_pod_power(&pod, true);  // FPGA loads, updater checks, application boots
    uint32_t t0 = pod.now;
    TEST_ASSERT_EQ_INT(POD_FWUP_WAIT_APP, pod_fwup_wait_app(&pc, &ops, POD_FWUP_WAIT_LIMIT_US));
    TEST_ASSERT(pod.now - t0 < 1000000u);
    TEST_ASSERT_EQ_U32(POD_IMAGE_APP, pod.fw.image);
    TEST_ASSERT_EQ_U32(0, pod.fw.kept);  // GET_STATUS does not keep the updater

    setup();
    pod.fw.app_dead = true;
    fake_pod_power(&pod, false);
    fake_pod_power(&pod, true);
    TEST_ASSERT_EQ_INT(POD_FWUP_WAIT_UPDATER, pod_fwup_wait_app(&pc, &ops, POD_FWUP_WAIT_LIMIT_US));

    setup();
    fake_pod_power(&pod, false);
    TEST_ASSERT_EQ_INT(POD_FWUP_WAIT_NONE, pod_fwup_wait_app(&pc, &ops, 200000u));
}

int main(void) {
    RUN_TEST(test_update);
    RUN_TEST(test_flash_id);
    RUN_TEST(test_max10_and_type);
    RUN_TEST(test_dead_application_recovered);
    RUN_TEST(test_enter_ignored_and_run_mode);
    RUN_TEST(test_verify_mismatch);
    RUN_TEST(test_erase_errors);
    RUN_TEST(test_boot_failures);
    RUN_TEST(test_power_lost_during_write);
    RUN_TEST(test_wait_app);
    return TEST_REPORT();
}
