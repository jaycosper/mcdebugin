// fat_ro against FAT16/FAT32 images built here (BPB as mkfs.fat writes it) and, if mkfs.fat was
// found at configure time, images formatted by mkfs.fat itself. Files are added by a small writer
// that reads the geometry back from the BPB, with deliberately fragmented cluster chains.
#define _POSIX_C_SOURCE 200809L  // mkstemp

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fat_ro.h"
#include "mcd_test.h"

static uint8_t *img;
static uint32_t img_sectors;
static uint32_t reads, fail_reads_from;  // fail every read once reads >= this (0 = never)

static bool blk_read(void *ctx, uint32_t lba, void *buf, uint32_t count) {
    (void)ctx;
    reads++;
    if (fail_reads_from && reads >= fail_reads_from) return false;
    if (lba > img_sectors || count > img_sectors - lba) return false;
    memcpy(buf, img + (size_t)lba * FAT_SECTOR, (size_t)count * FAT_SECTOR);
    return true;
}
static const fat_blk_t blk = {NULL, blk_read};

static void put16(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}
static void put32(uint8_t *p, uint32_t v) {
    put16(p, v);
    put16(p + 2, v >> 16);
}
static uint32_t get16(const uint8_t *p) { return (uint32_t)(p[0] | (p[1] << 8)); }
static uint32_t get32(const uint8_t *p) { return get16(p) | (get16(p + 2) << 16); }

static void new_image(uint32_t sectors) {
    free(img);
    img = calloc(sectors, FAT_SECTOR);
    img_sectors = sectors;
    reads = 0;
    fail_reads_from = 0;
}

// Format a volume at vol (sectors long) like mkfs.fat: FAT16 with 512 root entries, or FAT32
// with the root directory in cluster 2.
static void format(uint32_t vol, uint32_t sectors, int type, uint8_t spc) {
    uint8_t *b = img + (size_t)vol * FAT_SECTOR;
    uint32_t reserved = type == 32 ? 32u : 4u, nfats = 2, root_ent = type == 32 ? 0u : 512u;
    uint32_t root_sec = root_ent * 32u / FAT_SECTOR;
    // FAT size: enough entries for every cluster (a slight over-estimate, as mkfs.fat does)
    uint32_t clus = (sectors - reserved - root_sec) / spc;
    uint32_t fat_size = (clus + 2u) * (uint32_t)(type / 8) / FAT_SECTOR + 1u;
    b[0] = 0xEB;
    b[1] = 0x3C;
    b[2] = 0x90;
    memcpy(b + 3, "mkfs.fat", 8);
    put16(b + 11, FAT_SECTOR);
    b[13] = spc;
    put16(b + 14, reserved);
    b[16] = (uint8_t)nfats;
    put16(b + 17, root_ent);
    if (sectors < 65536u && type == 16) {
        put16(b + 19, sectors);
    } else {
        put32(b + 32, sectors);
    }
    b[21] = 0xF8;
    if (type == 16) {
        put16(b + 22, fat_size);
    } else {
        put32(b + 36, fat_size);
        put32(b + 44, 2);  // root cluster
    }
    b[510] = 0x55;
    b[511] = 0xAA;
    // FAT[0], FAT[1]; FAT32: root directory cluster 2 = end of chain
    for (uint32_t f = 0; f < nfats; f++) {
        uint8_t *fat = img + (size_t)(vol + reserved + f * fat_size) * FAT_SECTOR;
        if (type == 16) {
            put16(fat, 0xFFF8);
            put16(fat + 2, 0xFFFF);
        } else {
            put32(fat, 0x0FFFFFF8);
            put32(fat + 4, 0x0FFFFFFF);
            put32(fat + 8, 0x0FFFFFFF);
        }
    }
}

static void mbr(uint32_t start, uint32_t sectors, uint8_t type) {
    uint8_t *e = img + 446;
    e[4] = type;
    put32(e + 8, start);
    put32(e + 12, sectors);
    img[0] = 0xFA;  // not a jump: a partition table, not a boot sector
    img[510] = 0x55;
    img[511] = 0xAA;
}

// ---- Writer: geometry from the BPB ----

typedef struct {
    uint32_t vol, reserved, nfats, fat_size, root_ent, spc, root_lba, data_lba, root_cluster;
    int type;
    uint32_t next_free;  // allocator
} geo_t;

