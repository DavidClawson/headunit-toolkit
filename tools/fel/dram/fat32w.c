/* fat32w.c: see fat32w.h. */
#include "fat32w.h"
#ifdef HOST
#include <string.h>
#else
#include "lib.h"
#endif
static int eq(const void *a, const void *b, unsigned n)
{
	const uint8_t *x = a, *y = b;
	while (n--) if (*x++ != *y++) return 0;
	return 1;
}

#define CHUNK_SECTORS 128                       /* 64 KB per device transfer */
static uint8_t buf[CHUNK_SECTORS * 512] __attribute__((aligned(8)));
static uint8_t chk[CHUNK_SECTORS * 512] __attribute__((aligned(8)));
static uint8_t sec[512] __attribute__((aligned(8)));

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void put16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

static uint32_t crc32_upd(uint32_t c, const uint8_t *p, unsigned n)
{
	c = ~c;
	while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = c >> 1 ^ (0xEDB88320u & -(c & 1)); }
	return ~c;
}

const char *fat_err(int e)
{
	switch (e) {
	case FAT_OK: return "ok";
	case FAT_EIO: return "the stick didn't read or write";
	case FAT_ENOFS: return "no FAT32 volume on the stick";
	case FAT_EEXFAT: return "the stick is exFAT: format it FAT32";
	case FAT_ENOT32: return "the stick is FAT12/16: format it FAT32";
	case FAT_ESECTOR: return "the stick's sectors aren't 512 bytes";
	case FAT_ENAMES: return "100 backups already on the stick";
	case FAT_EDIRFULL: return "the stick's top folder is full";
	case FAT_ENOSPACE: return "not enough free space in one piece on the stick";
	case FAT_ESRC: return "the flash didn't read";
	case FAT_EVERIFY: return "the copy read back different: the stick may be failing";
	}
	return "unknown error";
}

struct vol {
	const struct fat_dev *d;
	uint32_t base, spc, rsvd, nfats, fatsz, root, fsinfo, data, nclus;
};

static int rd(const struct vol *v, uint32_t lba, void *b, unsigned n) { return v->d->read(v->d->ctx, v->base + lba, b, n) ? FAT_EIO : 0; }
static int wr(const struct vol *v, uint32_t lba, const void *b, unsigned n) { return v->d->write(v->d->ctx, v->base + lba, b, n) ? FAT_EIO : 0; }

/* a FAT32 boot sector at `base`? fills v; 1 yes, else 0 (or a FAT_E code for the clear cases) */
static int vbr(struct vol *v, const uint8_t *s, uint32_t base)
{
	if (s[510] != 0x55 || s[511] != 0xAA) return 0;
	if (eq(s + 3, "EXFAT   ", 8)) return FAT_EEXFAT;
	if (s[0] != 0xEB && s[0] != 0xE9) return 0;
	uint32_t bps = le16(s + 11), spc = s[13], rsvd = le16(s + 14), nfats = s[16];
	if (bps != 512) return bps && !(bps & (bps - 1)) ? FAT_ESECTOR : 0;
	if (!spc || (spc & (spc - 1)) || !rsvd || !nfats || nfats > 2) return 0;
	uint32_t fatsz = le16(s + 22) ? le16(s + 22) : le32(s + 36);
	uint32_t tot = le16(s + 19) ? le16(s + 19) : le32(s + 32);
	if (le16(s + 17) || le16(s + 22)) return FAT_ENOT32;          /* root entries / 16-bit FAT size: FAT12/16 */
	uint32_t data = rsvd + nfats * fatsz;
	if (!fatsz || tot <= data) return 0;
	uint32_t nclus = (tot - data) / spc;
	if (nclus < 65525) return FAT_ENOT32;
	if (nclus + 2 > fatsz * 128) nclus = fatsz * 128 - 2;          /* never past the FAT */
	v->base = base; v->spc = spc; v->rsvd = rsvd; v->nfats = nfats; v->fatsz = fatsz;
	v->root = le32(s + 44); v->fsinfo = le16(s + 48); v->data = data; v->nclus = nclus;
	if (v->root < 2 || v->root >= nclus + 2) return 0;
	return 1;
}

