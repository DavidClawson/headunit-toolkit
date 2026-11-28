/* h264dec.c: see h264dec.h. */
#ifdef HOST_TEST
#include "test/host_stub.h"
#else
#include "lib.h"
#endif
#include "h264dec.h"

int h264dec_init(h264dec *d, uint32_t mem, uint32_t size, int width, int height)
{
	memset(d, 0, sizeof *d);
	uint32_t w = (uint32_t)(width + 15) & ~15u, h = (uint32_t)(height + 15) & ~15u;
	uint32_t luma = w * h, chroma = luma / 2, mv = (w / 16) * (h / 16) * 16 * 2 * 2;   /* covers direct_8x8 = 0 */
	uint32_t a = mem;
	d->bs_addr = a; d->bs_cap = 1u << 20; a += d->bs_cap;
	d->ve.pic_info = a; a += (ve_pic_info_size((int)h) + 0xFFF) & ~0xFFFu;
	a = (a + 0x3FFF) & ~0x3FFFu; d->ve.neighbor = a; a += 32 * 1024;
	for (int i = 0; i < H264DEC_SLOTS; i++) {
		uint32_t need = ((luma + 0xFFF) & ~0xFFFu) + ((chroma + 0xFFF) & ~0xFFFu) + ((mv + 0xFFF) & ~0xFFFu);
		if (a + need > mem + size) break;
		d->slot_luma[i] = a; a += (luma + 0xFFF) & ~0xFFFu;
		d->slot_chroma[i] = a; a += (chroma + 0xFFF) & ~0xFFFu;
		d->slot_mvcol[i] = a; a += (mv + 0xFFF) & ~0xFFFu;
		d->nslots = i + 1;
	}
	d->ve.width = (int)w; d->ve.height = (int)h;
	d->ve.mode_bits = (1u << 20) | (3u << 16);          /* bench-verified (video-decode.md §4.8) */
	d->cur = -1; d->held = -1; d->max_long_idx = -1;
	return d->nslots >= 3 ? 0 : -1;
}

static const h264_sps *sps_of(h264dec *d, const h264_slice *sh)
{
	const h264_pps *p = &d->pps[sh->pps_id];
	return p->valid && d->sps[p->sps_id].valid ? &d->sps[p->sps_id] : 0;
}

static void unref_all(h264dec *d) { for (int i = 0; i < d->nslots; i++) d->pic[i].ref = 0; }

/* POC (§8.2.1), frames only */
static int32_t compute_poc(h264dec *d, const h264_sps *sps, const h264_slice *sh)
{
	if (sps->poc_type == 0) {
		if (sh->idr) { d->prev_poc_msb = 0; d->prev_poc_lsb = 0; }
		int max = 1 << sps->log2_max_poc_lsb, msb;
		if (sh->poc_lsb < d->prev_poc_lsb && d->prev_poc_lsb - sh->poc_lsb >= max / 2) msb = d->prev_poc_msb + max;
		else if (sh->poc_lsb > d->prev_poc_lsb && sh->poc_lsb - d->prev_poc_lsb > max / 2) msb = d->prev_poc_msb - max;
		else msb = d->prev_poc_msb;
		int32_t top = msb + sh->poc_lsb, bot = top + sh->delta_poc_bottom;
		if (sh->nal_ref_idc) { d->prev_poc_msb = msb; d->prev_poc_lsb = sh->poc_lsb; }   /* mmco5 fixed up in finish */
		return top < bot ? top : bot;
	}
	/* type 2 (type 1 is rejected before this) */
	int max_fn = 1 << sps->log2_max_frame_num, off;
	if (sh->idr) off = 0;
	else if (d->prev_frame_num > sh->frame_num) off = d->prev_frame_num_offset + max_fn;
	else off = d->prev_frame_num_offset;
	d->prev_frame_num_offset = off;
	d->prev_frame_num = sh->frame_num;
	if (sh->idr) return 0;
	return sh->nal_ref_idc ? 2 * (off + sh->frame_num) : 2 * (off + sh->frame_num) - 1;
}

static void update_wrap(h264dec *d, const h264_sps *sps, int cur_fn)
{
	int max_fn = 1 << sps->log2_max_frame_num;
	for (int i = 0; i < d->nslots; i++)
		if (d->pic[i].ref == 1) d->pic[i].frame_num_wrap = d->pic[i].frame_num > cur_fn ? d->pic[i].frame_num - max_fn : d->pic[i].frame_num;
}