static geo_t geo(uint32_t vol) {
    const uint8_t *b = img + (size_t)vol * FAT_SECTOR;
    geo_t g = {0};
    g.vol = vol;
    g.spc = b[13];
    g.reserved = get16(b + 14);
    g.nfats = b[16];
    g.root_ent = get16(b + 17);
    g.fat_size = get16(b + 22) ? get16(b + 22) : get32(b + 36);
    g.type = g.root_ent ? 16 : 32;
    g.root_lba = vol + g.reserved + g.nfats * g.fat_size;
    g.data_lba = g.root_lba + g.root_ent * 32u / FAT_SECTOR;
    g.root_cluster = g.type == 32 ? get32(b + 44) : 0u;
    g.next_free = g.type == 32 ? g.root_cluster + 1u : 2u;
    return g;
}

static void set_fat(const geo_t *g, uint32_t c, uint32_t v) {
    for (uint32_t f = 0; f < g->nfats; f++) {
        uint8_t *fat = img + (size_t)(g->vol + g->reserved + f * g->fat_size) * FAT_SECTOR;
        if (g->type == 16) {
            put16(fat + c * 2u, v);
        } else {
            put32(fat + c * 4u, v);
        }
    }
}
static uint32_t get_fat(const geo_t *g, uint32_t c) {
    const uint8_t *fat = img + (size_t)(g->vol + g->reserved) * FAT_SECTOR;
    return g->type == 16 ? get16(fat + c * 2u) : (get32(fat + c * 4u) & 0x0FFFFFFFu);
}
static uint8_t *cluster(const geo_t *g, uint32_t c) {
    return img + (size_t)(g->data_lba + (c - 2u) * g->spc) * FAT_SECTOR;
}
static uint32_t eoc(const geo_t *g) { return g->type == 16 ? 0xFFFFu : 0x0FFFFFFFu; }

// Directory entry slot i of the root directory (FAT32: grows the root chain as needed).
static uint8_t *dir_slot(geo_t *g, uint32_t i) {
    if (g->type == 16) return img + (size_t)g->root_lba * FAT_SECTOR + i * 32u;
    uint32_t per = g->spc * FAT_SECTOR / 32u, c = g->root_cluster;
    for (uint32_t k = 0; k < i / per; k++) {
        uint32_t nx = get_fat(g, c);
        if (nx >= 0x0FFFFFF8u) {
            nx = g->next_free++;
            set_fat(g, c, nx);
            set_fat(g, nx, eoc(g));
        }
        c = nx;
    }
    return cluster(g, c) + (i % per) * 32u;
}

static void dir_entry(geo_t *g, uint32_t slot, const char n83[11], uint8_t attr, uint32_t first,
                      uint32_t size) {
    uint8_t *d = dir_slot(g, slot);
    memset(d, 0, 32);
    memcpy(d, n83, 11);
    d[11] = attr;
    put16(d + 20, first >> 16);
    put16(d + 26, first & 0xFFFFu);
    put32(d + 28, size);
}

// Add a file at slot; every 'stride'-th free cluster is used (the others are skipped, then
// used by nobody), so the chain is fragmented. Returns the first cluster.
static uint32_t add_file(geo_t *g, uint32_t slot, const char n83[11], const uint8_t *data,
                         uint32_t len, uint32_t stride) {
    uint32_t cb = g->spc * FAT_SECTOR, first = 0, prev = 0;
    for (uint32_t off = 0; off < len; off += cb) {
        uint32_t c = g->next_free;
        g->next_free += stride;
        if (prev) {
            set_fat(g, prev, c);
        } else {
            first = c;
        }
        set_fat(g, c, eoc(g));
        memcpy(cluster(g, c), data + off, len - off < cb ? len - off : cb);
        prev = c;
    }
    dir_entry(g, slot, n83, 0x20, first, len);
    return first;
}

// ---- Tests ----

#define DATA_LEN 70001u
static uint8_t data[DATA_LEN];
static uint8_t got[DATA_LEN];

static void fill_data(void) {
    for (uint32_t i = 0; i < DATA_LEN; i++) data[i] = (uint8_t)(i * 7u + (i >> 8) + 1u);
}

