/* vdectest.c: video engine (Cedar VE) bring-up, stage 1 (docs/video-decode.md §4.6 step 1).

   1. Clock the VE: bus gate + reset (VE_BGR), MBUS master gate, VE_CLK = PLL_PERI0_2X / 3.
   2. Read its ID registers (0xF0, then 0xE0:0xE4 on new-style IP).
   3. Check that registers and the H.264 block's SRAM port take writes.
   4. CPU path for showing decoded frames: an NV12 1280x720 test pattern converted to XRGB
      and turned 90 degrees into the portrait framebuffer, timed with the D-cache off and on.

   Each step is drawn on screen before it runs, so a hang shows where it stopped.
   Run with felrun.py (no --detach): the log comes back over FEL when it returns. */
#include "lib.h"
#include "display.h"
#include "gfx.h"

#define VE        0x01C0E000u
#define PLL_PERI0 0x02001020u
#define PLL_VE    0x02001058u
#define VE_CLK    0x02001690u
#define VE_BGR    0x0200169Cu
#define MBUS_GATE 0x02001804u
#define NV12      0x42100000u          /* 1280x720 luma, then interleaved CbCr (plan §4.2) */
#define W 1280
#define H 720

static int row = 40;
static char s[200];
static char *cat(char *p, const char *t) { while (*t) *p++ = *t++; *p = 0; return p; }
static char *hx(char *p, uint32_t v) { for (int i = 7; i >= 0; i--) *p++ = "0123456789abcdef"[v >> (4 * i) & 15]; *p = 0; return p; }
static char *dec(char *p, uint32_t v) { char t[12]; int n = 0; do t[n++] = (char)('0' + v % 10); while (v /= 10); while (n) *p++ = t[--n]; *p = 0; return p; }
static void line(uint32_t c) { gfx_fill(20, row - 2, 1240, 36, 0x101830); gfx_text(30, row, s, &font16x32, 1, c); row += 38; dcache_flush(); }
static void step(const char *t) { cat(s, t); line(0xffff60); row -= 38; logf("%s\n", t); }

/* BT.601 limited range, as H.264 encoders emit by default */
static inline uint32_t yuv(int y, int u, int v)
{
	int c = 298 * (y - 16) + 128, d = u - 128, e = v - 128;
	int r = (c + 409 * e) >> 8, g = (c - 100 * d - 208 * e) >> 8, b = (c + 516 * d) >> 8;
	r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
	return (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
}

/* NV12 (landscape W x H) -> portrait XRGB framebuffer: screen (sx, sy) = fb (719 - sy, sx).
   Walks 16x16 tiles so both the reads and the strided writes stay in cache. */
static void nv12_show(const uint8_t *nv, uint32_t *fb)
{
	const uint8_t *uv = nv + W * H;
	for (int ty = 0; ty < H; ty += 16)
		for (int tx = 0; tx < W; tx += 16)
			for (int sy = ty; sy < ty + 16; sy++) {
				const uint8_t *yl = nv + sy * W, *cl = uv + (sy >> 1) * W;
				uint32_t *o = fb + (719 - sy);
				for (int sx = tx; sx < tx + 16; sx++)
					o[sx * 720] = yuv(yl[sx], cl[sx & ~1], cl[sx | 1]);
			}
}

/* colour bars (white, yellow, cyan, green, magenta, red, blue, black) over a grey ramp */
static void make_pattern(uint8_t *nv)
{
	static const uint8_t bars[8][3] = { {235,128,128}, {210,16,146}, {170,166,16}, {145,54,34},
	                                    {106,202,222}, {81,90,240}, {41,240,110}, {16,128,128} };
	uint8_t *uv = nv + W * H;
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++) {
			int b = x * 8 / W, ramp = y >= H * 3 / 4;
			nv[y * W + x] = ramp ? (uint8_t)(16 + x * 219 / (W - 1)) : bars[b][0];
			if (!(y & 1) && !(x & 1)) {
				uv[(y >> 1) * W + x]     = ramp ? 128 : bars[b][1];
				uv[(y >> 1) * W + x + 1] = ramp ? 128 : bars[b][2];
			}
		}
}

