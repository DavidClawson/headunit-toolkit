/*
 * fat32w.h: write one new file to a FAT32 volume, safely. Pure C over block
 * callbacks (512-byte sectors), so the same code runs on the unit (a USB stick)
 * and on the host (an image file, test/fat32w_host.c).
 *
 * Only adds: picks a name PREFIXnn.BIN not already in the root folder, finds
 * one contiguous run of free clusters, writes the data, reads it back and
 * checks it, then links the clusters in every FAT copy and writes the folder
 * entry last. A power cut before the last step leaves no file and nothing else
 * changed (at worst clusters a disk check reclaims). Existing files are never
 * written. exFAT, FAT16 and non-512-byte sectors are refused.
 */
#pragma once
#include <stdint.h>

struct fat_dev {
	int (*read)(void *ctx, uint32_t lba, void *buf, unsigned count);    /* 0 ok */
	int (*write)(void *ctx, uint32_t lba, const void *buf, unsigned count);
	void *ctx;
	uint32_t sectors;                                   /* device size, 0 = unknown */
};

/* the data: fill buf with `n` bytes from offset `off` of the source; 0 ok */
typedef int (*fat_src)(void *ctx, uint32_t off, void *buf, unsigned n);
/* progress: phase 0 writing, 1 checking; done/total bytes */
typedef void (*fat_progress)(int phase, uint32_t done, uint32_t total);

enum {
	FAT_OK = 0, FAT_EIO = -1, FAT_ENOFS = -2, FAT_EEXFAT = -3, FAT_ENOT32 = -4, FAT_ESECTOR = -5,
	FAT_ENAMES = -6, FAT_EDIRFULL = -7, FAT_ENOSPACE = -8, FAT_ESRC = -9, FAT_EVERIFY = -10,
};
const char *fat_err(int e);

/* name: PREFIX is 1..6 upper-case characters; the chosen 8.3 name ("FLASH00.BIN")
   lands in name_out (13 bytes). crc_out: CRC-32 of the data as read back. */
int fat_write_new(const struct fat_dev *d, const char *prefix, uint32_t size,
                  fat_src src, void *src_ctx, fat_progress progress,
                  char name_out[13], uint32_t *crc_out);
