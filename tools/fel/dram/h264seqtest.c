/* h264seqtest.c: video engine stage 2b, frame sequences (docs/video-decode.md).

   Two 24-frame 1280x720 x264 clips from vdec_vectors.h, decoded through h264dec.c:
     p_high: High, P frames, 3 references, weighted prediction (like CarPlay)
     b_main: Main, B frames, 2 slices per frame, an IDR every 12 frames
   Every decoded frame is compared with ffmpeg's decode at 1,152 sample points and shown. */
#include "lib.h"
#include "display.h"
#include "gfx.h"
#include "h264dec.h"
#include "vdec_vectors.h"

#define W 1280
#define H 720
#define MEM  0x42000000u
#define MEMSZ 0x01C00000u

static int row;
static char s[220];
static char *cat(char *p, const char *t) { while (*t) *p++ = *t++; *p = 0; return p; }
static char *dec(char *p, int32_t v) { if (v < 0) { *p++ = '-'; v = -v; } char t[12]; int n = 0; do t[n++] = (char)('0' + v % 10); while (v /= 10); while (n) *p++ = t[--n]; *p = 0; return p; }
static void line(uint32_t c) { gfx_fill(10, row - 2, 1260, 34, 0x101830); gfx_text(20, row, s, &font16x32, 1, c); row += 36; }

