#include <stdlib.h>
#include <string.h>

#include "fw_pkg.h"
#include "mcd_test.h"
#include "pod_link.h"

// In-memory package, built the way tools/make_update_pkg.py builds one.
static uint8_t file[4096];
static uint32_t file_size;
static unsigned fail_reads_after;  // 0 = never fail

static bool mem_read(void *ctx, uint32_t offset, void *buf, uint32_t n) {
    unsigned *count = ctx;
    if (fail_reads_after && ++*count >= fail_reads_after) return false;
    if (offset > file_size || n > file_size - offset) return false;
    memcpy(buf, file + offset, n);
    return true;
}

static unsigned reads;
static fw_pkg_reader_t rd = {&reads, 0, mem_read};

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

typedef struct {
    uint32_t type, target, version, git_id, length;
    uint8_t fill;
} spec_t;

static void build(const spec_t *s, unsigned n) {
    memset(file, 0, sizeof file);
    memcpy(file, FW_PKG_MAGIC, 8);
    put32(file + 8, FW_PKG_FORMAT);
    put32(file + 12, n);
    uint32_t off = FW_PKG_HEADER + n * FW_PKG_ENTRY_SIZE;
    for (unsigned i = 0; i < n; i++) {
        uint8_t *e = file + FW_PKG_HEADER + i * FW_PKG_ENTRY_SIZE;
        for (uint32_t k = 0; k < s[i].length; k++) file[off + k] = (uint8_t)(s[i].fill + k * 7u);
        put32(e, s[i].type);
        put32(e + 4, s[i].target);
        put32(e + 8, s[i].version);
        put32(e + 12, s[i].git_id);
        put32(e + 16, off);
        put32(e + 20, s[i].length);
        put32(e + 24, pod_fw_crc(POD_CRC_INIT, file + off, s[i].length));
        off += s[i].length;
    }
    put32(file + off, pod_fw_crc(POD_CRC_INIT, file, off));
    file_size = off + 4u;
    rd.size = file_size;
    reads = 0;
    fail_reads_after = 0;
}

// Fix the file CRC after a deliberate change.
static void refresh_file_crc(void) {
    put32(file + file_size - 4u, pod_fw_crc(POD_CRC_INIT, file, file_size - 4u));
}

static const spec_t two[] = {
    {FW_PKG_CONSOLE, 0, FW_PKG_VERSION(0, 2, 0), 0x1234567u << 4, 700, 0x11},
    {FW_PKG_POD, 1, FW_PKG_VERSION(0, 5, 1), (0xABCDEF0u << 4) | 0xF, 1001, 0x5A},
};

static void test_good_package(void) {
    build(two, 2);
    fw_pkg_t pkg;
    TEST_ASSERT_EQ_INT(FW_PKG_OK, fw_pkg_open(&pkg, &rd));
    TEST_ASSERT_EQ_U32(2, pkg.count);
    const fw_pkg_entry_t *pod = fw_pkg_find(&pkg, FW_PKG_POD, 1);
    TEST_ASSERT(pod != NULL);
    TEST_ASSERT_EQ_U32(FW_PKG_VERSION(0, 5, 1), pod->version);
    TEST_ASSERT_EQ_U32((0xABCDEF0u << 4) | 0xF, pod->git_id);
    TEST_ASSERT_EQ_U32(1001, pod->length);
    TEST_ASSERT(fw_pkg_find(&pkg, FW_PKG_POD, 2) == NULL);
    TEST_ASSERT(fw_pkg_find(&pkg, FW_PKG_CONSOLE, 0) == &pkg.entry[0]);

    uint8_t b[3];
    TEST_ASSERT(fw_pkg_read(&pkg, pod, 998, b, 3));
    TEST_ASSERT_EQ_U32((uint8_t)(0x5A + 998u * 7u), b[0]);
    TEST_ASSERT(!fw_pkg_read(&pkg, pod, 999, b, 3));  // past the entry
}

static void test_header_errors(void) {
    fw_pkg_t pkg;
    build(two, 2);
    file[0] = 'X';
    TEST_ASSERT_EQ_INT(FW_PKG_ERR_MAGIC, fw_pkg_open(&pkg, &rd));
    build(two, 2);
    put32(file + 8, 2);
    TEST_ASSERT_EQ_INT(FW_PKG_ERR_FORMAT, fw_pkg_open(&pkg, &rd));
    build(two, 2);
    put32(file + 12, 0);
    TEST_ASSERT_EQ_INT(FW_PKG_ERR_ENTRIES, fw_pkg_open(&pkg, &rd));
    put32(file + 12, FW_PKG_MAX_ENTRIES + 1u);
    TEST_ASSERT_EQ_INT(FW_PKG_ERR_ENTRIES, fw_pkg_open(&pkg, &rd));
    rd.size = 20;
    TEST_ASSERT_EQ_INT(FW_PKG_ERR_SIZE, fw_pkg_open(&pkg, &rd));
}

static void test_bounds(void) {
    fw_pkg_t pkg;
    build(two, 2);
    uint8_t *e1 = file + FW_PKG_HEADER + FW_PKG_ENTRY_SIZE;
    put32(e1 + 20, 1002);  // one byte into the file CRC
    TEST_ASSERT_EQ_INT(FW_PKG_ERR_BOUNDS, fw_pkg_open(&pkg, &rd));
    TEST_ASSERT_EQ_U32(1, pkg.bad_entry);
    build(two, 2);
    put32(e1 + 16, 8);  // inside the header
    TEST_ASSERT_EQ_INT(FW_PKG_ERR_BOUNDS, fw_pkg_open(&pkg, &rd));
    build(two, 2);
    put32(e1 + 16, 0xFFFFFFF0u);  // offset + length overflows
    TEST_ASSERT_EQ_INT(FW_PKG_ERR_BOUNDS, fw_pkg_open(&pkg, &rd));
    build(two, 2);
    put32(e1 + 20, 0);
    TEST_ASSERT_EQ_INT(FW_PKG_ERR_BOUNDS, fw_pkg_open(&pkg, &rd));
}

static void test_crc_errors(void) {
    fw_pkg_t pkg;
    build(two, 2);
    file[500] ^= 0x01;  // inside entry 0's payload, file CRC not refreshed
    TEST_ASSERT_EQ_INT(FW_PKG_ERR_FILE_CRC, fw_pkg_open(&pkg, &rd));
    refresh_file_crc();  // a file CRC computed over a bad payload: the entry CRC catches it
    TEST_ASSERT_EQ_INT(FW_PKG_ERR_ENTRY_CRC, fw_pkg_open(&pkg, &rd));
    TEST_ASSERT_EQ_U32(0, pkg.bad_entry);
}

static void test_read_error(void) {
    fw_pkg_t pkg;
    build(two, 2);
    fail_reads_after = 4;
    TEST_ASSERT_EQ_INT(FW_PKG_ERR_READ, fw_pkg_open(&pkg, &rd));
}

int main(void) {
    RUN_TEST(test_good_package);
    RUN_TEST(test_header_errors);
    RUN_TEST(test_bounds);
    RUN_TEST(test_crc_errors);
    RUN_TEST(test_read_error);
    return TEST_REPORT();
}
