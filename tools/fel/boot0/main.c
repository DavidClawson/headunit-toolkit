/*
 * main.c: our own boot0 (README.md). Replaces stock boot0 at NOR 0x0, so it
 * has to do everything stock's did (docs/boot0-handoff.md) and then pick:
 *
 *   1. FEL window, as the patched stock boot0 did (bootsel/stub.S): on the
 *      first pass after power-up, arm the watchdog for 3 s and enter the boot
 *      ROM's FEL mode, so tools/fel/fel-catch.sh can always get in. Nobody
 *      catches it: the watchdog resets, we run again and carry on.
 *   2. Clocks and DRAM.
 *   3. Pick, with the selector's rules (bootsel/fwboot.h): ours (HUFW at
 *      0x120000) unless the last attempt hung (GP5 TRYING), the firmware asked
 *      for stock once (GP5 STOCK1), or there's no valid image.
 *   4. Stock: load the boot package from 0x10000, unpack Melis to 0x40000000,
 *      place melis-config, write the header record, switch UART3 on, jump.
 *
 * Under FEL (fel_entry, boot0_args != 0) each step can be tried without
 * writing the flash: tools/fel/boot0-try.sh.
 */
#include "../dram/lib.h"
#include "../dram/spinor.h"
#include "../bootsel/fwboot.h"
#include "boot0.h"
#include "third_party/lzma/LzmaDec.h"

extern volatile uint32_t boot0_args;
extern uint32_t spinor_clk_reg;

#define RTC_GP2         0x07090108u
#define RTC_GP3         0x0709010Cu
#define GP2_EFEX        0x5AA5A55Au     /* stock's "reboot into FEL" request */
#define GP3_TRIED       0xFE1C0DE5u     /* FEL window used (same value as stub.S) */
#define FEL_WIN         3               /* WDT_MODE interval 3 = 3 s */

#define PKG_NOR         0x10000u
#define PKG_MAGIC       0x89119800u
#define PKG_BUF         0x41000000u
#define PKG_MAX         0x110000u       /* bootA: 0x10000..0x120000 */
#define MELIS_LOAD      0x40000000u
#define MELIS_MAX       0x00800000u     /* up to the cleared area */
#define CLEAR_START     0x40800000u
#define CLEAR_LEN       0x01000000u
#define CFG_LEN_AT      0x43000000u
#define CFG_DATA_AT     0x43000200u
#define LZMA_HEAP       0x43800000u     /* the decoder's probability tables (~16 KB) */

static void wdt_arm(unsigned intv)
{
	wr32(WDT_CFG, WDT_KEY | 1);                         /* timeout: reset the whole system */
	wr32(WDT_MODE, WDT_KEY | (intv << 4) | 1);
}

static void reset_now(void)
{
	wdt_arm(0);                                          /* 0.5 s */
	for (;;) ;
}

/* stock boot0 0x2044a, right after DRAM: the C906 settings it unpacks and runs
   Melis with. Call once, before anything is cached: mcor invalidates. */
static void stock_csrs(void)
{
	__asm__ volatile(
		"li t0, 0x70013\n\tcsrw 0x7c2, t0\n\t"   /* mcor: invalidate caches */
		"li t0, 0x11fb\n\tcsrw 0x7c1, t0\n\t"    /* mhcr: I/D caches on, write-back, prediction */
		"li t0, 0x638000\n\tcsrs 0x7c0, t0\n\t"  /* mxstatus */
		"li t0, 0x16e30c\n\tcsrw 0x7c5, t0\n\t"  /* mhint */
		::: "t0", "memory");
}

/* write back and switch the D-cache off, as the selector did before jumping to ours */
static void dcache_off(void)
{
	__asm__ volatile(".long 0x0030000b\n\tfence rw, rw\n\tcsrci 0x7c1, 2" ::: "memory");
}

static int flash_read(uint32_t addr, void *dst, uint32_t n)
{
	int e = spinor_read(addr, dst, n);
	if (e) logf("flash read %x+%x failed (%d)\n", addr, n, e);
	return e;
}

/* ---- ours: the HUFW image at 0x120000, checked as bootsel/stub.S `sel` does ---- */

