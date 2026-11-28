/* H.264 SPS / PPS / slice-header parsing (see h264.h). Bits are counted in the RBSP:
   emulation-prevention bytes (00 00 03) are skipped on the fly and not counted, which is
   how the VE counts the bits it is told to flush. */
#include "h264.h"

typedef struct { const uint8_t *p; int n, byte, bit, zeros, bits, err; uint8_t cur; } br;

static void br_init(br *b, const uint8_t *p, int n) { b->p = p; b->n = n; b->byte = 0; b->bit = 8; b->zeros = 0; b->bits = 0; b->err = 0; b->cur = 0; }
static int br_bit(br *b)
{
	if (b->bit == 8) {
		if (b->byte >= b->n) { b->err = 1; return 0; }
		uint8_t c = b->p[b->byte++];
		if (b->zeros >= 2 && c == 3) {           /* emulation prevention: drop it */
			b->zeros = 0;
			if (b->byte >= b->n) { b->err = 1; return 0; }
			c = b->p[b->byte++];
		}
		b->zeros = c ? 0 : b->zeros + 1;
		b->cur = c; b->bit = 0;
	}
	b->bits++;
	return b->cur >> (7 - b->bit++) & 1;
}
static uint32_t br_u(br *b, int n) { uint32_t v = 0; while (n--) v = v << 1 | (uint32_t)br_bit(b); return v; }
static uint32_t br_ue(br *b)
{
	int z = 0;
	while (!br_bit(b)) { if (++z > 31 || b->err) { b->err = 1; return 0; } }
	return z ? ((1u << z) - 1 + br_u(b, z)) : 0;
}
static int32_t br_se(br *b) { uint32_t k = br_ue(b); return (k & 1) ? (int32_t)((k + 1) / 2) : -(int32_t)(k / 2); }
/* more_rbsp_data(): anything but the stop bit and zero padding left? */
static int br_more(br *b)
{
	br t = *b;
	int last_one = -1, pos = 0;
	while (!t.err) { int v = br_bit(&t); if (t.err) break; if (v) last_one = pos; pos++; }
	return last_one > 0;
}

static void skip_scaling_list(br *b, int size)
{
	int last = 8, next = 8;
	for (int j = 0; j < size; j++) {
		if (next) next = (last + br_se(b) + 256) % 256;
		last = next ? next : last;
	}
}

