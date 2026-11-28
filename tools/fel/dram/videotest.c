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
#include "video.h"

#define W 1280                       /* decoded, landscape */
#define H 720
#define PW 720                       /* panel buffer, portrait */
#define PH 1280
#define DEC_MEM   0x42000000u
#define DEC_SIZE  0x01000000u
#define ROT0 VID_ROT0
#define ROT1 VID_ROT1
#define SRC_NV12  0x43400000u        /* the still pattern, landscape */

static char *cat(char *p, const char *t) { while (*t) *p++ = *t++; *p = 0; return p; }
static char *dec(char *p, uint32_t v) { char t[12]; int n = 0; do t[n++] = (char)('0' + v % 10); while (v /= 10); while (n) *p++ = t[--n]; *p = 0; return p; }
static char *dec1(char *p, uint32_t tenths) { p = dec(p, tenths / 10); *p++ = '.'; *p++ = (char)('0' + tenths % 10); *p = 0; return p; }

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

	/* why does display_vblank_wait() time out? look at the TCON status flag around a wait */
	{
		uint32_t a0 = rd32(0x05461000u + 0x04), t1 = ticks();
		int r = display_vblank_wait();
		logf("vblank wait: %d after %u us; TCON GINT0 before %08x after %08x\n", r, (ticks() - t1) / TICKS_PER_US, a0, rd32(0x05461000u + 0x04));
	}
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
				video_show(dst);                            /* latched by the DE at its next frame; the other buffer is */
				                                         /* rewritten only after a whole decode + rotate (>16.7 ms) */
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