/* reference lists (§8.2.4) into slot numbers; returns lengths via the arrays' fill */
static void sort_by(int *a, int n, const int *key, int desc)
{
	for (int i = 1; i < n; i++) { int x = a[i], k = key[x], j = i - 1; while (j >= 0 && (desc ? key[a[j]] < k : key[a[j]] > k)) { a[j + 1] = a[j]; j--; } a[j + 1] = x; }
}

static int build_lists(h264dec *d, const h264_sps *sps, const h264_slice *sh, int32_t cur_poc, uint8_t l0[32], uint8_t l1[32])
{
	int st[H264DEC_SLOTS], lt[H264DEC_SLOTS], ns = 0, nl = 0, key[H264DEC_SLOTS] = { 0 }, lkey[H264DEC_SLOTS] = { 0 };
	for (int i = 0; i < d->nslots; i++) {
		if (i == d->cur) continue;
		if (d->pic[i].ref == 1) st[ns++] = i;
		else if (d->pic[i].ref == 2) lt[nl++] = i;
	}
	for (int i = 0; i < d->nslots; i++) { key[i] = sh->slice_type == H264_B ? d->pic[i].poc : d->pic[i].frame_num_wrap; lkey[i] = d->pic[i].long_idx; }
	sort_by(lt, nl, lkey, 0);
	int list[2][32], len[2] = { 0, 0 };
	if (sh->slice_type != H264_B) {
		sort_by(st, ns, key, 1);                           /* PicNum descending */
		for (int i = 0; i < ns && len[0] < 32; i++) list[0][len[0]++] = st[i];
		for (int i = 0; i < nl && len[0] < 32; i++) list[0][len[0]++] = lt[i];
	} else {
		int before[H264DEC_SLOTS], after[H264DEC_SLOTS], nb = 0, na = 0;
		for (int i = 0; i < ns; i++) { if (d->pic[st[i]].poc < cur_poc) before[nb++] = st[i]; else after[na++] = st[i]; }
		sort_by(before, nb, key, 1); sort_by(after, na, key, 0);
		for (int i = 0; i < nb; i++) list[0][len[0]++] = before[i];
		for (int i = 0; i < na; i++) list[0][len[0]++] = after[i];
		for (int i = 0; i < na; i++) list[1][len[1]++] = after[i];
		for (int i = 0; i < nb; i++) list[1][len[1]++] = before[i];
		for (int i = 0; i < nl; i++) { list[0][len[0]++] = lt[i]; list[1][len[1]++] = lt[i]; }
		if (len[1] > 1 && len[0] == len[1]) {
			int same = 1; for (int i = 0; i < len[0]; i++) same &= list[0][i] == list[1][i];
			if (same) { int t = list[1][0]; list[1][0] = list[1][1]; list[1][1] = t; }
		}
	}
	/* modification (§8.2.4.3): the list is worked at length active + 1, then cut to active */
	int max_fn = 1 << sps->log2_max_frame_num;
	for (int l = 0; l < 2; l++) {
		int n = l ? sh->n_mod_l1 : sh->n_mod_l0, active = (l ? sh->num_ref_idx_l1 : sh->num_ref_idx_l0) + 1;
		const int (*m)[2] = l ? sh->mod_l1 : sh->mod_l0;
		int lst[33];
		for (int i = 0; i < 33; i++) lst[i] = i < len[l] ? list[l][i] : -1;
		int pred = sh->frame_num, idx = 0;
		for (int k = 0; k < n && idx < active; k++) {
			int pic = -1;
			if (m[k][0] < 2) {
				int no_wrap = m[k][0] == 0 ? pred - (m[k][1] + 1) : pred + (m[k][1] + 1);
				if (no_wrap < 0) no_wrap += max_fn;
				if (no_wrap >= max_fn) no_wrap -= max_fn;
				pred = no_wrap;
				int pn = no_wrap > sh->frame_num ? no_wrap - max_fn : no_wrap;
				for (int i = 0; i < d->nslots; i++) if (i != d->cur && d->pic[i].ref == 1 && d->pic[i].frame_num_wrap == pn) pic = i;
			} else if (m[k][0] == 2) {
				for (int i = 0; i < d->nslots; i++) if (i != d->cur && d->pic[i].ref == 2 && d->pic[i].long_idx == m[k][1]) pic = i;
			}
			if (pic < 0) return -20;
			for (int c = active; c > idx; c--) lst[c] = lst[c - 1];
			lst[idx++] = pic;
			int w = idx;
			for (int c = idx; c <= active; c++) if (lst[c] != pic) lst[w++] = lst[c];
		}
		int need = l == 0 ? (sh->slice_type != H264_I && sh->slice_type != H264_SI) : sh->slice_type == H264_B;
		if (need && lst[0] < 0) return -21;
		for (int i = 0; i < active && i < 32; i++) {
			int s = lst[i] >= 0 ? lst[i] : (lst[0] >= 0 ? lst[0] : 0);   /* missing refs: reuse the first */
			(l ? l1 : l0)[i] = (uint8_t)(s << 1);
		}
	}
	return 0;
}

