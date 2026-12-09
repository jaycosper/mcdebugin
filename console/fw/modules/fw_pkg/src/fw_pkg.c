#include "fw_pkg.h"

#include <stddef.h>
#include <string.h>

#include "pod_link.h"

#define CHUNK 256u

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

// CRC of n bytes from offset, read in chunks.
static bool crc_range(const fw_pkg_reader_t *rd, uint32_t offset, uint32_t n, uint32_t *crc) {
    uint8_t buf[CHUNK];
    uint32_t c = POD_CRC_INIT;
    while (n > 0u) {
        uint32_t k = n < CHUNK ? n : CHUNK;
        if (!rd->read(rd->ctx, offset, buf, k)) return false;
        c = pod_fw_crc(c, buf, k);
        offset += k;
        n -= k;
    }
    *crc = c;
    return true;
}

fw_pkg_result_t fw_pkg_open(fw_pkg_t *pkg, const fw_pkg_reader_t *rd) {
    memset(pkg, 0, sizeof *pkg);
    pkg->rd = rd;
    if (rd->size < FW_PKG_HEADER + FW_PKG_ENTRY_SIZE + 4u) return FW_PKG_ERR_SIZE;

    uint8_t h[FW_PKG_HEADER];
    if (!rd->read(rd->ctx, 0, h, sizeof h)) return FW_PKG_ERR_READ;
    if (memcmp(h, FW_PKG_MAGIC, 8) != 0) return FW_PKG_ERR_MAGIC;
    if (le32(h + 8) != FW_PKG_FORMAT) return FW_PKG_ERR_FORMAT;
    uint32_t n = le32(h + 12);
    if (n == 0u || n > FW_PKG_MAX_ENTRIES) return FW_PKG_ERR_ENTRIES;
    uint32_t table_end = FW_PKG_HEADER + n * FW_PKG_ENTRY_SIZE;
    uint32_t data_end = rd->size - 4u;  // the file CRC follows the payloads
    if (table_end > data_end) return FW_PKG_ERR_SIZE;

    for (uint32_t i = 0; i < n; i++) {
        uint8_t b[FW_PKG_ENTRY_SIZE];
        if (!rd->read(rd->ctx, FW_PKG_HEADER + i * FW_PKG_ENTRY_SIZE, b, sizeof b))
            return FW_PKG_ERR_READ;
        fw_pkg_entry_t *e = &pkg->entry[i];
        e->type = le32(b);
        e->target = le32(b + 4);
        e->version = le32(b + 8);
        e->git_id = le32(b + 12);
        e->offset = le32(b + 16);
        e->length = le32(b + 20);
        e->crc = le32(b + 24);
        if (e->length == 0u || e->offset < table_end || e->offset > data_end ||
            e->length > data_end - e->offset) {
            pkg->bad_entry = i;
            return FW_PKG_ERR_BOUNDS;
        }
    }
    pkg->count = n;

    uint8_t t[4];
    uint32_t crc;
    if (!rd->read(rd->ctx, data_end, t, 4)) return FW_PKG_ERR_READ;
    if (!crc_range(rd, 0, data_end, &crc)) return FW_PKG_ERR_READ;
    if (crc != le32(t)) return FW_PKG_ERR_FILE_CRC;

    for (uint32_t i = 0; i < n; i++) {
        if (!crc_range(rd, pkg->entry[i].offset, pkg->entry[i].length, &crc))
            return FW_PKG_ERR_READ;
        if (crc != pkg->entry[i].crc) {
            pkg->bad_entry = i;
            return FW_PKG_ERR_ENTRY_CRC;
        }
    }
    return FW_PKG_OK;
}

const fw_pkg_entry_t *fw_pkg_find(const fw_pkg_t *pkg, uint32_t type, uint32_t target) {
    for (uint32_t i = 0; i < pkg->count; i++)
        if (pkg->entry[i].type == type && pkg->entry[i].target == target) return &pkg->entry[i];
    return NULL;
}

bool fw_pkg_read(const fw_pkg_t *pkg, const fw_pkg_entry_t *e, uint32_t offset, void *buf,
                 uint32_t n) {
    if (offset > e->length || n > e->length - offset) return false;
    return pkg->rd->read(pkg->rd->ctx, e->offset + offset, buf, n);
}

const char *fw_pkg_result_str(fw_pkg_result_t r) {
    switch (r) {
        case FW_PKG_OK: return "ok";
        case FW_PKG_ERR_READ: return "read error";
        case FW_PKG_ERR_SIZE: return "file too short";
        case FW_PKG_ERR_MAGIC: return "not an update package";
        case FW_PKG_ERR_FORMAT: return "unknown package format";
        case FW_PKG_ERR_ENTRIES: return "bad entry count";
        case FW_PKG_ERR_BOUNDS: return "entry outside the file";
        case FW_PKG_ERR_FILE_CRC: return "file CRC error";
        case FW_PKG_ERR_ENTRY_CRC: return "entry CRC error";
    }
    return "?";
}