static int load_ours(uint32_t *size_out)
{
	uint32_t h[8];
	if (flash_read(FW_SECTOR * 512u, h, sizeof h)) return B0_E_FLASH;
	if (h[0] != FW_MAGIC || h[1] != FW_VERSION || h[2] != FW_LOAD) {
		logf("ours: no image (%x %x %x)\n", h[0], h[1], h[2]);
		return B0_E_PKG;
	}
	uint32_t size = h[3];
	if (!size || size > FW_MAX || (size & 3)) { logf("ours: size %x\n", size); return B0_E_PKG; }
	if (flash_read(FW_SECTOR * 512u + 512u, (void *)(uintptr_t)FW_LOAD, size)) return B0_E_FLASH;
	uint32_t sum = 0;
	for (uint32_t i = 0; i < size; i += 4) sum += rd32(FW_LOAD + i);
	if (sum != h[4]) { logf("ours: checksum %x, want %x\n", sum, h[4]); return B0_E_PKG; }
	*size_out = size;
	return B0_OK;
}

static void start_ours(void)
{
	wr32(RTC_GP5, GP5_TRYING);
	wdt_arm(FW_WDT_INTV);                                /* 8 s: fw_pet() keeps it back */
	dcache_off();
	__asm__ volatile(".long 0x0100000b\n\tfence.i" ::: "memory");
	((void (*)(void))(uintptr_t)FW_LOAD)();
	wr32(RTC_GP5, GP5_STOCK1);                           /* it returned: stock once */
	reset_now();
}

/* ---- stock: docs/boot0-handoff.md ---- */

static void *lz_alloc(ISzAllocPtr p, size_t n) { (void)p; return n <= 0x100000 ? (void *)(uintptr_t)LZMA_HEAP : 0; }
static void lz_free(ISzAllocPtr p, void *a) { (void)p; (void)a; }
static const ISzAlloc lz = { lz_alloc, lz_free };

static int item_is(const uint8_t *e, const char *name)
{
	for (int i = 0; i < 64; i++) {
		if (e[i] != (uint8_t)name[i]) return 0;
		if (!name[i]) return 1;
	}
	return 0;
}

#define SID_BASE      0x03006200u   /* chip Security-ID fuse — the record check's getter1 */
#define CHECK_BUF_OFF 0xb8f8u       /* Melis rodata buffer the check XORs into K — version-specific */

/* Derive the 8-byte header record stock Melis checks, at runtime, from the chip's
 * own SID fuse and a 16-byte rodata buffer inside the unpacked Melis — so boot0
 * needn't carry the record. The check compares record[+40+i] against SID[0x200]'s
 * bytes XOR K, where K is the XOR of that buffer. Layout (docs/standalone-install-tests.md):
 *   [+36]=00  [+37]=52 (type 5, count 2)  [+38..39]="AW"  [+40..41]=SID^K  [+42..43]=00
 */
static void derive_record(uint8_t rec[8], uint32_t sid, const uint8_t buf[16])
{
	uint8_t k = 0;
	for (int i = 0; i < 16; i++) k ^= buf[i];
	rec[0] = 0x00;
	rec[1] = 0x52;
	rec[2] = 0x41; rec[3] = 0x57;                    /* "AW" */
	rec[4] = (uint8_t)(((sid >> 8) & 0xFF) ^ k);     /* [+40] = SID[15:8] ^ K */
	rec[5] = (uint8_t)((sid & 0xFF) ^ k);            /* [+41] = SID[7:0]  ^ K */
	rec[6] = 0x00; rec[7] = 0x00;
}

