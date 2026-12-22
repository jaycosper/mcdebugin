#include <stdlib.h>
#include <string.h>

#include "crc32_mpeg2.h"
#include "fake_pod.h"
#include "fw_update.h"
#include "mcd_test.h"
#include "pod_link.h"

#define POD_LEN 9000u
static fake_pod_t pod;
static uint8_t flash[POD_FW_FLASH_SIZE];
static pod_client_t client;
static pod_cmd_t pc;
static uint8_t file[POD_LEN + 2000u];
static uint32_t file_size;
static char text[4096];

static bool rd_fn(void *ctx, uint32_t off, void *buf, uint32_t n) {
    (void)ctx;
    if (off > file_size || n > file_size - off) return false;
    memcpy(buf, file + off, n);
    return true;
}
static fw_pkg_reader_t rd = {NULL, 0, rd_fn};

static void put32(uint8_t *p, uint32_t v) {
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i));
}

// Package: a console entry (version cver) and a pod image reporting 0.7.1.
static void build(uint32_t cver) {
    const uint32_t clen = 64u, n = 2u;
    uint32_t off = FW_PKG_HEADER + n * FW_PKG_ENTRY_SIZE;
    memcpy(file, FW_PKG_MAGIC, 8);
    put32(file + 8, FW_PKG_FORMAT);
    put32(file + 12, n);
    uint8_t *e = file + FW_PKG_HEADER;
    memset(file + off, 0x11, clen);
    put32(e, FW_PKG_CONSOLE);
    put32(e + 4, 0);
    put32(e + 8, cver);
    put32(e + 12, 0x5550u);
    put32(e + 16, off);
    put32(e + 20, clen);
    put32(e + 24, pod_fw_crc(POD_CRC_INIT, file + off, clen));
    off += clen;
    e += FW_PKG_ENTRY_SIZE;
    uint8_t *img = file + off;
    for (uint32_t i = 0; i < POD_LEN; i++) img[i] = (uint8_t)(i * 3u);
    put32(img, 1u | (0u << 8) | (7u << 16) | (1u << 24));
    put32(img + 4, 0xBEEF0u);
    put32(e, FW_PKG_POD);
    put32(e + 4, 1);
    put32(e + 8, FW_PKG_VERSION(0, 7, 1));
    put32(e + 12, 0xBEEF0u);
    put32(e + 16, off);
    put32(e + 20, POD_LEN);
    put32(e + 24, pod_fw_crc(POD_CRC_INIT, img, POD_LEN));
    off += POD_LEN;
    put32(file + off, pod_fw_crc(POD_CRC_INIT, file, off));
    file_size = off + 4u;
    rd.size = file_size;
}

static void wr(void *ctx, const char *s, size_t n) {
    (void)ctx;
    strncat(text, s, n < sizeof text - strlen(text) - 1u ? n : sizeof text - strlen(text) - 1u);
}
static void delay(void *ctx, uint32_t us) { fake_pod_advance(ctx, us); }
static void power(void *ctx, bool on) { fake_pod_power(ctx, on); }
static const pod_fwup_ops_t ops = {&pod, delay, power, NULL};

static fw_update_cfg_t cfg;

static void setup(void) {
    static uint8_t old[64];
    fake_pod_init(&pod);
    pod.tick_us = 5;
    memset(old, 0, sizeof old);
    put32(old, 1u | (6u << 16));
    fake_pod_fw_factory(&pod, flash, old, sizeof old);
    pod_client_init(&client, &pod.transport, crc32_mpeg2_words, NULL);
    pod_cmd_init(&pc, &client);
    build(FW_PKG_VERSION(0, 1, 0));
    text[0] = '\0';
    cfg = (fw_update_cfg_t){.pkg = &rd,
                            .cmd = &pc,
                            .pod_ops = &ops,
                            .console_version = FW_PKG_VERSION(0, 1, 0),
                            .console_git_id = 0x5550u,
                            .write = wr};
}

