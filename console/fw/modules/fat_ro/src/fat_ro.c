#include "fat_ro.h"

#include <string.h>

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static fat_result_t load(fat_t *fs, uint32_t lba) {
    if (fs->buf_valid && fs->buf_lba == lba) return FAT_OK;
    fs->buf_valid = false;
    if (!fs->blk->read(fs->blk->ctx, lba, fs->buf, 1)) return FAT_ERR_IO;
    fs->buf_lba = lba;
    fs->buf_valid = true;
    return FAT_OK;
}

// A FAT boot sector (volume boot record)?
static bool is_vbr(const uint8_t *b) {
    uint8_t spc = b[13];
    return (b[0] == 0xEBu || b[0] == 0xE9u) && le16(b + 11) == FAT_SECTOR && spc != 0u &&
           (spc & (spc - 1u)) == 0u && le16(b + 14) != 0u && (b[16] == 1u || b[16] == 2u) &&
           b[510] == 0x55u && b[511] == 0xAAu;
}

static fat_result_t mount_vbr(fat_t *fs, uint32_t lba) {
    fat_result_t r = load(fs, lba);
    if (r != FAT_OK) return r;
    const uint8_t *b = fs->buf;
    if (!is_vbr(b)) return FAT_ERR_NO_FS;
    uint32_t reserved = le16(b + 14);
    uint32_t nfats = b[16];
    uint32_t root_entries = le16(b + 17);
    uint32_t total = le16(b + 19) ? le16(b + 19) : le32(b + 32);
    uint32_t fat_size = le16(b + 22) ? le16(b + 22) : le32(b + 36);
    if (total == 0u || fat_size == 0u) return FAT_ERR_NO_FS;
    uint32_t root_sectors = (root_entries * 32u + FAT_SECTOR - 1u) / FAT_SECTOR;
    uint32_t meta = reserved + nfats * fat_size + root_sectors;
    if (meta >= total) return FAT_ERR_NO_FS;
    uint32_t clusters = (total - meta) / b[13];
    fs->sec_per_clus = b[13];
    fs->vol_lba = lba;
    fs->vol_sectors = total;
    fs->fat_lba = lba + reserved;
    fs->root_lba = fs->fat_lba + nfats * fat_size;
    fs->root_sectors = root_sectors;
    fs->data_lba = fs->root_lba + root_sectors;
    fs->clusters = clusters;
    if (clusters < 4085u) return FAT_ERR_NO_FS;  // FAT12
    if (clusters < 65525u) {
        if (root_entries == 0u) return FAT_ERR_NO_FS;
        fs->type = 16;
        fs->root_cluster = 0;
    } else {
        if (root_entries != 0u) return FAT_ERR_NO_FS;
        fs->type = 32;
        fs->root_cluster = le32(b + 44);
        if (fs->root_cluster < 2u || fs->root_cluster >= clusters + 2u) return FAT_ERR_NO_FS;
    }
    // Only the first FAT's size matters for reading; make sure it covers every cluster.
    uint32_t need = (clusters + 2u) * (fs->type / 8u);
    if ((uint64_t)fat_size * FAT_SECTOR < need) return FAT_ERR_NO_FS;
    return FAT_OK;
}

fat_result_t fat_mount(fat_t *fs, const fat_blk_t *blk) {
    memset(fs, 0, sizeof *fs);
    fs->blk = blk;
    fat_result_t r = load(fs, 0);
    if (r != FAT_OK) return r;
    if (is_vbr(fs->buf)) return mount_vbr(fs, 0);  // whole card, no partition table
    if (fs->buf[510] != 0x55u || fs->buf[511] != 0xAAu) return FAT_ERR_NO_FS;
    uint32_t starts[4];
    unsigned n = 0;
    for (unsigned i = 0; i < 4u; i++) {
        const uint8_t *e = fs->buf + 446u + 16u * i;
        uint8_t t = e[4];
        if ((t == 0x04u || t == 0x06u || t == 0x0Eu || t == 0x0Bu || t == 0x0Cu) && le32(e + 8))
            starts[n++] = le32(e + 8);
    }
    for (unsigned i = 0; i < n; i++) {
        r = mount_vbr(fs, starts[i]);
        if (r != FAT_ERR_NO_FS) return r;
    }
    return FAT_ERR_NO_FS;
}

// Next cluster in the chain; 0 at the end of the chain, 1 for a bad entry.
static fat_result_t next_cluster(fat_t *fs, uint32_t c, uint32_t *next) {
    uint32_t off = c * (fs->type / 8u);
    fat_result_t r = load(fs, fs->fat_lba + off / FAT_SECTOR);
    if (r != FAT_OK) return r;
    const uint8_t *p = fs->buf + off % FAT_SECTOR;
    uint32_t v = fs->type == 16 ? le16(p) : (le32(p) & 0x0FFFFFFFu);
    uint32_t eoc = fs->type == 16 ? 0xFFF8u : 0x0FFFFFF8u;
    if (v >= eoc) {
        *next = 0;
    } else if (v < 2u || v >= fs->clusters + 2u) {
        return FAT_ERR_CORRUPT;
    } else {
        *next = v;
    }
    return FAT_OK;
}

static uint32_t cluster_lba(const fat_t *fs, uint32_t c) {
    return fs->data_lba + (c - 2u) * fs->sec_per_clus;
}