static int load_stock(void)
{
	uint32_t t0 = millis();
	memset((void *)(uintptr_t)CLEAR_START, 0, CLEAR_LEN);   /* as stock (step 7) */

	const uint8_t *pkg = (const uint8_t *)(uintptr_t)PKG_BUF;
	if (flash_read(PKG_NOR, (void *)pkg, 512)) return B0_E_FLASH;
	uint32_t magic = rd32(PKG_BUF + 16), count = rd32(PKG_BUF + 32), size = rd32(PKG_BUF + 36);
	/* directory = count 368-byte entries from offset 64; it may run past the 512-byte
	   header into the body (read just below), so bound it by the package size, not 512 */
	if (magic != PKG_MAGIC || size < 512 || size > PKG_MAX || count == 0 || count > 16 || 64 + count * 368 > size) {
		logf("stock: package header %x count %u size %x\n", magic, count, size);
		return B0_E_PKG;
	}
	if (flash_read(PKG_NOR + 512, (void *)(pkg + 512), size - 512)) return B0_E_FLASH;
	logf("stock: package %x bytes, %u items, %u ms\n", size, count, millis() - t0);

	int have_melis = 0, have_cfg = 0;
	for (uint32_t i = 0; i < count; i++) {
		const uint8_t *e = pkg + 64 + i * 368;
		uint32_t off = rd32(PKG_BUF + 64 + i * 368 + 64), len = rd32(PKG_BUF + 64 + i * 368 + 68);
		if (off > size || len > size - off) { logf("stock: item %u out of range\n", i); return B0_E_ITEM; }
		logf("stock: item %u '%s' at %x, %x bytes\n", i, (const char *)e, off, len);
		if (item_is(e, "melis-lzma")) {
			if (len < LZMA_PROPS_SIZE + 8) return B0_E_ITEM;
			SizeT out = MELIS_MAX, in = len - LZMA_PROPS_SIZE - 8;
			ELzmaStatus st;
			uint32_t t1 = millis();
			SRes r = LzmaDecode((Byte *)(uintptr_t)MELIS_LOAD, &out, pkg + off + LZMA_PROPS_SIZE + 8, &in,
			                    pkg + off, LZMA_PROPS_SIZE, LZMA_FINISH_ANY, &st, &lz);
			memset((void *)(uintptr_t)LZMA_HEAP, 0, 0x8000);
			logf("stock: unpacked %u bytes in %u ms (res %d, status %d)\n", (unsigned)out, millis() - t1, r, st);
			if (r != SZ_OK || (st != LZMA_STATUS_FINISHED_WITH_MARK && st != LZMA_STATUS_MAYBE_FINISHED_WITHOUT_MARK))
				return B0_E_LZMA;
			have_melis = 1;
		} else if (item_is(e, "melis")) {
			if (len > MELIS_MAX) return B0_E_ITEM;
			memcpy((void *)(uintptr_t)MELIS_LOAD, pkg + off, len);
			have_melis = 1;
		} else if (item_is(e, "melis-config")) {
			wr32(CFG_LEN_AT, len);
			memcpy((void *)(uintptr_t)CFG_DATA_AT, pkg + off, len);
			have_cfg = 1;
		} else {
			logf("stock: item '%s' not handled\n", (const char *)e);   /* stock's package has only the two above */
		}
	}
	if (!have_melis) { logf("stock: no melis item\n"); return B0_E_ITEM; }
	if (!have_cfg) logf("stock: no melis-config item\n");

	/* header record, derived at runtime (docs/standalone-install-tests.md): stock Melis
	 * checks record[+40..41] against SID[0x200]'s bytes XOR K. Read both from the chip and
	 * the unpacked firmware, so the record isn't baked in. */
	const char *m = (const char *)(uintptr_t)(MELIS_LOAD + 4);
	if (m[0] == 'o' && m[1] == 'p' && m[2] == 'e' && m[3] == 'n' && m[4] == 's' && m[5] == 'b' && m[6] == 'i') {
		uint32_t sid = rd32(SID_BASE);
		uint8_t rec[8];
		derive_record(rec, sid, (const uint8_t *)(uintptr_t)(MELIS_LOAD + CHECK_BUF_OFF));
		memcpy((void *)(uintptr_t)(MELIS_LOAD + 36), rec, 8);
		logf("stock: record derived sid=%08x -> %02x%02x%02x%02x%02x%02x%02x%02x\n",
		     (unsigned)sid, rec[0], rec[1], rec[2], rec[3], rec[4], rec[5], rec[6], rec[7]);
	}
	logf("stock: ready in %u ms\n", millis() - t0);
	return B0_OK;
}

/* UART3 on, as stock boot0 leaves it (0x24834, called at 0x28c14 with the header's
 * uart_port 3 and PB6/PB7). Melis needs it: its console init (0x40003d06) takes the
 * first UART whose clock gate is open in UART_BGR, and with none open it computes the
 * base 0x024ffc00. Its putc (0x40007654) then polls USR there with no timeout.
 * docs/boot0-handoff.md, "The console UART". */
#define UART_BGR      0x0200190Cu
#define UART3         0x02500C00u
#define PB_CFG0       0x02000030u
#define PB_PULL0      0x02000054u