int h264_parse_sps(h264_sps *s, const uint8_t *nal, int n)
{
	br b; br_init(&b, nal, n);
	br_u(&b, 8);                                  /* NAL header */
	s->valid = 0;
	s->profile = (int)br_u(&b, 8); br_u(&b, 8); s->level = (int)br_u(&b, 8);
	s->id = (int)br_ue(&b);
	s->chroma_format_idc = 1; s->scaling_matrix = 0;
	int p = s->profile;
	if (p == 100 || p == 110 || p == 122 || p == 244 || p == 44 || p == 83 || p == 86 || p == 118 || p == 128 || p == 138 || p == 139 || p == 134 || p == 135) {
		s->chroma_format_idc = (int)br_ue(&b);
		if (s->chroma_format_idc == 3) br_u(&b, 1);
		br_ue(&b); br_ue(&b); br_u(&b, 1);       /* bit depths, transform bypass */
		if (br_u(&b, 1)) {
			s->scaling_matrix = 1;
			for (int i = 0; i < (s->chroma_format_idc != 3 ? 8 : 12); i++)
				if (br_u(&b, 1)) skip_scaling_list(&b, i < 6 ? 16 : 64);
		}
	}
	s->log2_max_frame_num = (int)br_ue(&b) + 4;
	s->poc_type = (int)br_ue(&b);
	s->log2_max_poc_lsb = 0; s->delta_pic_order_always_zero = 0; s->num_ref_frames_in_poc_cycle = 0;
	if (s->poc_type == 0) s->log2_max_poc_lsb = (int)br_ue(&b) + 4;
	else if (s->poc_type == 1) {
		s->delta_pic_order_always_zero = (int)br_u(&b, 1);
		br_se(&b); br_se(&b);
		s->num_ref_frames_in_poc_cycle = (int)br_ue(&b);
		for (int i = 0; i < s->num_ref_frames_in_poc_cycle && i < 256; i++) br_se(&b);
	}
	s->max_num_ref_frames = (int)br_ue(&b);
	s->gaps_allowed = (int)br_u(&b, 1);
	s->width_mbs = (int)br_ue(&b) + 1;
	s->height_map_units = (int)br_ue(&b) + 1;
	s->frame_mbs_only = (int)br_u(&b, 1);
	s->mb_adaptive = s->frame_mbs_only ? 0 : (int)br_u(&b, 1);
	s->direct_8x8 = (int)br_u(&b, 1);
	s->crop_l = s->crop_r = s->crop_t = s->crop_b = 0;
	if (br_u(&b, 1)) { s->crop_l = (int)br_ue(&b); s->crop_r = (int)br_ue(&b); s->crop_t = (int)br_ue(&b); s->crop_b = (int)br_ue(&b); }
	int fm = 2 - s->frame_mbs_only;              /* 4:2:0 crop units: 2 x (2 * fm) */
	s->width = s->width_mbs * 16 - 2 * (s->crop_l + s->crop_r);
	s->height = s->height_map_units * 16 * fm - 2 * fm * (s->crop_t + s->crop_b);
	if (b.err || s->id > 31) return -1;
	s->valid = 1;
	return 0;
}

int h264_parse_pps(h264_pps *p, const uint8_t *nal, int n, const h264_sps *sps_table, int n_sps)
{
	br b; br_init(&b, nal, n);
	br_u(&b, 8);
	p->valid = 0;
	p->id = (int)br_ue(&b); p->sps_id = (int)br_ue(&b);
	p->cabac = (int)br_u(&b, 1);
	p->bottom_field_poc_present = (int)br_u(&b, 1);
	p->num_slice_groups = (int)br_ue(&b) + 1;
	if (p->num_slice_groups > 1) return -2;      /* FMO: Baseline-only feature, not supported */
	p->num_ref_idx_l0_default = (int)br_ue(&b);
	p->num_ref_idx_l1_default = (int)br_ue(&b);
	p->weighted_pred = (int)br_u(&b, 1);
	p->weighted_bipred_idc = (int)br_u(&b, 2);
	p->pic_init_qp = 26 + br_se(&b);
	br_se(&b);                                    /* pic_init_qs */
	p->chroma_qp_offset = br_se(&b);
	p->deblocking_control = (int)br_u(&b, 1);
	p->constrained_intra = (int)br_u(&b, 1);
	p->redundant_pic_cnt_present = (int)br_u(&b, 1);
	p->transform_8x8 = 0; p->scaling_matrix = 0; p->second_chroma_qp_offset = p->chroma_qp_offset;
	if (br_more(&b)) {
		p->transform_8x8 = (int)br_u(&b, 1);
		p->scaling_matrix = (int)br_u(&b, 1);
		if (p->scaling_matrix) {
			int cf = 1;
			for (int i = 0; i < n_sps; i++) if (sps_table[i].valid && sps_table[i].id == p->sps_id) cf = sps_table[i].chroma_format_idc;
			int cnt = 6 + ((cf != 3) ? 2 : 6) * p->transform_8x8;
			for (int i = 0; i < cnt; i++) if (br_u(&b, 1)) skip_scaling_list(&b, i < 6 ? 16 : 64);
		}
		p->second_chroma_qp_offset = br_se(&b);
	}
	if (b.err || p->id > 255) return -1;
	p->valid = 1;
	return 0;
}