static int alloc_slot(h264dec *d)
{
	for (int i = 0; i < d->nslots; i++) if (!d->pic[i].ref && !d->pic[i].busy && i != d->held) return i;
	/* none free: drop the oldest short-term reference (a broken stream; keeps going) */
	int o = -1;
	for (int i = 0; i < d->nslots; i++) if (i != d->held && d->pic[i].ref == 1 && (o < 0 || d->pic[i].seq < d->pic[o].seq)) o = i;
	if (o >= 0) d->pic[o].ref = 0;
	return o;
}

/* reference marking for the finished picture (§8.2.5) */
static void mark(h264dec *d, const h264_sps *sps)
{
	h264_slice *sh = &d->cur_sh;
	h264dec_pic *c = &d->pic[d->cur];
	int max_fn = 1 << sps->log2_max_frame_num;
	d->cur_mmco5 = 0;
	if (!sh->nal_ref_idc) { c->ref = 0; goto prev; }
	if (sh->idr) {
		for (int i = 0; i < d->nslots; i++) if (i != d->cur) d->pic[i].ref = 0;
		if (sh->long_term_ref) { c->ref = 2; c->long_idx = 0; d->max_long_idx = 0; }
		else { c->ref = 1; d->max_long_idx = -1; }
		goto prev;
	}
	int cur_long = 0;
	if (sh->adaptive_marking) {
		for (int k = 0; k < sh->n_mmco; k++) {
			int op = sh->mmco[k][0], a = sh->mmco[k][1], b = sh->mmco[k][2];
			int pn = sh->frame_num - (a + 1);               /* picNumX for ops 1 and 3 */
			for (int i = 0; i < d->nslots; i++) {
				h264dec_pic *p = &d->pic[i];
				if (i == d->cur) continue;
				if ((op == 1 || op == 3) && p->ref == 1 && p->frame_num_wrap == pn) {
					if (op == 1) p->ref = 0;
					else {
						for (int j = 0; j < d->nslots; j++) if (d->pic[j].ref == 2 && d->pic[j].long_idx == b) d->pic[j].ref = 0;
						p->ref = 2; p->long_idx = b;
					}
				}
				if (op == 2 && p->ref == 2 && p->long_idx == a) p->ref = 0;
				if (op == 4 && p->ref == 2 && p->long_idx > a - 1) p->ref = 0;
			}
			if (op == 4) d->max_long_idx = a - 1;
			if (op == 5) { for (int i = 0; i < d->nslots; i++) if (i != d->cur) d->pic[i].ref = 0; d->max_long_idx = -1; d->cur_mmco5 = 1; }
			if (op == 6) {
				for (int j = 0; j < d->nslots; j++) if (j != d->cur && d->pic[j].ref == 2 && d->pic[j].long_idx == b) d->pic[j].ref = 0;
				c->ref = 2; c->long_idx = b; cur_long = 1;
			}
		}
	} else {
		int n = 0, maxr = sps->max_num_ref_frames > 0 ? sps->max_num_ref_frames : 1;
		for (int i = 0; i < d->nslots; i++) if (i != d->cur && d->pic[i].ref) n++;
		if (n >= maxr) {                                  /* sliding window: drop the smallest FrameNumWrap */
			int o = -1;
			for (int i = 0; i < d->nslots; i++) if (i != d->cur && d->pic[i].ref == 1 && (o < 0 || d->pic[i].frame_num_wrap < d->pic[o].frame_num_wrap)) o = i;
			if (o >= 0) d->pic[o].ref = 0;
		}
	}
	if (!cur_long) c->ref = 1;
prev:
	if (d->cur_mmco5) {                                   /* the picture now counts as frame_num 0, POC rebased */
		c->frame_num = 0; c->poc = 0;
		d->prev_poc_msb = 0; d->prev_poc_lsb = 0; d->prev_frame_num_offset = 0; d->prev_frame_num = 0;
	}
	(void)max_fn;
}

