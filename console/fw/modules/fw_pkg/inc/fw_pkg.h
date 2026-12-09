// Field update package MCDEBUG.UPD (pod/docs/fw-update.md §4): reader and checks.
//
// The file holds a header, a table of 32-byte entries (console firmware, pod images) and their
// payloads, then a CRC-32/MPEG-2 of everything before it. All integers are little-endian; all CRCs
// are byte-wise, each byte MSB first (pod_fw_crc() in pod_link.h), so an entry's CRC for a pod
// image is the one FW_CRC and FW_COMMIT use.
//
// The file is reached only through fw_pkg_reader_t (microSD on target, a host file in tests and
// the simulator); nothing is buffered beyond one chunk. fw_pkg_open() checks the whole package,
// including every payload CRC, before anything is changed: a package that opens is complete.
// tools/make_update_pkg.py writes packages.
#ifndef FW_PKG_H
#define FW_PKG_H

#include <stdbool.h>
#include <stdint.h>

#define FW_PKG_NAME        "MCDEBUG.UPD"
#define FW_PKG_MAGIC       "MCDUPD01"
#define FW_PKG_FORMAT      1u
#define FW_PKG_HEADER      16u  // magic, format version, entry count
#define FW_PKG_ENTRY_SIZE  32u
#define FW_PKG_MAX_ENTRIES 8u

// Entry types
#define FW_PKG_CONSOLE 1u  // STM32 binary; target = board id (0 = current console)
#define FW_PKG_POD     2u  // pod application image; target = pod type (GET_STATUS w0 [7:0])

// Version word: major << 16 | minor << 8 | patch (GET_STATUS w0 has major [15:8], minor [23:16],
// patch [31:24])
#define FW_PKG_VERSION(maj, min, pat) \
    (((uint32_t)(maj) << 16) | ((uint32_t)(min) << 8) | (uint32_t)(pat))

typedef struct {
    void *ctx;
    uint32_t size;  // file size in bytes
    // Read n bytes at offset into buf; false on a read error.
    bool (*read)(void *ctx, uint32_t offset, void *buf, uint32_t n);
} fw_pkg_reader_t;

typedef struct {
    uint32_t type;
    uint32_t target;
    uint32_t version;
    uint32_t git_id;  // hash << 4 | state (GET_STATUS w1 layout)
    uint32_t offset;
    uint32_t length;
    uint32_t crc;
} fw_pkg_entry_t;

typedef enum {
    FW_PKG_OK = 0,
    FW_PKG_ERR_READ,       // the reader failed
    FW_PKG_ERR_SIZE,       // shorter than a header, table and CRC
    FW_PKG_ERR_MAGIC,      // not "MCDUPD01"
    FW_PKG_ERR_FORMAT,     // unknown format version
    FW_PKG_ERR_ENTRIES,    // 0 or more than FW_PKG_MAX_ENTRIES entries
    FW_PKG_ERR_BOUNDS,     // an entry's payload is empty or outside the payload area
    FW_PKG_ERR_FILE_CRC,   // the file CRC does not match
    FW_PKG_ERR_ENTRY_CRC,  // an entry's payload CRC does not match
} fw_pkg_result_t;

typedef struct {
    const fw_pkg_reader_t *rd;
    uint32_t count;
    fw_pkg_entry_t entry[FW_PKG_MAX_ENTRIES];
    uint32_t bad_entry;  // FW_PKG_ERR_BOUNDS / _ENTRY_CRC: index of the entry
} fw_pkg_t;

// Read and check the package: header, table, file CRC, every entry's payload CRC.
fw_pkg_result_t fw_pkg_open(fw_pkg_t *pkg, const fw_pkg_reader_t *rd);

// First entry of a type and target, or NULL.
const fw_pkg_entry_t *fw_pkg_find(const fw_pkg_t *pkg, uint32_t type, uint32_t target);

// Read n bytes of an entry's payload from offset; false if out of range or the reader failed.
bool fw_pkg_read(const fw_pkg_t *pkg, const fw_pkg_entry_t *e, uint32_t offset, void *buf,
                 uint32_t n);

const char *fw_pkg_result_str(fw_pkg_result_t r);

#endif  // FW_PKG_H
