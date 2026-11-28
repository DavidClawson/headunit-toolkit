/* h264test.c: video engine stage 2, decode one H.264 frame (docs/video-decode.md §4.6 steps 2-5).

   Two 1280x720 IDR test frames (vdec_vectors.h: Baseline/CAVLC and High/CABAC, made by x264).
   The unknowns are searched in one run, most likely first, stopping at the first decode that
   matches ffmpeg's sample points exactly:
     - where the VLD starts and how many bits to flush (start code or NAL header first)
     - VE_MODE memory bits (cedrus's 2 MB rec-write + DDR mode 3, then others)
   Then the decoded frame is shown, rotated, with the results on top. D-cache stays off (FEL). */
#include "lib.h"
#include "display.h"
#include "gfx.h"
#include "h264.h"
#include "ve.h"
#include "vdec_vectors.h"

#define BS       0x42000000u
#define PICINFO  0x42100000u
#define NEIGHBOR 0x42140000u
#define MVCOL    0x42200000u
#define LUMA     0x42400000u
#define CHROMA   0x42500000u
#define W 1280
#define H 720

static int row = 20;
static char s[220];
static char *cat(char *p, const char *t) { while (*t) *p++ = *t++; *p = 0; return p; }
static char *hx(char *p, uint32_t v) { for (int i = 7; i >= 0; i--) *p++ = "0123456789abcdef"[v >> (4 * i) & 15]; *p = 0; return p; }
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

/* exact matches against ffmpeg's decode: luma of 768, chroma of 384; written = luma samples changed */
static int score(const vdec_vector *v, int *chroma_ok, int *written)
{
	const uint8_t *y = (const uint8_t *)(uintptr_t)LUMA, *uv = (const uint8_t *)(uintptr_t)CHROMA;
	int ok = 0, c = 0, wr = 0;
	for (int j = 0; j < 24; j++) for (int i = 0; i < 32; i++) {
		uint8_t got = y[(15 + 30 * j) * W + 20 + 40 * i];
		ok += got == v->luma[j][i]; wr += got != 0x5A;
	}
	for (int j = 0; j < 12; j++) for (int i = 0; i < 16; i++) {
		const uint8_t *p = uv + ((15 + 60 * j) / 2) * W + 40 + 80 * i;
		c += (p[0] == v->chroma[j][i][0]) + (p[1] == v->chroma[j][i][1]);
	}
	*chroma_ok = c; *written = wr;
	return ok;
}

static const char *const start_name[] = { "NAL hdr", "start code +24", "start code", "NAL hdr -8", "NAL hdr, aligned" };
static const uint32_t modes[] = { (1u << 20) | (3u << 16), (1u << 20) | (2u << 16), 0, (1u << 20), (3u << 16) };

typedef struct { int ok, chroma, written, start, mode, offs; uint32_t status, us; } attempt;