static void pred_weight_table(br *b, h264_slice *sh, int chroma)
{
	sh->luma_log2_wd = (int)br_ue(b);
	sh->chroma_log2_wd = chroma ? (int)br_ue(b) : 0;
	for (int l = 0; l < (sh->slice_type == H264_B ? 2 : 1); l++) {
		int nref = (l ? sh->num_ref_idx_l1 : sh->num_ref_idx_l0) + 1;
		for (int i = 0; i < nref && i < 32; i++) {
			sh->lw[l][i][0] = (int16_t)(1 << sh->luma_log2_wd); sh->lw[l][i][1] = 0;
			if (br_u(b, 1)) { sh->lw[l][i][0] = (int16_t)br_se(b); sh->lw[l][i][1] = (int16_t)br_se(b); }
			for (int c = 0; c < 2; c++) { sh->cw[l][i][c][0] = (int16_t)(1 << sh->chroma_log2_wd); sh->cw[l][i][c][1] = 0; }
			if (chroma && br_u(b, 1))
				for (int c = 0; c < 2; c++) { sh->cw[l][i][c][0] = (int16_t)br_se(b); sh->cw[l][i][c][1] = (int16_t)br_se(b); }
		}
	}
	sh->pred_weights = 1;
}

int h264_parse_slice(h264_slice *sh, const uint8_t *nal, int n, const h264_sps *sps_table, int n_sps,
                     const h264_pps *pps_table, int n_pps)
{
	br b; br_init(&b, nal, n);
	br_u(&b, 1);
	sh->nal_ref_idc = (int)br_u(&b, 2);
	sh->nal_type = (int)br_u(&b, 5);
	sh->idr = sh->nal_type == 5;
	sh->first_mb = (int)br_ue(&b);
	sh->slice_type = (int)(br_ue(&b) % 5);
	sh->pps_id = (int)br_ue(&b);
	const h264_pps *pps = 0; const h264_sps *sps = 0;
	for (int i = 0; i < n_pps; i++) if (pps_table[i].valid && pps_table[i].id == sh->pps_id) pps = &pps_table[i];
	if (!pps) return -3;
	for (int i = 0; i < n_sps; i++) if (sps_table[i].valid && sps_table[i].id == pps->sps_id) sps = &sps_table[i];
	if (!sps) return -4;
	if (sps->chroma_format_idc == 3) return -5;  /* separate_colour_plane would go here: 4:4:4 not supported */
	sh->frame_num = (int)br_u(&b, sps->log2_max_frame_num);
	sh->field_pic = sh->bottom_field = 0;
	if (!sps->frame_mbs_only) { sh->field_pic = (int)br_u(&b, 1); if (sh->field_pic) sh->bottom_field = (int)br_u(&b, 1); }
	sh->idr_pic_id = sh->idr ? (int)br_ue(&b) : 0;
	sh->poc_lsb = sh->delta_poc_bottom = sh->delta_poc[0] = sh->delta_poc[1] = 0;
	if (sps->poc_type == 0) {
		sh->poc_lsb = (int)br_u(&b, sps->log2_max_poc_lsb);
		if (pps->bottom_field_poc_present && !sh->field_pic) sh->delta_poc_bottom = br_se(&b);
	}
	if (sps->poc_type == 1 && !sps->delta_pic_order_always_zero) {
		sh->delta_poc[0] = br_se(&b);
		if (pps->bottom_field_poc_present && !sh->field_pic) sh->delta_poc[1] = br_se(&b);
	}
	sh->redundant_pic_cnt = pps->redundant_pic_cnt_present ? (int)br_ue(&b) : 0;
	sh->direct_spatial = sh->slice_type == H264_B ? (int)br_u(&b, 1) : 0;
	sh->num_ref_idx_l0 = pps->num_ref_idx_l0_default;
	sh->num_ref_idx_l1 = pps->num_ref_idx_l1_default;
	int st = sh->slice_type;
	if (st == H264_P || st == H264_SP || st == H264_B) {
		if (br_u(&b, 1)) {                        /* num_ref_idx_active_override_flag */
			sh->num_ref_idx_l0 = (int)br_ue(&b);
			if (st == H264_B) sh->num_ref_idx_l1 = (int)br_ue(&b);
		}
	}
	if (sh->num_ref_idx_l0 > 31 || sh->num_ref_idx_l1 > 31) return -6;
	/* ref_pic_list_modification (nal types 20/21 use the MVC form: not supported) */
	sh->reorder_l0 = sh->reorder_l1 = sh->n_mod_l0 = sh->n_mod_l1 = 0;
	for (int l = 0; l < 2; l++) {
		if (l == 0 ? (st == H264_I || st == H264_SI) : st != H264_B) continue;
		if (!br_u(&b, 1)) continue;
		int (*m)[2] = l ? sh->mod_l1 : sh->mod_l0, k = 0;
		if (l) sh->reorder_l1 = 1; else sh->reorder_l0 = 1;
		for (;;) {
			int idc = (int)br_ue(&b);
			if (idc == 3 || b.err || k >= 33) break;
			m[k][0] = idc; m[k][1] = (int)br_ue(&b); k++;
		}
		if (l) sh->n_mod_l1 = k; else sh->n_mod_l0 = k;
	}
	sh->pred_weights = 0;
	if ((pps->weighted_pred && (st == H264_P || st == H264_SP)) || (pps->weighted_bipred_idc == 1 && st == H264_B))
		pred_weight_table(&b, sh, sps->chroma_format_idc != 0);
	sh->no_output_prior = sh->long_term_ref = sh->adaptive_marking = sh->n_mmco = 0;
	if (sh->nal_ref_idc) {                        /* dec_ref_pic_marking */
		if (sh->idr) { sh->no_output_prior = (int)br_u(&b, 1); sh->long_term_ref = (int)br_u(&b, 1); }
		else if ((sh->adaptive_marking = (int)br_u(&b, 1))) {
			for (;;) {
				int op = (int)br_ue(&b);
				if (op == 0 || b.err || sh->n_mmco >= 66) break;
				int a = 0, c = 0;
				if (op == 1 || op == 3) a = (int)br_ue(&b);
				if (op == 2) a = (int)br_ue(&b);
				if (op == 3 || op == 6) c = (int)br_ue(&b);
				if (op == 4) a = (int)br_ue(&b);
				sh->mmco[sh->n_mmco][0] = op; sh->mmco[sh->n_mmco][1] = a; sh->mmco[sh->n_mmco][2] = c; sh->n_mmco++;
			}
		}
	}
	sh->cabac_init_idc = (pps->cabac && st != H264_I && st != H264_SI) ? (int)br_ue(&b) : 0;
	sh->slice_qp_delta = br_se(&b);
	if (st == H264_SP || st == H264_SI) { if (st == H264_SP) br_u(&b, 1); br_se(&b); }
	sh->disable_deblock = 0; sh->alpha_div2 = sh->beta_div2 = 0;
	if (pps->deblocking_control) {
		sh->disable_deblock = (int)br_ue(&b);
		if (sh->disable_deblock != 1) { sh->alpha_div2 = br_se(&b); sh->beta_div2 = br_se(&b); }
	}
	if (b.err) return -1;
	sh->header_bits = b.bits;
	return 0;
}

const uint8_t *h264_next_nal(const uint8_t *buf, int n, int *pos, int *len)
{
	int i = *pos;
	while (i + 3 <= n && !(buf[i] == 0 && buf[i + 1] == 0 && buf[i + 2] == 1)) i++;
	if (i + 3 > n) return 0;
	int s = i + 3, e = s;
	while (e + 3 <= n && !(buf[e] == 0 && buf[e + 1] == 0 && (buf[e + 2] == 1 || (buf[e + 2] == 0 && e + 3 < n && buf[e + 3] == 1)))) e++;
	if (e + 3 > n) e = n;
	*pos = e;
	*len = e - s;
	return buf + s;
}
