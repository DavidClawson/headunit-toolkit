/* fat32w_host.c: fat32w.c against an image file. Run by test/fat32w_check.sh.
   usage: fat32w_host <image> <source file> [prefix]   prints "<name> <crc32 hex>" or "ERR <text>" */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../fat32w.h"

static FILE *img, *srcf;
static unsigned long writes;
static int rdc(void *c, uint32_t lba, void *b, unsigned n) { (void)c; return fseeko(img, (off_t)lba * 512, SEEK_SET) || fread(b, 512, n, img) != n; }
static int wrc(void *c, uint32_t lba, const void *b, unsigned n) { (void)c; writes += n; return fseeko(img, (off_t)lba * 512, SEEK_SET) || fwrite(b, 512, n, img) != n; }
static int src(void *c, uint32_t off, void *b, unsigned n) { (void)c; return fseek(srcf, off, SEEK_SET) || fread(b, 1, n, srcf) != n; }

int main(int argc, char **argv)
{
	if (argc < 3) return 2;
	img = fopen(argv[1], "r+b"); srcf = fopen(argv[2], "rb");
	if (!img || !srcf) { perror("open"); return 2; }
	fseek(srcf, 0, SEEK_END); long size = ftell(srcf);
	struct fat_dev d = { rdc, wrc, 0, 0 };
	char name[13]; uint32_t crc;
	int e = fat_write_new(&d, argc > 3 ? argv[3] : "FLASH", (uint32_t)size, src, 0, 0, name, &crc);
	if (e) { printf("ERR %s\n", fat_err(e)); return 1; }
	printf("%s %08x\n", name, crc);
	fclose(img);
	return 0;
}