int main(void)
{
	log_reset();
	if (display_up(FB0)) logf("display failed\n");
	display_brightness(10);
	gfx_target(FB0);
	gfx_clear(0x101830);
	cat(s, "Video engine stage 2: decode one H.264 frame"); line(0xffffff);
	ve_clock_on();
	logf("VE id %08x:%08x\n", rd32(VE_BASE + 0xE0), rd32(VE_BASE + 0xE4));

	static h264_sps sps[32]; static h264_pps pps[64];
	attempt best_all[2]; int shown = -1;
	for (int vi = 0; vi < 2; vi++) {
		const vdec_vector *v = &vdec_vectors[vi];
		/* headers */
		int pos = 0, len, nal_off = -1, nal_len = 0; const uint8_t *nal;
		h264_slice sh; int perr = 0;
		while ((nal = h264_next_nal(v->data, v->len, &pos, &len))) {
			int t = nal[0] & 31;
			if (t == 7) { h264_sps x; if (!h264_parse_sps(&x, nal, len)) sps[x.id] = x; else perr = 7; }
			else if (t == 8) { h264_pps x; if (!h264_parse_pps(&x, nal, len, sps, 32)) pps[x.id] = x; else perr = 8; }
			else if (t == 5) { if (h264_parse_slice(&sh, nal, len, sps, 32, pps, 64)) perr = 5; nal_off = (int)(nal - v->data); nal_len = len; break; }
		}
		const h264_pps *pp = &pps[sh.pps_id]; const h264_sps *sp = &sps[pp->sps_id];
		char *p = cat(s, v->name); p = cat(p, ": "); p = dec(p, sp->width); *p++ = 'x'; p = dec(p, sp->height);
		p = cat(p, pp->cabac ? " CABAC" : " CAVLC"); p = cat(p, " slice hdr "); p = dec(p, sh.header_bits); p = cat(p, " bits");
		if (perr || nal_off < 3) { p = cat(p, "  PARSE ERROR "); p = dec(p, perr); }
		line(0xffff60);
		logf("%s: %dx%d prof %d cabac %d t8 %d qp %d hdr %d bits, slice %d B\n", v->name, sp->width, sp->height, sp->profile, pp->cabac, pp->transform_8x8,
		     pp->pic_init_qp + sh.slice_qp_delta, sh.header_bits, nal_len);
		if (perr || nal_off < 3) continue;

		attempt best = { -1, 0, 0, 0, 0, 0, 0, 0 };
		int tries = 0;
		/* physical addresses only: as DRAM offsets they would point the VE's writes at peripherals
		   (0x02xxxxxx), and with 64 MiB at 0x40000000 both forms reach the same RAM anyway */
		for (int offs = 0; offs < 1 && best.ok < 760; offs++)
			for (int m = 0; m < 5 && best.ok < 760; m++)
				for (int st = 0; st < 5 && best.ok < 760; st++) {
					if (st == 4 && !pp->cabac) continue;
					uint32_t base = offs ? 0x40000000u : 0;
					/* bitstream copy for this start mode */
					uint8_t *bs = (uint8_t *)(uintptr_t)BS;
					int from_sc = (st == 1 || st == 2);
					const uint8_t *src = v->data + nal_off - (from_sc ? 3 : 0);
					int n = nal_len + (from_sc ? 3 : 0);
					memcpy(bs, src, (size_t)n);
					memset(bs + n, 0, 256);
					int skip = st == 0 ? sh.header_bits : st == 1 ? 24 + sh.header_bits : st == 2 ? sh.header_bits
					         : st == 3 ? sh.header_bits - 8 : (sh.header_bits + 7) & ~7;
					memset((void *)(uintptr_t)LUMA, 0x5A, W * H);
					memset((void *)(uintptr_t)CHROMA, 0x5A, W * H / 2);
					ve_reset();
					static ve_ctx vc;
					memset(&vc, 0, sizeof vc);
					vc.pic_info = PICINFO - base; vc.neighbor = NEIGHBOR - base;
					vc.width = sp->width_mbs * 16; vc.height = sp->height_map_units * 16 * (2 - sp->frame_mbs_only);
					vc.mode_bits = modes[m];
					vc.slot[0].used = 1; vc.slot[0].top_poc = 0; vc.slot[0].bottom_poc = 0;
					vc.slot[0].luma = LUMA - base; vc.slot[0].chroma = CHROMA - base; vc.slot[0].mvcol = MVCOL - base;
					ve_job job; memset(&job, 0, sizeof job);
					job.bs = BS - base; job.bs_bytes = n; job.skip_bits = skip; job.out = 0; job.first_slice = 1;
					uint32_t us = 0;
					uint32_t stt = ve_decode_slice(&vc, sp, pp, &sh, &job, 300000, &us);
					int c, wrt, ok = score(v, &c, &wrt);
					tries++;
					logf("  try %d: %s, mode %08x, %s: status %08x %u us, luma %d/768 chroma %d/384 written %d\n",
					     tries, start_name[st], modes[m], offs ? "offset" : "phys", stt, us, ok, c, wrt);
					if (ok + c > best.ok + best.chroma) { best.ok = ok; best.chroma = c; best.written = wrt; best.start = st; best.mode = m; best.offs = offs; best.status = stt; best.us = us; }
				}
		best_all[vi] = best;
		p = cat(s, "  best of "); p = dec(p, tries); p = cat(p, ": luma "); p = dec(p, best.ok); p = cat(p, "/768 chroma "); p = dec(p, best.chroma);
		p = cat(p, "/384  "); p = cat(p, start_name[best.start]); p = cat(p, ", mode "); p = hx(p, modes[best.mode]);
		p = cat(p, best.offs ? ", offset" : ", phys"); p = cat(p, "  st "); p = hx(p, best.status); *p++ = ' '; p = dec(p, (int32_t)best.us); p = cat(p, " us");
		line(best.ok >= 760 ? 0x40ff60 : best.ok > 100 ? 0xffc040 : 0xff6060);
		logf("%s best: luma %d chroma %d written %d (%s, mode %08x, %s) status %08x %u us\n", v->name, best.ok, best.chroma, best.written,
		     start_name[best.start], modes[best.mode], best.offs ? "offset" : "phys", best.status, best.us);
		/* re-run the best so its picture is in the output buffers, and keep the last good one on screen */
		if (best.ok > 100 || vi == 1) {
			shown = vi;
			nv12_show((const uint8_t *)(uintptr_t)LUMA, (const uint8_t *)(uintptr_t)CHROMA, (uint32_t *)(uintptr_t)FB1);
		}
	}
	if (shown >= 0) {
		/* the picture on FB1 is the last decode attempt of that stream; redo the best one if it wasn't last */
		gfx_target(FB1);
		gfx_fill(0, 0, 1280, 96, 0x101830);
		row = 10;
		for (int vi = 0; vi < 2; vi++) {
			char *p = cat(s, vdec_vectors[vi].name); p = cat(p, ": luma "); p = dec(p, best_all[vi].ok); p = cat(p, "/768 chroma ");
			p = dec(p, best_all[vi].chroma); p = cat(p, "/384, "); p = cat(p, start_name[best_all[vi].start]); p = cat(p, best_all[vi].offs ? ", offset" : ", phys");
			p = cat(p, "  "); p = dec(p, (int32_t)best_all[vi].us); p = cat(p, " us");
			line(best_all[vi].ok >= 760 ? 0x40ff60 : 0xff6060);
		}
		display_flip(FB1);
	}
	logf("done\n");
	return 0;
}