static int mount(struct vol *v)
{
	int e;
	if ((e = rd(v, 0, sec, 1))) return e;
	int r = vbr(v, sec, 0);                                       /* a "superfloppy": no partition table */
	if (r) return r < 0 ? r : 0;
	if (sec[510] != 0x55 || sec[511] != 0xAA) return FAT_ENOFS;
	int seen_exfat = 0, seen_other = 0;
	uint8_t pt[64];
	memcpy(pt, sec + 446, 64);
	for (int i = 0; i < 4; i++) {                                 /* MBR: the first FAT32 partition */
		const uint8_t *p = pt + 16 * i;
		uint8_t t = p[4];
		uint32_t start = le32(p + 8);
		if (t == 0x07) seen_exfat = 1;
		if (t != 0x0B && t != 0x0C && t != 0x1B && t != 0x1C) { if (t) seen_other = 1; continue; }
		if ((e = rd(v, start, sec, 1))) return e;
		r = vbr(v, sec, start);
		if (r == 1) return 0;
		if (r < 0) return r;
	}
	(void)seen_other;
	return seen_exfat ? FAT_EEXFAT : FAT_ENOFS;
}

static uint32_t clus_lba(const struct vol *v, uint32_t c) { return v->data + (c - 2) * v->spc; }

/* the FAT entry for cluster c, through a one-sector cache */
static uint32_t fc_lba = 0xFFFFFFFF;
static uint8_t fc[512];
static int fat_get(const struct vol *v, uint32_t c, uint32_t *out)
{
	uint32_t lba = v->rsvd + c / 128;
	if (lba != fc_lba) { if (rd(v, lba, fc, 1)) { fc_lba = 0xFFFFFFFF; return FAT_EIO; } fc_lba = lba; }
	*out = le32(fc + (c % 128) * 4) & 0x0FFFFFFF;
	return 0;
}