static void check_reads(fat_file_t *f) {
    TEST_ASSERT_EQ_U32(DATA_LEN, f->size);
    memset(got, 0, sizeof got);
    TEST_ASSERT_EQ_INT(FAT_OK, fat_read(f, 0, got, DATA_LEN));
    TEST_ASSERT_EQ_MEM(data, got, DATA_LEN);
    // unaligned pieces, forwards and backwards
    static const uint32_t offs[][2] = {{65000, 5001},     {3, 1000}, {511, 2},  {2047, 4100},
                                       {DATA_LEN - 1, 1}, {0, 1},    {40000, 0}};
    for (unsigned i = 0; i < sizeof offs / sizeof offs[0]; i++) {
        memset(got, 0, offs[i][1] + 1u);
        TEST_ASSERT_EQ_INT(FAT_OK, fat_read(f, offs[i][0], got, offs[i][1]));
        TEST_ASSERT_EQ_MEM(data + offs[i][0], got, offs[i][1]);
    }
    TEST_ASSERT_EQ_INT(FAT_ERR_RANGE, fat_read(f, DATA_LEN - 1u, got, 2));
    TEST_ASSERT_EQ_INT(FAT_ERR_RANGE, fat_read(f, DATA_LEN + 1u, got, 0));
}

static void test_fat16_superfloppy(void) {
    new_image(32768);  // 16 MB
    format(0, 32768, 16, 4);
    geo_t g = geo(0);
    fill_data();
    static uint8_t other[9000];
    memset(other, 0x77, sizeof other);
    dir_entry(&g, 0, "VOLUME     ", 0x08, 0, 0);  // volume label
    dir_entry(&g, 1, "SUBDIR     ", 0x10, 0, 0);  // a directory of the same kind of name
    add_file(&g, 2, "OTHER   BIN", other, sizeof other, 1);
    uint8_t *del = dir_slot(&g, 3);
    dir_entry(&g, 3, "MCDEBUG UPD", 0x20, 2, 5);  // deleted entry with our name
    del[0] = 0xE5;
    add_file(&g, 4, "MCDEBUG UPD", data, DATA_LEN, 3);  // fragmented: every 3rd cluster
    fat_t fs;
    TEST_ASSERT_EQ_INT(FAT_OK, fat_mount(&fs, &blk));
    TEST_ASSERT_EQ_U32(16, fs.type);
    fat_file_t f;
    TEST_ASSERT_EQ_INT(FAT_OK, fat_open(&fs, "mcdebug.upd", &f));  // case-insensitive
    check_reads(&f);
    TEST_ASSERT_EQ_INT(FAT_ERR_NOT_FOUND, fat_open(&fs, "SUBDIR", &f));
    TEST_ASSERT_EQ_INT(FAT_ERR_NOT_FOUND, fat_open(&fs, "NOPE.UPD", &f));
    TEST_ASSERT_EQ_INT(FAT_ERR_NOT_FOUND, fat_open(&fs, "TOOLONGNAME.UPD", &f));
    TEST_ASSERT_EQ_INT(FAT_OK, fat_open(&fs, "OTHER.BIN", &f));
    TEST_ASSERT_EQ_INT(FAT_OK, fat_read(&f, 0, got, sizeof other));
    TEST_ASSERT_EQ_MEM(other, got, sizeof other);
}

static void test_fat32_mbr_long_root(void) {
    const uint32_t start = 2048, vol = 69000;
    new_image(start + vol);
    format(start, vol, 32, 1);
    mbr(start, vol, 0x0C);
    geo_t g = geo(start);
    fill_data();
    // 40 entries before ours (LFN pieces and deleted ones): the root needs 3 clusters
    for (uint32_t i = 0; i < 40; i++) {
        uint8_t *d = dir_slot(&g, i);
        memset(d, 0, 32);
        memcpy(d, "JUNK    TXT", 11);
        d[0] = (i % 2u) ? 0xE5 : 0x41;
        d[11] = (i % 2u) ? 0x20 : 0x0F;
    }
    add_file(&g, 40, "MCDEBUG UPD", data, DATA_LEN, 2);
    fat_t fs;
    TEST_ASSERT_EQ_INT(FAT_OK, fat_mount(&fs, &blk));
    TEST_ASSERT_EQ_U32(32, fs.type);
    TEST_ASSERT_EQ_U32(start, fs.vol_lba);
    fat_file_t f;
    TEST_ASSERT_EQ_INT(FAT_OK, fat_open(&fs, "MCDEBUG.UPD", &f));
    check_reads(&f);
}

