// Read-only FAT16/FAT32 for the microSD card: finds a file in the root directory by its 8.3 name
// and reads it at any offset. Enough for the field update package (MCDEBUG.UPD); no writing, no
// long names (an 8.3 name is matched case-insensitively), no subdirectories, no exFAT (SDXC cards
// come formatted exFAT: reformat them FAT32).
//
// Volume: a partition from the MBR (the first FAT partition) or a whole-card ("superfloppy")
// file system. 512-byte sectors only (all SD cards).
#ifndef FAT_RO_H
#define FAT_RO_H

#include <stdbool.h>
#include <stdint.h>

#define FAT_SECTOR 512u

typedef struct {
    void *ctx;
    // Read count 512-byte sectors starting at lba.
    bool (*read)(void *ctx, uint32_t lba, void *buf, uint32_t count);
} fat_blk_t;

typedef enum {
    FAT_OK = 0,
    FAT_ERR_IO,         // block read failed
    FAT_ERR_NO_FS,      // no FAT16/FAT32 volume (unformatted, exFAT, FAT12, NTFS)
    FAT_ERR_NOT_FOUND,  // no such file in the root directory
    FAT_ERR_CORRUPT,    // bad cluster chain or a file shorter than its chain says
    FAT_ERR_RANGE,      // read past the end of the file
} fat_result_t;

typedef struct {
    const fat_blk_t *blk;
    uint8_t type;  // 16 or 32
    uint8_t sec_per_clus;
    uint32_t vol_lba;  // first sector of the volume
    uint32_t fat_lba;
    uint32_t data_lba;  // cluster 2
    uint32_t root_lba;  // FAT16: fixed root directory
    uint32_t root_sectors;
    uint32_t root_cluster;  // FAT32
    uint32_t clusters;      // data clusters (2 .. clusters + 1)
    uint32_t vol_sectors;
    uint8_t buf[FAT_SECTOR];  // one cached sector
    uint32_t buf_lba;
    bool buf_valid;
} fat_t;

typedef struct {
    fat_t *fs;
    uint32_t first_cluster;
    uint32_t size;
    uint32_t cur_cluster;  // cluster holding byte cur_index * cluster size
    uint32_t cur_index;
} fat_file_t;

fat_result_t fat_mount(fat_t *fs, const fat_blk_t *blk);

// name: "MCDEBUG.UPD" style 8.3 name.
fat_result_t fat_open(fat_t *fs, const char *name, fat_file_t *f);

// Read n bytes at off (off + n <= size).
fat_result_t fat_read(fat_file_t *f, uint32_t off, void *buf, uint32_t n);

const char *fat_result_str(fat_result_t r);

#endif  // FAT_RO_H