static inline uint32_t yuv(int y, int u, int v)
{
	int c = 298 * (y - 16) + 128, d = u - 128, e = v - 128;
	int r = (c + 409 * e) >> 8, g = (c - 100 * d - 208 * e) >> 8, b = (c + 516 * d) >> 8;
	r = r < 0 ? 0 : r > 255 ? 255 : r; g = g < 0 ? 0 : g > 255 ? 255 : g; b = b < 0 ? 0 : b > 255 ? 255 : b;
	return (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
}
static void nv12_show(const uint8_t *nv, const uint8_t *uv, uint32_t *fb)
{
	for (int ty = 0; ty < H; ty += 16)
		for (int tx = 0; tx < W; tx += 16)
			for (int sy = ty; sy < ty + 16; sy++) {
				const uint8_t *yl = nv + sy * W, *cl = uv + (sy >> 1) * W;
				uint32_t *o = fb + (719 - sy);
				for (int sx = tx; sx < tx + 16; sx++) o[sx * 720] = yuv(yl[sx], cl[sx & ~1], cl[sx | 1]);
			}
}

static h264dec D;
static int idr_base, total, frames_ok, frames_bad, worst_luma, worst_chroma;
static const vdec_seq *Q;

static void finished(void)
{
	int sl = h264dec_finish(&D);
	if (sl < 0) return;
	dcache_flush();                                      /* the VE wrote the frame: drop stale lines */
	int di = idr_base + D.pic[sl].poc / 2;
	const uint8_t *y = (const uint8_t *)(uintptr_t)D.slot_luma[sl], *uv = (const uint8_t *)(uintptr_t)D.slot_chroma[sl];
	int lok = 0, cok = 0;
	if (di >= 0 && di < Q->frames) {
		for (int j = 0; j < 24; j++) for (int i = 0; i < 32; i++) lok += y[(15 + 30 * j) * W + 20 + 40 * i] == Q->luma[di][j][i];
		for (int j = 0; j < 12; j++) for (int i = 0; i < 16; i++) {
			const uint8_t *p = uv + ((15 + 60 * j) / 2) * W + 40 + 80 * i;
			cok += (p[0] == Q->chroma[di][j][i][0]) + (p[1] == Q->chroma[di][j][i][1]);
		}
	}
	total++;
	if (lok == 768 && cok == 384) frames_ok++; else frames_bad++;
	if (lok < worst_luma) worst_luma = lok;
	if (cok < worst_chroma) worst_chroma = cok;
	logf("  frame %d: slot %d poc %d -> display %d: luma %d/768 chroma %d/384  %u us  st %08x  err %u/%d\n",
	     total - 1, sl, D.pic[sl].poc, di, lok, cok, D.last_us, D.last_status, D.n_errors, D.last_err);
	nv12_show(y, uv, (uint32_t *)(uintptr_t)FB1);
	gfx_target(FB1);
	row = 10;
	char *p = cat(s, Q->name); p = cat(p, " frame "); p = dec(p, total - 1); p = cat(p, " (display "); p = dec(p, di);
	p = cat(p, "): luma "); p = dec(p, lok); p = cat(p, "/768 chroma "); p = dec(p, cok); p = cat(p, "/384  ");
	p = dec(p, (int32_t)D.last_us); p = cat(p, " us");
	line(lok == 768 && cok == 384 ? 0x40ff60 : 0xff6060);
	dcache_flush();
	display_flip(FB1);
}

int main(void)
{
	log_reset();
	if (display_up(FB0)) logf("display failed\n");
	display_brightness(10);
	dcache_enable();
	ve_clock_on();
	char res[2][160];
	for (int q = 0; q < 2; q++) {
		Q = &vdec_seqs[q];
		if (h264dec_init(&D, MEM, MEMSZ, W, H)) { logf("h264dec_init failed\n"); break; }
		idr_base = total = frames_ok = frames_bad = 0; worst_luma = 768; worst_chroma = 384;
		logf("%s: %d frames, %d bytes, %d slots\n", Q->name, Q->frames, Q->len, D.nslots);
		uint32_t t0 = ticks(), busy_us = 0;
		int pos = 0, len, open = 0; const uint8_t *nal;
		while ((nal = h264_next_nal(Q->data, Q->len, &pos, &len))) {
			int t = nal[0] & 31;
			if (open && (t == 7 || t == 8 || t == 9 || ((t == 1 || t == 5) && (nal[1] & 0x80)))) { finished(); open = 0; }
			if (t == 5 && (nal[1] & 0x80)) idr_base = total;
			int r = h264dec_nal(&D, nal, len);
			if (r == 1) { open = 1; busy_us += D.last_us; }
			if (r < 0) logf("  NAL type %d: error %d (status %08x)\n", t, r, D.last_status);
		}
		if (open) finished();
		uint32_t ms = (ticks() - t0) / 24000;
		char *p = cat(res[q], Q->name); p = cat(p, ": "); p = dec(p, frames_ok); *p++ = '/'; p = dec(p, total);
		p = cat(p, " frames exact, worst luma "); p = dec(p, worst_luma); p = cat(p, " chroma "); p = dec(p, worst_chroma);
		p = cat(p, ", VE "); p = dec(p, (int32_t)(busy_us / (total ? (uint32_t)total : 1u))); p = cat(p, " us/frame (max "); p = dec(p, (int32_t)D.max_us); p = cat(p, ")");
		logf("%s  [%u ms total incl. display]  errors %u\n", res[q], ms, D.n_errors);
	}
	/* leave p_high's first three frames in slots 0-2 for a dump over FEL (DUMP lines) */
	Q = &vdec_seqs[0];
	if (!h264dec_init(&D, MEM, MEMSZ, W, H)) {
		int pos = 0, len, open = 0, pics = 0; const uint8_t *nal;
		while ((nal = h264_next_nal(Q->data, Q->len, &pos, &len)) && pics < 3) {
			int t = nal[0] & 31;
			if (open && (t == 7 || t == 8 || t == 9 || ((t == 1 || t == 5) && (nal[1] & 0x80)))) { h264dec_finish(&D); open = 0; pics++; if (pics == 3) break; }
			if (h264dec_nal(&D, nal, len) == 1) open = 1;
		}
		dcache_flush();
		for (int i = 0; i < 3; i++) logf("DUMP slot %d luma %08x chroma %08x poc %d\n", i, D.slot_luma[i], D.slot_chroma[i], D.pic[i].poc);
	}
	gfx_target(FB1);
	row = 50;
	for (int q = 0; q < 2; q++) { cat(s, res[q]); line(0xffffff); }
	dcache_flush();
	logf("done\n");
	__asm__ volatile("li t0, 0x109\n\tcsrw 0x7c1, t0\n\tfence" ::: "t0", "memory");   /* FEL's cache setting */
	return 0;
}