int h264dec_finish(h264dec *d)
{
	if (d->cur < 0) return -1;
	const h264_sps *sps = sps_of(d, &d->cur_sh);
	int s = d->cur;
	if (sps) mark(d, sps);
	d->pic[s].busy = 0;
	d->cur = -1;
	d->n_pics++;
	return s;
}

void h264dec_hold(h264dec *d, int slot) { d->held = slot; }

int h264dec_nal(h264dec *d, const uint8_t *nal, int len)
{
	if (len < 2) return 0;
	int t = nal[0] & 31;
	if (t == 7) { h264_sps s; if (h264_parse_sps(&s, nal, len)) return -2; d->sps[s.id] = s; return 0; }
	if (t == 8) { h264_pps p; if (h264_parse_pps(&p, nal, len, d->sps, 32)) return -3; if (p.id < 64) d->pps[p.id] = p; return 0; }
	if (t != 1 && t != 5) return 0;
	static h264_slice sh;
	int r = h264_parse_slice(&sh, nal, len, d->sps, 32, d->pps, 64);
	if (r) { d->last_err = r; d->n_errors++; return -4; }
	const h264_pps *pps = &d->pps[sh.pps_id];
	const h264_sps *sps = &d->sps[pps->sps_id];
	if (!sps->frame_mbs_only || sps->poc_type == 1 || sps->chroma_format_idc != 1) { d->last_err = -10; d->n_errors++; return -10; }
	if (sps->width_mbs * 16 > d->ve.width || sps->height_map_units * 16 > d->ve.height) { d->last_err = -11; d->n_errors++; return -11; }
	if (sh.first_mb == 0 && d->cur >= 0) h264dec_finish(d);   /* a new picture without finish(): close the old one */
	int first = 0;
	if (d->cur < 0) {                                    /* new picture */
		first = 1;
		if (sh.idr) unref_all(d);
		int s = alloc_slot(d);
		if (s < 0) { d->last_err = -12; d->n_errors++; return -12; }
		d->cur = s;
		d->cur_sh = sh;
		h264dec_pic *c = &d->pic[s];
		c->busy = 1; c->ref = 0; c->frame_num = sh.frame_num; c->frame_num_wrap = sh.frame_num; c->long_idx = 0;
		c->seq = d->seq++;
		c->poc = compute_poc(d, sps, &sh);
	}
	update_wrap(d, sps, sh.frame_num);
	uint8_t l0[32] = { 0 }, l1[32] = { 0 };
	int lr = build_lists(d, sps, &sh, d->pic[d->cur].poc, l0, l1);
	if (lr) { d->last_err = lr; d->n_errors++; }
	/* VE slot table: every reference plus the output */
	for (int i = 0; i < VE_SLOTS; i++) d->ve.slot[i].used = 0;
	for (int i = 0; i < d->nslots; i++) {
		ve_slot *v = &d->ve.slot[i];
		v->used = d->pic[i].ref || i == d->cur;
		v->top_poc = v->bottom_poc = d->pic[i].poc;
		v->luma = d->slot_luma[i]; v->chroma = d->slot_chroma[i]; v->mvcol = d->slot_mvcol[i];
	}
	/* bitstream: the NAL from its header byte, 16-byte aligned staging */
	if ((uint32_t)len + 64 > d->bs_cap) { d->last_err = -13; d->n_errors++; return -13; }
#ifndef HOST_TEST                                        /* (host tests have no device memory) */
	uint8_t *bs = (uint8_t *)(uintptr_t)d->bs_addr;
	memcpy(bs, nal, (size_t)len);
	memset(bs + len, 0, 64);
	dcache_flush();
#endif
	ve_job j;
	memset(&j, 0, sizeof j);
	j.bs = d->bs_addr; j.bs_bytes = len; j.skip_bits = sh.header_bits; j.out = d->cur; j.first_slice = first;
	memcpy(j.l0, l0, 32); memcpy(j.l1, l1, 32);
	uint32_t us = 0;
	uint32_t st = ve_decode_slice(&d->ve, sps, pps, &sh, &j, 200000, &us);
	d->last_status = st; d->last_us = us; if (us > d->max_us) d->max_us = us;
	d->n_slices++;
	if (st == 0xFFFFFFFFu || (st & 6)) { d->n_errors++; d->last_err = -30; ve_reset(); return -30; }
	return 1;
}