static void test_no_fs_and_errors(void) {
    fat_t fs;
    new_image(1024);
    TEST_ASSERT_EQ_INT(FAT_ERR_NO_FS, fat_mount(&fs, &blk));  // blank card
    memcpy(img + 3, "EXFAT   ", 8);
    img[0] = 0xEB;
    img[510] = 0x55;
    img[511] = 0xAA;
    TEST_ASSERT_EQ_INT(FAT_ERR_NO_FS, fat_mount(&fs, &blk));  // exFAT: bytes/sector field 0
    new_image(8192);
    format(0, 8192, 16, 4);  // ~2000 clusters: FAT12 territory
    TEST_ASSERT_EQ_INT(FAT_ERR_NO_FS, fat_mount(&fs, &blk));
    new_image(16);
    fail_reads_from = 1;
    TEST_ASSERT_EQ_INT(FAT_ERR_IO, fat_mount(&fs, &blk));

    // damaged chains
    new_image(32768);
    format(0, 32768, 16, 4);
    geo_t g = geo(0);
    fill_data();
    uint32_t first = add_file(&g, 0, "MCDEBUG UPD", data, DATA_LEN, 1);
    TEST_ASSERT_EQ_INT(FAT_OK, fat_mount(&fs, &blk));
    fat_file_t f;
    TEST_ASSERT_EQ_INT(FAT_OK, fat_open(&fs, "MCDEBUG.UPD", &f));
    set_fat(&g, first + 3u, 1);  // bad entry
    fs.buf_valid = false;
    TEST_ASSERT_EQ_INT(FAT_ERR_CORRUPT, fat_read(&f, 0, got, DATA_LEN));
    set_fat(&g, first + 3u, eoc(&g));  // chain shorter than the size
    fs.buf_valid = false;
    TEST_ASSERT_EQ_INT(FAT_ERR_CORRUPT, fat_read(&f, 0, got, DATA_LEN));
    TEST_ASSERT_EQ_INT(FAT_OK, fat_read(&f, 0, got, 4u * 2048u));  // the part before is fine
    fail_reads_from = reads + 1u;
    TEST_ASSERT_EQ_INT(FAT_ERR_IO, fat_read(&f, 5000, got, 100));
}

#ifdef MKFS_FAT
// Format with mkfs.fat, then add the file with the writer above.
static void mkfs_case(int type, uint32_t kib) {
    char path[] = "/tmp/fat_ro_XXXXXX";
    int fd = mkstemp(path);
    TEST_ASSERT(fd >= 0);
    char cmd[256];
    snprintf(cmd, sizeof cmd, "rm -f %s && %s -C -F %d -S 512 %s %u >/dev/null 2>&1", path,
             MKFS_FAT, type, path, (unsigned)kib);
    int rc = system(cmd);
    TEST_ASSERT_EQ_INT(0, rc);
    new_image(kib * 2u);
    FILE *fp = fopen(path, "rb");
    TEST_ASSERT(fp != NULL);
    if (fp == NULL) return;
    TEST_ASSERT_EQ_U32(kib * 1024u, (uint32_t)fread(img, 1, (size_t)kib * 1024u, fp));
    fclose(fp);
    remove(path);
    geo_t g = geo(0);
    fill_data();
    add_file(&g, 0, "MCDEBUG UPD", data, DATA_LEN, 2);
    fat_t fs;
    TEST_ASSERT_EQ_INT(FAT_OK, fat_mount(&fs, &blk));
    TEST_ASSERT_EQ_U32((uint32_t)type, fs.type);
    fat_file_t f;
    TEST_ASSERT_EQ_INT(FAT_OK, fat_open(&fs, "MCDEBUG.UPD", &f));
    check_reads(&f);
}

static void test_mkfs_fat(void) {
    mkfs_case(16, 32768);
    mkfs_case(32, 40960);
}
#endif

int main(void) {
    RUN_TEST(test_fat16_superfloppy);
    RUN_TEST(test_fat32_mbr_long_root);
    RUN_TEST(test_no_fs_and_errors);
#ifdef MKFS_FAT
    RUN_TEST(test_mkfs_fat);
#else
    printf("mkfs.fat not found: formatted-image tests skipped\n");
#endif
    free(img);
    return TEST_REPORT();
}