static void test_pod_update(void) {
    setup();
    TEST_ASSERT_EQ_INT(FW_UPDATE_DONE, fw_update_run(&cfg));
    TEST_ASSERT(strstr(text, "console: 0.1.0 (0000555), current") != NULL);
    TEST_ASSERT(strstr(text, "pod: updated, was 0.6.0") != NULL);
    TEST_ASSERT(strstr(text, "pod: write 100%") != NULL);  // reports every 16 KB
    TEST_ASSERT_EQ_U32(1u | (7u << 16) | (1u << 24), pod.fw.app_w0);
    text[0] = '\0';
    TEST_ASSERT_EQ_INT(FW_UPDATE_NOTHING, fw_update_run(&cfg));
    TEST_ASSERT(strstr(text, "pod: already current") != NULL);
}

static void test_check_only_and_bad_package(void) {
    setup();
    cfg.check_only = true;
    build(FW_PKG_VERSION(0, 2, 0));
    TEST_ASSERT_EQ_INT(FW_UPDATE_NOTHING, fw_update_run(&cfg));
    TEST_ASSERT(strstr(text, "console: 0.1.0 (0000555) -> 0.2.0 (0000555)") != NULL);
    TEST_ASSERT(strstr(text, "pod: package has 0.7.1") != NULL);
    TEST_ASSERT_EQ_U32(0, pod.fw.writes);
    setup();
    file[100] ^= 1u;
    TEST_ASSERT_EQ_INT(FW_UPDATE_BAD_PACKAGE, fw_update_run(&cfg));
    TEST_ASSERT(strstr(text, "package: file CRC error") != NULL);
    // A bad pod image with a good file CRC: the entry is named
    setup();
    build(FW_PKG_VERSION(0, 1, 0));
    file[FW_PKG_HEADER + 2u * FW_PKG_ENTRY_SIZE + 64u + 100u] ^= 1u;
    put32(file + file_size - 4u, pod_fw_crc(POD_CRC_INIT, file, file_size - 4u));
    TEST_ASSERT_EQ_INT(FW_UPDATE_BAD_PACKAGE, fw_update_run(&cfg));
    TEST_ASSERT(strstr(text, "package: entry CRC error (entry 1, pod)") != NULL);
    TEST_ASSERT_EQ_U32(0, pod.fw.writes);
}

static void test_pod_restart_reported(void) {
    // The FPGA stuck on the updater after an earlier fallback: started by a power cycle
    setup();
    pod.fw.locked = true;
    TEST_ASSERT_EQ_INT(FW_UPDATE_DONE, fw_update_run(&cfg));
    TEST_ASSERT(strstr(text, "pod: restart: pod power cycle (bench kit: press CRESET)") != NULL);
    TEST_ASSERT(strstr(text, "(started after a pod power cycle)") != NULL);
}

static void test_console_entry_without_bank_hw(void) {
    setup();
    build(FW_PKG_VERSION(0, 2, 0));  // newer console: reported, skipped here, pod still done
    TEST_ASSERT_EQ_INT(FW_UPDATE_DONE, fw_update_run(&cfg));
    TEST_ASSERT(strstr(text, "console: no self-update here, skipped") != NULL);
}

static void test_pod_failure_reported(void) {
    setup();
    pod.fw.erase_fail = 5;
    TEST_ASSERT_EQ_INT(FW_UPDATE_POD_FAILED, fw_update_run(&cfg));
    TEST_ASSERT(strstr(text, "pod: failed in erase: erase failed") != NULL);
}

int main(void) {
    RUN_TEST(test_pod_update);
    RUN_TEST(test_check_only_and_bad_package);
    RUN_TEST(test_console_entry_without_bank_hw);
    RUN_TEST(test_pod_failure_reported);
    RUN_TEST(test_pod_restart_reported);
    return TEST_REPORT();
}