int main(void)
{
	log_reset();
	if (display_up(FB0)) logf("display failed\n");
	display_brightness(10);
	gfx_target(FB0);
	gfx_clear(0x101830);
	cat(s, "Video engine bring-up (stage 1)"); line(0xffffff); row += 8;

	/* 1. clocks */
	step("1. clocks: VE bus gate + reset, MBUS gate, VE_CLK = PERI0_2X / 3 ...");
	uint32_t peri = rd32(PLL_PERI0), pve = rd32(PLL_VE), clk0 = rd32(VE_CLK), bgr0 = rd32(VE_BGR), mb0 = rd32(MBUS_GATE);
	wr32(VE_BGR, rd32(VE_BGR) & ~(1u << 16));                       /* hold in reset */
	wr32(VE_CLK, (1u << 31) | (1u << 24) | (3 - 1));                /* gate, PLL_PERI0_2X, /3 */
	wr32(MBUS_GATE, rd32(MBUS_GATE) | (1u << 1));
	wr32(VE_BGR, rd32(VE_BGR) | 1u);                                /* bus gate */
	udelay(10);
	wr32(VE_BGR, rd32(VE_BGR) | (1u << 16));                        /* out of reset */
	udelay(100);
	char *p = cat(s, "1. PLL_PERI0 "); p = hx(p, peri); p = cat(p, " PLL_VE "); p = hx(p, pve);
	p = cat(p, "  VE_CLK "); p = hx(p, clk0); p = cat(p, "->"); p = hx(p, rd32(VE_CLK));
	p = cat(p, "  BGR "); p = hx(p, bgr0); p = cat(p, "->"); p = hx(p, rd32(VE_BGR));
	line(peri >> 31 ? 0x40ff60 : 0xff6060);
	logf("PLL_PERI0 %08x PLL_VE %08x VE_CLK %08x->%08x VE_BGR %08x->%08x MBUS %08x->%08x\n",
	     peri, pve, clk0, rd32(VE_CLK), bgr0, rd32(VE_BGR), mb0, rd32(MBUS_GATE));

	/* 2. identity */
	step("2. reading VE_VERSION (0xF0) and the IC ID (0xE0/0xE4) ...");
	uint32_t ver = rd32(VE + 0xF0), e0 = rd32(VE + 0xE0), e4 = rd32(VE + 0xE4), m0 = rd32(VE + 0x00);
	p = cat(s, "2. VERSION 0xF0 = "); p = hx(p, ver); p = cat(p, "   ID 0xE0:E4 = "); p = hx(p, e0); *p++ = ':'; p = hx(p, e4);
	p = cat(p, "   MODE "); p = hx(p, m0);
	line(ver || e0 || e4 ? 0x40ff60 : 0xff6060);
	logf("VE 0xF0 %08x  0xE0 %08x  0xE4 %08x  0x00 %08x\n", ver, e0, e4, m0);

	/* 3. registers and SRAM take writes */
	step("3. register and SRAM write/read-back ...");
	wr32(VE + 0x00, 1);                                             /* select the H.264 decoder */
	uint32_t r_mode = rd32(VE + 0x00);
	wr32(VE + 0xC8, 0x05000500u); uint32_t r_c8 = rd32(VE + 0xC8);
	wr32(VE + 0xC8, 0);           uint32_t r_c8z = rd32(VE + 0xC8);
	wr32(VE + 0x23C, NV12 + 0x1230); uint32_t r_23c = rd32(VE + 0x23C);
	wr32(VE + 0x23C, 0);
	uint32_t h264[12];
	for (int i = 0; i < 12; i++) h264[i] = rd32(VE + 0x200 + 4 * (uint32_t)i);
	uint32_t ctl = rd32(VE + 0x220), st = rd32(VE + 0x228), bits = rd32(VE + 0x2DC);
	static const uint32_t pat[8] = { 0x11111111, 0x22222222, 0xdeadbeef, 0x01234567, 0x89abcdef, 0xa5a5a5a5, 0x5a5a5a5a, 0xf133f133 };
	wr32(VE + 0x2E0, 0x100 << 2);                                   /* frame-list area, word 0x100 */
	for (int i = 0; i < 8; i++) wr32(VE + 0x2E4, pat[i]);
	wr32(VE + 0x2E0, 0x100 << 2);
	uint32_t back[8]; int sram_ok = 0;
	for (int i = 0; i < 8; i++) { back[i] = rd32(VE + 0x2E4); sram_ok += back[i] == pat[i]; }
	uint32_t addr_after = rd32(VE + 0x2E0);
	wr32(VE + 0x00, 7);                                             /* decoder off */
	int regs_ok = r_c8 == 0x05000500u && r_c8z == 0;
	p = cat(s, "3. MODE "); p = hx(p, r_mode); p = cat(p, "  0xC8 "); p = cat(p, regs_ok ? "r/w OK" : "r/w FAIL ");
	if (!regs_ok) { p = hx(p, r_c8); *p++ = '/'; p = hx(p, r_c8z); }
	p = cat(p, "  0x23C "); p = hx(p, r_23c); p = cat(p, "  SRAM "); p = dec(p, (uint32_t)sram_ok); p = cat(p, "/8");
	line(regs_ok ? 0x40ff60 : 0xff6060);
	p = cat(s, "   ctl 0x220 "); p = hx(p, ctl); p = cat(p, "  status 0x228 "); p = hx(p, st); p = cat(p, "  sram ptr "); p = hx(p, addr_after);
	line(0xa0c0ff);
	logf("MODE->%08x  0xC8 %08x/%08x  0x23C %08x  ctl %08x status %08x bits %08x  SRAM %d/8 ptr %08x\n",
	     r_mode, r_c8, r_c8z, r_23c, ctl, st, bits, sram_ok, addr_after);
	logf("H264 0x200..0x22C:"); for (int i = 0; i < 12; i++) logf(" %08x", h264[i]); logf("\n");
	logf("SRAM back:"); for (int i = 0; i < 8; i++) logf(" %08x", back[i]); logf("\n");

	/* 4. CPU NV12 -> rotated XRGB, D-cache off then on */
	step("4. NV12 1280x720 test pattern -> screen, rotated, on the CPU ...");
	uint8_t *nv = (uint8_t *)(uintptr_t)NV12;
	make_pattern(nv);
	uint32_t t0 = ticks();
	nv12_show(nv, (uint32_t *)(uintptr_t)FB1);
	uint32_t ms_off = (ticks() - t0) / 24000;
	dcache_enable();
	t0 = ticks();
	nv12_show(nv, (uint32_t *)(uintptr_t)FB1);
	dcache_flush();
	uint32_t ms_on = (ticks() - t0) / 24000;
	logf("NV12->XRGB rotate: %u ms D-cache off, %u ms on (CPU %lu MHz)\n", ms_off, ms_on, cpu_hz() / 1000000);
	/* summary box over the pattern, then show it */
	gfx_target(FB1);
	gfx_fill(0, 0, 1280, 200, 0x101830);
	row = 20;
	p = cat(s, "VE "); p = hx(p, ver); *p++ = ' '; p = hx(p, e0); *p++ = ':'; p = hx(p, e4);
	p = cat(p, regs_ok ? "  regs OK" : "  regs FAIL"); p = cat(p, "  SRAM "); p = dec(p, (uint32_t)sram_ok); p = cat(p, "/8");
	line(ver || e0 || e4 ? 0x40ff60 : 0xff6060);
	p = cat(s, "NV12 -> screen: "); p = dec(p, ms_off); p = cat(p, " ms uncached, "); p = dec(p, ms_on); p = cat(p, " ms cached (CPU ");
	p = dec(p, (uint32_t)(cpu_hz() / 1000000)); p = cat(p, " MHz)");
	line(0x40ff60);
	cat(s, "Below: 8 colour bars (white yellow cyan green magenta red blue black), grey ramp at the bottom"); line(0xffffff);
	dcache_flush();
	display_flip(FB1);
	logf("done\n");
	dcache_flush();                                                 /* log to DRAM, then back to FEL's cache setting */
	__asm__ volatile("li t0, 0x109\n\tcsrw 0x7c1, t0\n\tfence" ::: "t0", "memory");
	return 0;
}