static int upper_ok(char c) { return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'; }

int fat_write_new(const struct fat_dev *d, const char *prefix, uint32_t size,
                  fat_src src, void *src_ctx, fat_progress progress,
                  char name_out[13], uint32_t *crc_out)
{
	struct vol v = { .d = d };
	int e, plen = 0;
	fc_lba = 0xFFFFFFFF;
	while (prefix[plen]) { if (plen >= 6 || !upper_ok(prefix[plen])) return FAT_ENAMES; plen++; }
	if (!plen || !size) return FAT_ENAMES;
	if ((e = mount(&v))) return e;
	uint32_t cbytes = v.spc * 512;

	/* 1. the root folder: names in use (PREFIXnn.BIN) and the first free entry */
	uint8_t used[100] = { 0 };
	uint32_t free_lba = 0; int free_idx = -1;
	uint32_t c = v.root;
	for (int guard = 0; guard < 65536 && c >= 2 && c < v.nclus + 2; guard++) {
		int end = 0;
		for (uint32_t s = 0; s < v.spc && !end; s++) {
			if ((e = rd(&v, clus_lba(&v, c) + s, sec, 1))) return e;
			for (int i = 0; i < 16; i++) {
				const uint8_t *de = sec + 32 * i;
				if (de[0] == 0x00 || de[0] == 0xE5) {
					if (free_idx < 0) { free_lba = clus_lba(&v, c) + s; free_idx = i; }
					if (de[0] == 0x00) { end = 1; break; }
					continue;
				}
				if (eq(de, prefix, plen) && de[plen] >= '0' && de[plen] <= '9' && de[plen + 1] >= '0' && de[plen + 1] <= '9')
					used[(de[plen] - '0') * 10 + de[plen + 1] - '0'] = 1;
			}
		}
		if (end) break;
		if ((e = fat_get(&v, c, &c))) return e;
	}
	if (free_idx < 0) return FAT_EDIRFULL;
	int num = 0;
	while (num < 100 && used[num]) num++;
	if (num == 100) return FAT_ENAMES;
	uint8_t n83[11];
	memset(n83, ' ', 11);
	memcpy(n83, prefix, plen);
	n83[plen] = (uint8_t)('0' + num / 10); n83[plen + 1] = (uint8_t)('0' + num % 10);
	n83[8] = 'B'; n83[9] = 'I'; n83[10] = 'N';
	{
		int k = 0;
		for (int i = 0; i < 8 && n83[i] != ' '; i++) name_out[k++] = (char)n83[i];
		name_out[k++] = '.'; name_out[k++] = 'B'; name_out[k++] = 'I'; name_out[k++] = 'N'; name_out[k] = 0;
	}

	/* 2. one contiguous run of free clusters */
	uint32_t need = (size + cbytes - 1) / cbytes, run = 0, first = 0;
	for (uint32_t k = 2; k < v.nclus + 2; k++) {
		uint32_t val;
		if ((e = fat_get(&v, k, &val))) return e;
		if (val) { run = 0; continue; }
		if (!run) first = k;
		if (++run == need) break;
	}
	if (run < need) return FAT_ENOSPACE;

	/* 3. the data, then 4. read it back */
	uint32_t lba0 = clus_lba(&v, first), total = need * cbytes, crc_w = 0, crc_r = 0;
	for (int phase = 0; phase < 2; phase++) {
		for (uint32_t off = 0; off < total; off += sizeof buf) {
			unsigned n = total - off < sizeof buf ? total - off : sizeof buf;
			unsigned have = off >= size ? 0 : size - off < n ? size - off : n;
			if (progress) progress(phase, off < size ? off : size, size);
			if (phase == 0) {
				memset(buf + have, 0, n - have);
				if (have && src(src_ctx, off, buf, have)) return FAT_ESRC;
				crc_w = crc32_upd(crc_w, buf, have);
				if ((e = wr(&v, lba0 + off / 512, buf, n / 512))) return e;
			} else {
				if ((e = rd(&v, lba0 + off / 512, chk, n / 512))) return e;
				crc_r = crc32_upd(crc_r, chk, have);
			}
		}
	}
	if (progress) progress(1, size, size);
	if (crc_r != crc_w) return FAT_EVERIFY;
	if (crc_out) *crc_out = crc_r;

	/* 5. link the clusters, in every FAT copy */
	for (uint32_t fs = (first) / 128; fs <= (first + need - 1) / 128; fs++) {
		for (uint32_t f = 0; f < v.nfats; f++) {
			uint32_t lba = v.rsvd + f * v.fatsz + fs;
			if ((e = rd(&v, lba, sec, 1))) return e;
			for (int i = 0; i < 128; i++) {
				uint32_t k = fs * 128 + i;
				if (k < first || k >= first + need) continue;
				uint32_t next = k == first + need - 1 ? 0x0FFFFFFF : k + 1;
				put32(sec + 4 * i, (le32(sec + 4 * i) & 0xF0000000u) | next);
			}
			if ((e = wr(&v, lba, sec, 1))) return e;
		}
	}
	fc_lba = 0xFFFFFFFF;

	/* 6. FSInfo: the free count less what we took (or "unknown" if it was off), next-free past us */
	if (v.fsinfo && v.fsinfo < v.rsvd && !rd(&v, v.fsinfo, sec, 1) &&
	    le32(sec) == 0x41615252 && le32(sec + 484) == 0x61417272) {
		uint32_t fr = le32(sec + 488);
		put32(sec + 488, fr != 0xFFFFFFFF && fr >= need && fr <= v.nclus ? fr - need : 0xFFFFFFFF);
		if (first + need < v.nclus + 2) put32(sec + 492, first + need);
		if ((e = wr(&v, v.fsinfo, sec, 1))) return e;
	}

	/* 7. the folder entry, last */
	if ((e = rd(&v, free_lba, sec, 1))) return e;
	uint8_t *de = sec + 32 * free_idx;
	memset(de, 0, 32);
	memcpy(de, n83, 11);
	de[11] = 0x20;                                                /* archive */
	uint16_t date = (uint16_t)(((2026 - 1980) << 9) | (1 << 5) | 1);   /* no clock at boot: 2026-01-01 */
	put16(de + 16, date); put16(de + 18, date); put16(de + 24, date);
	put16(de + 20, (uint16_t)(first >> 16)); put16(de + 26, (uint16_t)first);
	put32(de + 28, size);
	if ((e = wr(&v, free_lba, sec, 1))) return e;
	return FAT_OK;
}