// "mcdebug.upd" -> "MCDEBUG UPD"
static bool to_83(const char *name, char out[11]) {
    memset(out, ' ', 11);
    unsigned i = 0, limit = 8;
    for (const char *p = name; *p; p++) {
        char c = *p;
        if (c == '.') {
            if (limit == 11u) return false;
            i = 8;
            limit = 11;
            continue;
        }
        if (i >= limit) return false;
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        out[i++] = c;
    }
    return out[0] != ' ';
}

// Look for the name in one directory sector; *end on the end-of-directory marker.
static bool match_in(const uint8_t *s, const char name[11], fat_file_t *f, bool *end) {
    for (unsigned i = 0; i < FAT_SECTOR; i += 32u) {
        const uint8_t *d = s + i;
        if (d[0] == 0x00u) {
            *end = true;
            return false;
        }
        if (d[0] == 0xE5u || (d[11] & 0x0Fu) == 0x0Fu || (d[11] & 0x18u) != 0u) continue;
        if (memcmp(d, name, 11) == 0) {
            f->first_cluster = ((uint32_t)le16(d + 20) << 16) | le16(d + 26);
            f->size = le32(d + 28);
            return true;
        }
    }
    return false;
}

fat_result_t fat_open(fat_t *fs, const char *name, fat_file_t *f) {
    char n83[11];
    if (!to_83(name, n83)) return FAT_ERR_NOT_FOUND;
    memset(f, 0, sizeof *f);
    f->fs = fs;
    bool end = false, found = false;
    fat_result_t r;
    if (fs->type == 16) {
        for (uint32_t s = 0; s < fs->root_sectors && !found && !end; s++) {
            if ((r = load(fs, fs->root_lba + s)) != FAT_OK) return r;
            found = match_in(fs->buf, n83, f, &end);
        }
    } else {
        uint32_t c = fs->root_cluster;
        for (uint32_t guard = 0; c != 0u && !found && !end; guard++) {
            if (guard > fs->clusters) return FAT_ERR_CORRUPT;  // a loop in the chain
            for (uint32_t s = 0; s < fs->sec_per_clus && !found && !end; s++) {
                if ((r = load(fs, cluster_lba(fs, c) + s)) != FAT_OK) return r;
                found = match_in(fs->buf, n83, f, &end);
            }
            if (!found && !end && (r = next_cluster(fs, c, &c)) != FAT_OK) return r;
        }
    }
    if (!found) return FAT_ERR_NOT_FOUND;
    if (f->size != 0u && (f->first_cluster < 2u || f->first_cluster >= fs->clusters + 2u))
        return FAT_ERR_CORRUPT;
    f->cur_cluster = f->first_cluster;
    f->cur_index = 0;
    return FAT_OK;
}

fat_result_t fat_read(fat_file_t *f, uint32_t off, void *buf, uint32_t n) {
    fat_t *fs = f->fs;
    if (off > f->size || n > f->size - off) return FAT_ERR_RANGE;
    const uint32_t cbytes = (uint32_t)fs->sec_per_clus * FAT_SECTOR;
    uint8_t *out = buf;
    fat_result_t r;
    while (n > 0u) {
        uint32_t index = off / cbytes;
        if (index < f->cur_index) {  // backwards: from the start of the chain
            f->cur_cluster = f->first_cluster;
            f->cur_index = 0;
        }
        while (f->cur_index < index) {
            uint32_t nx;
            if ((r = next_cluster(fs, f->cur_cluster, &nx)) != FAT_OK) return r;
            if (nx == 0u) return FAT_ERR_CORRUPT;  // chain shorter than the file
            f->cur_cluster = nx;
            f->cur_index++;
        }
        uint32_t in_clus = off % cbytes;
        uint32_t lba = cluster_lba(fs, f->cur_cluster) + in_clus / FAT_SECTOR;
        uint32_t in_sec = in_clus % FAT_SECTOR;
        if (in_sec == 0u && n >= FAT_SECTOR) {
            // whole sectors straight into the caller's buffer, up to the end of the cluster
            uint32_t count = n / FAT_SECTOR;
            uint32_t left = (cbytes - in_clus) / FAT_SECTOR;
            if (count > left) count = left;
            if (!fs->blk->read(fs->blk->ctx, lba, out, count)) return FAT_ERR_IO;
            uint32_t got = count * FAT_SECTOR;
            out += got;
            off += got;
            n -= got;
        } else {
            if ((r = load(fs, lba)) != FAT_OK) return r;
            uint32_t m = FAT_SECTOR - in_sec;
            if (m > n) m = n;
            memcpy(out, fs->buf + in_sec, m);
            out += m;
            off += m;
            n -= m;
        }
    }
    return FAT_OK;
}

const char *fat_result_str(fat_result_t r) {
    switch (r) {
        case FAT_OK: return "ok";
        case FAT_ERR_IO: return "card read error";
        case FAT_ERR_NO_FS: return "no FAT16/FAT32 file system (exFAT? reformat FAT32)";
        case FAT_ERR_NOT_FOUND: return "file not found";
        case FAT_ERR_CORRUPT: return "file system damaged";
        case FAT_ERR_RANGE: return "read past end of file";
    }
    return "?";
}
