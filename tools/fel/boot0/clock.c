/*
 * clock.c: CPU at 1008 MHz, PLL_PERI0 600 MHz, AHB/APB0, MBUS, and the other
 * PLLs on, as a boot0 leaves them. Port of xfel's F133 sys-clock.c
 * (payloads/d1_f133/f133-ddr/source/sys-clock.c): the same sequence our bench
 * sessions have run since 2026-11-26 (`xfel ddr f133`). Changes: PLL lock waits
 * time out, and xfel's set_pll_periph0() had the arguments of its PSI write
 * swapped.
 *
 * Copyright(c) 2007-2021 Jianjun Jiang <8192542@qq.com>
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */
#include "../dram/lib.h"
#include "boot0.h"

#define CCU            0x02001000u
#define PLL_CPU        (CCU + 0x000)
#define PLL_PERI0      (CCU + 0x020)
#define PLL_VIDEO0     (CCU + 0x040)
#define PLL_VIDEO1     (CCU + 0x048)
#define PLL_VE         (CCU + 0x058)
#define PLL_AUDIO0     (CCU + 0x078)
#define PLL_AUDIO1     (CCU + 0x080)
#define PSI_CLK        (CCU + 0x510)
#define APB0_CLK       (CCU + 0x520)
#define MBUS_CLK       (CCU + 0x540)
#define DMA_BGR        (CCU + 0x70c)
#define MBUS_MAT_GATE  (CCU + 0x804)
#define RISCV_CLK      (CCU + 0xd00)

static void set(uintptr_t a, uint32_t s) { wr32(a, rd32(a) | s); }
static void clr(uintptr_t a, uint32_t c) { wr32(a, rd32(a) & ~c); }

static void pll_cpu(void)
{
	wr32(RISCV_CLK, (0 << 24) | (3 << 8) | (1 << 0));   /* run from the 24 MHz crystal meanwhile */
	udelay(1);
	clr(PLL_CPU, 1u << 27);                              /* output gate off */
	set(PLL_CPU, 1u << 30);                              /* LDO on */
	udelay(5);
	wr32(PLL_CPU, (rd32(PLL_CPU) & ~((3u << 16) | (0xffu << 8) | 3u)) | (41u << 8));   /* 24 MHz * 42 */
	set(PLL_CPU, 1u << 29);                              /* lock enable */
	set(PLL_CPU, 1u << 31);                              /* on */
	for (uint32_t t0 = ticks(); !(rd32(PLL_CPU) & (1u << 28)) && ticks() - t0 < 24000 * 10; )
		;
	udelay(20);
	set(PLL_CPU, 1u << 27);
	clr(PLL_CPU, 1u << 29);
	udelay(1);
	wr32(RISCV_CLK, (rd32(RISCV_CLK) & ~((7u << 24) | (3u << 8) | 0xfu)) | (5u << 24) | (1u << 8));
	udelay(1);
}

static void pll_peri0(void)
{
	if (rd32(PLL_PERI0) & (1u << 31))
		return;
	clr(PSI_CLK, 3u << 24);                              /* PSI from the crystal meanwhile */
	wr32(PLL_PERI0, 0x63u << 8);
	set(PLL_PERI0, 1u << 29);
	set(PLL_PERI0, 1u << 31);
	for (uint32_t t0 = ticks(); !(rd32(PLL_PERI0) & (1u << 28)) && ticks() - t0 < 24000 * 10; )
		;
	udelay(20);
	clr(PLL_PERI0, 1u << 29);
}

static void pll_module(uintptr_t a)
{
	if (rd32(a) & (1u << 31))
		return;
	set(a, (1u << 31) | (1u << 30));
	set(a, 1u << 29);
	for (uint32_t t0 = ticks(); !(rd32(a) & (1u << 28)) && ticks() - t0 < 24000 * 10; )
		;
	udelay(20);
	clr(a, 1u << 29);
}

void clock_init(void)
{
	pll_cpu();
	pll_peri0();
	wr32(PSI_CLK, (2 << 0) | (0 << 8));                  /* AHB */
	set(PSI_CLK, 3u << 24);
	udelay(1);
	wr32(APB0_CLK, (2 << 0) | (1 << 8));
	set(APB0_CLK, 3u << 24);
	udelay(1);
	set(DMA_BGR, 1u << 16);                              /* DMA out of reset, clock on */
	udelay(20);
	set(DMA_BGR, 1u << 0);
	set(MBUS_CLK, 1u << 30);                             /* MBUS out of reset */
	udelay(1);
	wr32(MBUS_MAT_GATE, 0x00000d87);
	pll_module(PLL_PERI0);
	pll_module(PLL_VIDEO0);
	pll_module(PLL_VIDEO1);
	pll_module(PLL_VE);
	pll_module(PLL_AUDIO0);
	pll_module(PLL_AUDIO1);
}
