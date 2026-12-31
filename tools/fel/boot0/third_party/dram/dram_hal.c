/*
 * dram_hal.c: run the vendor's own DRAM HAL (mctl_hal.S) instead of the U-Boot
 * C driver (dram_sun20i_d1.c).
 *
 * Why: the C driver is a re-implementation of this HAL, and its auto-scan fails
 * on the JOY-W022/F133 board (DX0=3/DX1=0, bench-queue entry 6) on both FEL and
 * NOR. The HAL here is the exact code the stock boot0 runs on this board at
 * every power-on (compiled from Allwinner's Tina SPL mctl_hal.c, redistributed
 * by xfel: payloads/d1_f133/f133-ddr/source/mctl_hal.S). The Makefile copies
 * it from a local xfel checkout; it is NOT in git (vendor-derived bytes).
 *
 * The parameter blob below is byte-identical to the stock boot0's dram_para at
 * 0x38 (verified 2026-12-09) and to xfel's f133 ddr2 table — board values, not
 * vendor firmware. init_DRAM returns size-in-MB on success, 0 on failure (same
 * contract as the C driver), so sunxi_dram_init() keeps main.c's contract.
 *
 * The HAL's three externals: memcpy (lib.c), sdelay, sys_uart_printf (below).
 */
#include "../../uboot_shim.h"
#include <stdarg.h>

extern int init_DRAM(int type, const void *para);

/* HAL external #1: microsecond busy-wait (vendor's own uses the time CSR;
   ours is the same 24 MHz timebase as clock.c, via lib.c's TMR1). */
void sdelay(unsigned long us)
{
	udelay((uint32_t)us);
}

/* HAL external #2: the HAL's debug output -> our SRAM log (read with
   boot0-try.sh log / felrun.py). Keeps the vendor's failure messages, e.g.
   "auto scan dram rank&width fail !", visible without UART. */
void sys_uart_printf(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	logf_v(fmt, ap);
	va_end(ap);
}

/* The vendor dram_para layout (24 words; tpr13 at offset 92, which is what
   init_DRAM reads). Values = stock boot0's blob at 0x38 = xfel's f133 ddr2
   table, byte-for-byte. Words 24-31 are the stock blob's zero padding. */
static const uint32_t dram_blob[32] = {
	/* 0..3   clk, type, zq, odt_en */
	528, 2, 0x07b7bf9, 0x0,
	/* 4..5   para1, para2 */
	0x000000d2, 0x0,
	/* 6..9   mr0..mr3 */
	0x00000e73, 0x02, 0x0, 0x0,
	/* 10..13 tpr0..tpr3 */
	0x00471992, 0x0131a10c, 0x00057041, 0xb4787896,
	/* 14..17 tpr4..tpr7 */
	0x0, 0x48484848, 0x48, 0x1621121e,
	/* 18..20 tpr8..tpr10 */
	0x0, 0x0, 0x0,
	/* 21..23 tpr11..tpr13 */
	0x00030010, 0x00000035, 0x34000000,
	/* 24..31 padding (matches the stock blob) */
	0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0, 0x0,
};

unsigned long sunxi_dram_init(void)
{
	return (unsigned long)init_DRAM(0, dram_blob) * 1024UL * 1024;
}