static void uart3_init(void)
{
	wr32(UART_BGR, rd32(UART_BGR) & ~(1u << 19));       /* reset, then release, then clock on */
	wr32(UART_BGR, rd32(UART_BGR) | (1u << 19));
	wr32(UART_BGR, rd32(UART_BGR) & ~(1u << 3));
	wr32(UART_BGR, rd32(UART_BGR) | (1u << 3));
	/* header's pin entries: PB6 function 7 (TX), PB7 function 1, both pull-up */
	wr32(PB_CFG0, (rd32(PB_CFG0) & ~(0xFFu << 24)) | (0x17u << 24));
	wr32(PB_PULL0, (rd32(PB_PULL0) & ~(0xFu << 12)) | (0x5u << 12));
	wr32(UART3 + 0x10, 3);                               /* MCR: DTR, RTS */
	wr32(UART3 + 0x0C, rd32(UART3 + 0x0C) | 0x80);       /* DLAB */
	wr32(UART3 + 0x04, 0);
	wr32(UART3 + 0x00, 13);                              /* 24 MHz / 16 / 13 = 115200 */
	wr32(UART3 + 0x0C, rd32(UART3 + 0x0C) & ~0x80u);
	wr32(UART3 + 0x0C, 3);                               /* 8N1 */
	wr32(UART3 + 0x08, 7);                               /* FIFOs on + reset */
}

static void start_stock(void)
{
	uart3_init();
	logf("stock: UART_BGR %08x, USR %x; jump\n", rd32(UART_BGR), rd32(UART3 + 0x7C));
	boot0_jump(MELIS_LOAD, MELIS_LOAD, 0);
}

/* ---- main ---- */

static void fel_window(void)
{
	if (rd32(RTC_GP2) == GP2_EFEX) {                     /* stock's own "reboot into FEL" */
		wr32(RTC_GP2, 0);
		fel_enter(1);
	}
	if (rd32(RTC_GP3) != GP3_TRIED) {
		wr32(RTC_GP3, GP3_TRIED);
		wdt_arm(FEL_WIN);
		fel_enter(0);                                    /* caught: stays in FEL; else reset in 3 s */
	}
	wr32(RTC_GP3, 0);
}

int boot0_main(int from_fel)
{
	uint32_t mode = from_fel ? boot0_args : B0_NOR;
	lib_init();
	log_reset();
	if (mode == B0_NOR) fel_window();
	logf("HUB0 boot0 v%u, mode %u\n", B0_VERSION, mode);

	clock_init();
	unsigned long dram = sunxi_dram_init();
	logf("DRAM %u MB, %u ms\n", (unsigned)(dram >> 20), millis());
	if (!dram) {
		if (from_fel) return B0_E_DRAM;
		fel_enter(1);                                    /* nothing can start: wait in FEL */
	}
	spinor_clk_reg = 0x80000000u;                        /* SPI0 at 24 MHz (the firmware uses 4) */
	stock_csrs();                                        /* caches on, as stock boot0 (step 6) */

	if (mode == B0_TEST_STOCK) {
		int r = load_stock();
		logf("test: result %d\n", r);
		dcache_off();                                    /* back to FEL as we found it */
		return r;
	}
	if (mode == B0_RUN_STOCK || mode == B0_STOCK_NOUART) {
		int r = load_stock();
		if (r) { dcache_off(); return r; }
		/* the flash's own boot0 ran before this FEL session and may have left a UART
		   on: close them all, as they are when we start from the flash */
		wr32(UART_BGR, 0);
		if (mode == B0_STOCK_NOUART)
			boot0_jump(MELIS_LOAD, MELIS_LOAD, 0);
		start_stock();
	}
	if (mode == B0_RUN_OURS) {
		uint32_t size;
		int r = load_ours(&size);
		if (r) { dcache_off(); return r; }
		logf("ours: %u bytes, starting\n", size);
		start_ours();
	}

	/* B0_NOR / B0_PICK: the selector's rules */
	uint32_t gp5 = rd32(RTC_GP5);
	wr32(RTC_GP5, 0);
	if (gp5 != GP5_STOCK1 && gp5 != GP5_TRYING) {
		uint32_t size;
		if (load_ours(&size) == B0_OK) {
			logf("pick: ours (%u bytes)\n", size);
			start_ours();
		}
	} else {
		logf("pick: stock (GP5 %x)\n", gp5);
	}
	if (load_stock() == B0_OK)
		start_stock();
	/* Stock failed. If the user explicitly asked for stock (the hold-bar writes
	   GP5_STOCK1), fall back to ours instead of parking dark in FEL: the hold-bar
	   recovery stays safe, and a stock failure becomes a readable signal (our UI
	   returns) rather than a dark screen. GP5_TRYING (ours just hung) is deliberately
	   not retried here. */
	if (gp5 == GP5_STOCK1) {
		uint32_t size;
		if (load_ours(&size) == B0_OK) {
			logf("pick: stock failed, fallback ours (%u bytes)\n", size);
			start_ours();
		}
	}
	logf("pick: nothing could start\n");
	dcache_off();
	if (from_fel) return B0_E_PKG;
	fel_enter(1);
}
