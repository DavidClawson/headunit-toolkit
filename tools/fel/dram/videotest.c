/* videotest.c: the display path for decoded video (docs/video-decode.md §4.4, option 2).

   - DE2 mixer 0 channel 0 (VI layer) shows NV12 with the DE's own YUV->RGB (CSC), under
     channel 1 (UI layer), which becomes ARGB so our own drawing can sit on top of the video.
   - The panel is portrait in memory, so each landscape 1280x720 frame is turned 90 degrees as
     NV12 on the CPU (bytes for luma, CbCr pairs for chroma) into one of two buffers.
   1. A still: the NV12 colour-bar pattern through the VI layer (rotate timed).
   2. Playback: the 24-frame p_high clip, looped, VE decode -> rotate -> VI flip, timed per stage.
   Register facts from Linux sun8i_mixer/vi_layer/csc (D1: CCSC_D1_MIXER0_LAYOUT); not a port. */
#include "lib.h"
#include "display.h"
#include "gfx.h"
#include "h264dec.h"
#include "vdec_vectors.h"

#define MIXER   0x05100000u
#define BLD     (MIXER + 0x1000)
#define VI_CH   (MIXER + 0x2000)
#define UI_CH   (MIXER + 0x3000)
#define CSC0    (MIXER + 0xAA050)
#define VSU0    (MIXER + 0x20000)
#define SIZE(w, h) ((((uint32_t)(h) - 1) << 16) | ((uint32_t)(w) - 1))

#define W 1280                       /* decoded, landscape */
#define H 720
#define PW 720                       /* panel buffer, portrait */
#define PH 1280
#define DEC_MEM   0x42000000u
#define DEC_SIZE  0x01000000u
#define ROT0      0x43000000u        /* two rotated NV12 buffers: luma PW*PH, then CbCr */
#define ROT1      0x43200000u
#define SRC_NV12  0x43400000u        /* the still pattern, landscape */

static char *cat(char *p, const char *t) { while (*t) *p++ = *t++; *p = 0; return p; }
static char *dec(char *p, uint32_t v) { char t[12]; int n = 0; do t[n++] = (char)('0' + v % 10); while (v /= 10); while (n) *p++ = t[--n]; *p = 0; return p; }
static char *dec1(char *p, uint32_t tenths) { p = dec(p, tenths / 10); *p++ = '.'; *p++ = (char)('0' + tenths % 10); *p = 0; return p; }

/* BT.601 limited range -> RGB, 10-bit fixed point (1.164, 1.596, 0.392, 0.813, 2.018), with the
   -16/-128 offsets folded into the constant column, as the DE2 CSC wants: R,G,B rows of {Y, U, V, const} */
static void csc_setup(void)
{
	static const int32_t m[3][3] = { { 1192, 0, 1634 }, { 1192, -401, -833 }, { 1192, 2066, 0 } };
	for (int r = 0; r < 3; r++) {
		int32_t c = -(m[r][0] * 16 + m[r][1] * 128 + m[r][2] * 128);    /* in 1/1024 units of the output */
		for (int k = 0; k < 3; k++) wr32(CSC0 + 0x10 + 4u * (uint32_t)(r * 4 + k), (uint32_t)m[r][k]);
		wr32(CSC0 + 0x10 + 4u * (uint32_t)(r * 4 + 3), (uint32_t)c);          /* constant: same 10-bit scale */
	}
	wr32(CSC0, 1);
}

static void vi_show(uint32_t buf)
{
	wr32(VI_CH + 0x18, buf);                         /* plane 0: Y */
	wr32(VI_CH + 0x1C, buf + PW * PH);               /* plane 1: CbCr */
	wr32(MIXER + 0x8, 1);                            /* latch at the next frame */
}

