/* test/lzma_host.c: decode the stock package's melis-lzma item on the Mac with
   the same decoder and settings as boot0 (main.c load_stock), print size and a
   checksum. test/run_host.sh compares them with Python's lzma module. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "LzmaDec.h"

static void *a(ISzAllocPtr p, size_t n) { (void)p; return malloc(n); }
static void f(ISzAllocPtr p, void *x) { (void)p; free(x); }
static const ISzAlloc lz = { a, f };

int main(int argc, char **argv)
{
	FILE *fp = fopen(argv[1], "rb");
	static uint8_t nor[16 << 20];
	size_t got = fread(nor, 1, sizeof nor, fp);
	fclose(fp);
	if (got != sizeof nor) return 2;
	const uint8_t *pkg = nor + 0x10000;
	uint32_t count, size; memcpy(&count, pkg + 32, 4); memcpy(&size, pkg + 36, 4);
	for (uint32_t i = 0; i < count; i++) {
		const uint8_t *e = pkg + 64 + i * 368;
		uint32_t off, len; memcpy(&off, e + 64, 4); memcpy(&len, e + 68, 4);
		if (strcmp((const char *)e, "melis-lzma")) continue;
		static uint8_t out[0x800000];
		SizeT outn = sizeof out, inn = len - LZMA_PROPS_SIZE - 8;
		ELzmaStatus st;
		SRes r = LzmaDecode(out, &outn, pkg + off + LZMA_PROPS_SIZE + 8, &inn, pkg + off, LZMA_PROPS_SIZE,
		                    LZMA_FINISH_ANY, &st, &lz);
		uint64_t h = 1469598103934665603ull;
		for (SizeT k = 0; k < outn; k++) h = (h ^ out[k]) * 1099511628211ull;
		printf("res %d status %d out %zu fnv %016llx\n", r, st, (size_t)outn, (unsigned long long)h);
	}
	return 0;
}