static void video_layers_up(uint32_t first)
{
	wr32(VSU0, 0);                                   /* VI scaler off: 1:1 */
	wr32(VI_CH + 0x00, (8u << 8) | 1u);              /* NV12, enabled */
	wr32(VI_CH + 0x04, SIZE(PW, PH));
	wr32(VI_CH + 0x08, 0);
	wr32(VI_CH + 0x0C, PW);                          /* Y pitch */
	wr32(VI_CH + 0x10, PW);                          /* CbCr pitch (pairs x 2 bytes) */
	wr32(VI_CH + 0xE8, SIZE(PW, PH));                /* overlay size */
	wr32(VI_CH + 0xF0, 0); wr32(VI_CH + 0xF4, 0); wr32(VI_CH + 0xF8, 0); wr32(VI_CH + 0xFC, 0);
	wr32(MIXER + 0xAA090, 0xffu << 24);              /* FCC global alpha for the VI layer (DE2 on D1) */
	csc_setup();
	/* UI layer becomes ARGB8888 with per-pixel alpha (mode 2: pixel x global) */
	wr32(UI_CH + 0x00, (0xffu << 24) | (0u << 8) | (2u << 1) | 1u);
	/* blender: pipe 0 = channel 0 (VI, bottom), pipe 1 = channel 1 (UI, top) */
	wr32(BLD + 0x08, SIZE(PW, PH)); wr32(BLD + 0x0C, 0);
	wr32(BLD + 0x18, SIZE(PW, PH)); wr32(BLD + 0x1C, 0);
	wr32(BLD + 0x80, (0u << 0) | (1u << 4));
	wr32(BLD + 0x00, (1u << 9) | (1u << 8) | 1u);
	vi_show(first);
}

/* landscape NV12 (W x H) -> portrait NV12 (PW x PH): screen (sx, sy) = buffer (719 - sy, sx) */
static void nv12_rotate(const uint8_t *sy_, const uint8_t *suv, uint8_t *dy, uint8_t *duv)
{
	for (int by = 0; by < H; by += 16)                /* luma, 16x16 tiles */
		for (int bx = 0; bx < W; bx += 16)
			for (int y = by; y < by + 16; y++) {
				const uint8_t *s = sy_ + y * W + bx;
				uint8_t *d = dy + bx * PW + (PW - 1 - y);
				for (int x = 0; x < 16; x++) d[x * PW] = s[x];
			}
	const uint16_t *cs = (const uint16_t *)suv; uint16_t *cd = (uint16_t *)duv;
	for (int by = 0; by < H / 2; by += 8)             /* chroma pairs: 640 x 360 -> 360 x 640 */
		for (int bx = 0; bx < W / 2; bx += 8)
			for (int y = by; y < by + 8; y++) {
				const uint16_t *s = cs + y * (W / 2) + bx;
				uint16_t *d = cd + bx * (PW / 2) + (PW / 2 - 1 - y);
				for (int x = 0; x < 8; x++) d[x * (PW / 2)] = s[x];
			}
}

static void make_pattern(uint8_t *nv)
{
	static const uint8_t bars[8][3] = { {235,128,128}, {210,16,146}, {170,166,16}, {145,54,34},
	                                    {106,202,222}, {81,90,240}, {41,240,110}, {16,128,128} };
	uint8_t *uv = nv + W * H;
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++) {
			int b = x * 8 / W, ramp = y >= H * 3 / 4;
			nv[y * W + x] = ramp ? (uint8_t)(16 + x * 219 / (W - 1)) : bars[b][0];
			if (!(y & 1) && !(x & 1)) { uv[(y >> 1) * W + x] = ramp ? 128 : bars[b][1]; uv[(y >> 1) * W + x + 1] = ramp ? 128 : bars[b][2]; }
		}
}

/* the UI layer: transparent, with a translucent status bar at the top of the screen */
static void overlay(const char *l1, const char *l2)
{
	gfx_target(FB0);
	gfx_fill(0, 0, GW, 84, 0xC0101830);
	gfx_text(20, 6, l1, &font16x32, 1, 0xFF40FF60);
	gfx_text(20, 44, l2, &font16x32, 1, 0xFFFFFFFF);
	dcache_flush();
}

static h264dec D;

int main(void)
{
	log_reset();
	if (display_up(FB0)) logf("display failed\n");
	display_brightness(10);
	dcache_enable();
	gfx_target(FB0);
	gfx_clear(0x00000000);                           /* fully transparent once the UI layer is ARGB */
	/* 1. still pattern */
	uint8_t *src = (uint8_t *)(uintptr_t)SRC_NV12;
	make_pattern(src);
	uint32_t t0 = ticks();
	nv12_rotate(src, src + W * H, (uint8_t *)(uintptr_t)ROT0, (uint8_t *)(uintptr_t)(ROT0 + PW * PH));
	uint32_t rot_us = (ticks() - t0) / TICKS_PER_US;
	t0 = ticks();
	dcache_flush();
	uint32_t fl_us = (ticks() - t0) / TICKS_PER_US;
	video_layers_up(ROT0);
	char a[120], *p = cat(a, "VI layer: NV12 colour bars, rotated by the CPU in "); p = dec1(p, rot_us / 100); p = cat(p, " ms");
	char b2[120]; p = cat(b2, "flush "); p = dec(p, fl_us); p = cat(p, " us.  Bars + grey ramp below, under a translucent UI bar");
	overlay(a, b2);
	logf("still: rotate %u us, flush %u us\n", rot_us, fl_us);
	udelay(4000000);

	/* 2. playback */
	ve_clock_on();
	const vdec_seq *q = &vdec_seqs[0];
	if (h264dec_init(&D, DEC_MEM, DEC_SIZE, W, H)) { logf("h264dec_init failed\n"); return 1; }
	uint32_t n = 0, sum_dec = 0, sum_rot = 0, sum_all = 0, max_all = 0;
	uint32_t start = ticks(), last_line = 0;
	int back = 1;
	for (int loop = 0; loop < 6; loop++) {
		int pos = 0, len, open = 0; const uint8_t *nal;
		for (;;) {
			nal = h264_next_nal(q->data, q->len, &pos, &len);
			int t = nal ? nal[0] & 31 : 0;
			if (open && (!nal || t == 7 || t == 8 || t == 9 || ((t == 1 || t == 5) && (nal[1] & 0x80)))) {
				uint32_t tf = ticks();
				int sl = h264dec_finish(&D);
				open = 0;
				dcache_flush();                          /* drop stale lines of the VE's output */
				uint32_t td = ticks();
				uint32_t dst = back ? ROT1 : ROT0;
				nv12_rotate((const uint8_t *)(uintptr_t)D.slot_luma[sl], (const uint8_t *)(uintptr_t)D.slot_chroma[sl],
				            (uint8_t *)(uintptr_t)dst, (uint8_t *)(uintptr_t)(dst + PW * PH));
				dcache_flush();
				uint32_t tr = ticks();
				vi_show(dst);
				display_vblank_wait();                   /* the shown buffer is in use from here */
				back ^= 1;
				uint32_t te = ticks();
				uint32_t r_us = (tr - td) / TICKS_PER_US, all = (te - tf) / TICKS_PER_US + D.last_us;
				sum_rot += r_us; sum_all += all; if (all > max_all) max_all = all;
				n++;
				(void)tf;
				if (ticks() - last_line > 500u * 1000u * TICKS_PER_US) {
					last_line = ticks();
					uint32_t el = (ticks() - start) / TICKS_PER_US / 1000;
					char l1[120], l2[140];
					p = cat(l1, "CarPlay path: VE decode -> CPU rotate -> VI layer   frame "); p = dec(p, n);
					p = cat(p, "  "); p = dec1(p, el ? n * 10000 / el : 0); p = cat(p, " fps");
					p = cat(l2, "per frame: decode "); p = dec1(p, sum_dec / n / 100); p = cat(p, " ms, rotate "); p = dec1(p, sum_rot / n / 100);
					p = cat(p, " ms, all incl. vsync "); p = dec1(p, sum_all / n / 100); p = cat(p, " ms (max "); p = dec1(p, max_all / 100); p = cat(p, ")");
					overlay(l1, l2);
				}
			}
			if (!nal) break;
			int r = h264dec_nal(&D, nal, len);
			if (r == 1) { open = 1; sum_dec += D.last_us; }
			if (r < 0) logf("NAL %d error %d\n", t, r);
		}
	}
	uint32_t el = (ticks() - start) / TICKS_PER_US / 1000;
	logf("playback: %u frames in %u ms = %u.%u fps; per frame decode %u us, rotate %u us, all %u us (max %u); errors %u\n",
	     n, el, el ? n * 1000 / el : 0, el ? (n * 10000 / el) % 10 : 0, sum_dec / n, sum_rot / n, sum_all / n, max_all, D.n_errors);
	char l1[120], l2[140];
	p = cat(l1, "done: "); p = dec(p, n); p = cat(p, " frames, "); p = dec1(p, el ? n * 10000 / el : 0); p = cat(p, " fps (vsync-locked)");
	p = cat(l2, "decode "); p = dec1(p, sum_dec / n / 100); p = cat(p, " ms + rotate "); p = dec1(p, sum_rot / n / 100); p = cat(p, " ms per frame");
	overlay(l1, l2);
	__asm__ volatile("li t0, 0x109\n\tcsrw 0x7c1, t0\n\tfence" ::: "t0", "memory");
	return 0;
}
