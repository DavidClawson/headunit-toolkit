/* ve.c: H.264 slice decoding on the Cedar VE (see ve.h, docs/video-decode.md §3.2). */
#include "lib.h"
#include "ve.h"

#define VE_CLK    0x02001690u
#define VE_BGR    0x0200169Cu
#define MBUS_GATE 0x02001804u

#define R(o) (VE_BASE + (o))
#define MODE        0x000
#define BUF_CTRL    0x050
#define CHROMA_LEN  0x0C4
#define STRIDE      0x0C8
#define OUT_FMT     0x0EC
#define SPS         0x200
#define PPS         0x204
#define SHS         0x208
#define SHS2        0x20C
#define SHS_WP      0x210
#define SHS_QP      0x21C
#define CTRL        0x220
#define TRIGGER     0x224
#define STATUS      0x228
#define VLD_ADDR    0x230
#define VLD_OFFSET  0x234
#define VLD_LEN     0x238
#define VLD_END     0x23C
#define SDROT       0x240
#define OUT_IDX     0x24C
#define EXTRA1      0x250
#define EXTRA2      0x254
#define SRAM_OFF    0x2E0
#define SRAM_DATA   0x2E4

#define SRAM_PRED_WEIGHT 0x000
#define SRAM_FRAME_LIST  0x100
#define SRAM_REF_L0      0x190
#define SRAM_REF_L1      0x199

void ve_clock_on(void)
{
	wr32(VE_BGR, rd32(VE_BGR) & ~(1u << 16));
	wr32(VE_CLK, (1u << 31) | (1u << 24) | (3 - 1));      /* PLL_PERI0_2X / 3 = 400 MHz */
	wr32(MBUS_GATE, rd32(MBUS_GATE) | (1u << 1));
	wr32(VE_BGR, rd32(VE_BGR) | 1u);
	udelay(10);
	wr32(VE_BGR, rd32(VE_BGR) | (1u << 16));
	udelay(100);
}

void ve_reset(void)
{
	wr32(VE_BGR, rd32(VE_BGR) & ~(1u << 16));
	udelay(10);
	wr32(VE_BGR, rd32(VE_BGR) | (1u << 16));
	udelay(100);
}

uint32_t ve_pic_info_size(int height)
{
	uint32_t s = 18 * 0x1000 + (uint32_t)height * 2 * 64;
	return s < 130 * 1024 ? 130 * 1024 : s;
}

uint32_t ve_mvcol_size(const h264_sps *sps)
{
	uint32_t field = (uint32_t)sps->width_mbs * (uint32_t)(sps->height_map_units * (2 - sps->frame_mbs_only)) * 16;
	if (!sps->direct_8x8) field *= 2;
	if (!sps->frame_mbs_only) field *= 2;
	return field * 2;
}

static void sram_words(uint32_t word_off, const uint32_t *d, int n)
{
	wr32(R(SRAM_OFF), word_off << 2);
	for (int i = 0; i < n; i++) wr32(R(SRAM_DATA), d[i]);
}

static int vld_wait(void)
{
	for (int i = 0; i < 10000; i++) { if (!(rd32(R(STATUS)) & (1u << 8))) return 0; udelay(1); }
	return -1;
}

uint32_t ve_decode_slice(ve_ctx *v, const h264_sps *sps, const h264_pps *pps, const h264_slice *sh,
                         const ve_job *j, uint32_t timeout_us, uint32_t *us)
{
	wr32(R(MODE), v->mode_bits | 1u);                       /* H.264 */
	/* output: linear NV12 */
	uint32_t w = (uint32_t)(v->width + 15) & ~15u, h = (uint32_t)(v->height + 15) & ~15u;
	wr32(R(OUT_FMT), 4u << 4);
	wr32(R(CHROMA_LEN), w * h / 2 / 2);
	wr32(R(STRIDE), w | (w / 2) << 16);
	wr32(R(SDROT), 0);
	wr32(R(EXTRA1), v->pic_info);
	wr32(R(EXTRA2), v->neighbor);
	/* frame list: 18 x {top POC, bottom POC, pic type << 8, luma, chroma, mvcol top, mvcol bottom, 0} */
	uint32_t mvhalf = ve_mvcol_size(sps) / 2;
	for (int i = 0; i < VE_SLOTS; i++) {
		const ve_slot *s = &v->slot[i];
		uint32_t e[8] = { 0 };
		if (s->used || i == j->out) {
			uint32_t type = (!sps->frame_mbs_only && sh->field_pic) ? 1u : sps->mb_adaptive ? 2u : 0u;
			e[0] = (uint32_t)s->top_poc; e[1] = (uint32_t)s->bottom_poc; e[2] = type << 8;
			e[3] = s->luma; e[4] = s->chroma; e[5] = s->mvcol; e[6] = s->mvcol + mvhalf;
		}
		sram_words(SRAM_FRAME_LIST + 8 * (uint32_t)i, e, 8);
	}
	wr32(R(OUT_IDX), (uint32_t)j->out);
	/* bitstream */
	wr32(R(VLD_LEN), (uint32_t)j->bs_bytes * 8);
	wr32(R(VLD_OFFSET), 0);
	wr32(R(VLD_END), j->bs + (uint32_t)j->bs_bytes);
	wr32(R(VLD_ADDR), (j->bs & 0x0ffffff0u) | (j->bs >> 28) | (1u << 30) | (1u << 29) | (1u << 28));
	wr32(R(BUF_CTRL), 0);                                   /* intra-pred and deblock in internal SRAM */
	wr32(R(TRIGGER), 7);                                    /* INIT_SWDEC */
	if (vld_wait()) return 0xFFFFFFFEu;
	for (int left = j->skip_bits; left > 0; left -= 32) {   /* flush the headers */
		int k = left > 32 ? 32 : left;
		wr32(R(TRIGGER), 3u | (uint32_t)(k & 0x3f) << 8);
		if (vld_wait()) return 0xFFFFFFFDu;
	}
	int st = sh->slice_type;
	if (sh->pred_weights) {
		wr32(R(SHS_WP), (uint32_t)(sh->chroma_log2_wd & 7) << 4 | (uint32_t)(sh->luma_log2_wd & 7));
		wr32(R(SRAM_OFF), SRAM_PRED_WEIGHT << 2);
		/* per list: the 32 luma entries, then the 32 x {Cb, Cr} chroma entries ({offset << 16 | weight}) */
		for (int l = 0; l < 2; l++) {
			int on = (l == 0 || st == H264_B);
			for (int i = 0; i < 32; i++)
				wr32(R(SRAM_DATA), on ? ((uint32_t)(sh->lw[l][i][1] & 0x1ff) << 16 | (uint32_t)(sh->lw[l][i][0] & 0x1ff)) : 0);
			for (int i = 0; i < 32; i++)
				for (int c = 0; c < 2; c++)
					wr32(R(SRAM_DATA), on ? ((uint32_t)(sh->cw[l][i][c][1] & 0x1ff) << 16 | (uint32_t)(sh->cw[l][i][c][0] & 0x1ff)) : 0);
		}
	}
	if (st == H264_P || st == H264_SP || st == H264_B) {
		uint32_t wl[8]; for (int i = 0; i < 8; i++) wl[i] = (uint32_t)j->l0[4 * i] | (uint32_t)j->l0[4 * i + 1] << 8 | (uint32_t)j->l0[4 * i + 2] << 16 | (uint32_t)j->l0[4 * i + 3] << 24;
		sram_words(SRAM_REF_L0, wl, (sh->num_ref_idx_l0 + 1 + 3) / 4);
	}
	if (st == H264_B) {
		uint32_t wl[8]; for (int i = 0; i < 8; i++) wl[i] = (uint32_t)j->l1[4 * i] | (uint32_t)j->l1[4 * i + 1] << 8 | (uint32_t)j->l1[4 * i + 2] << 16 | (uint32_t)j->l1[4 * i + 3] << 24;
		sram_words(SRAM_REF_L1, wl, (sh->num_ref_idx_l1 + 1 + 3) / 4);
	}
	uint32_t r = (uint32_t)(sh->num_ref_idx_l0 & 0x1f) << 10 | (uint32_t)(sh->num_ref_idx_l1 & 0x1f) << 5 | (uint32_t)(pps->weighted_bipred_idc & 3) << 2;
	if (pps->cabac) r |= 1u << 15;
	if (pps->weighted_pred) r |= 1u << 4;
	if (pps->constrained_intra) r |= 1u << 1;
	if (pps->transform_8x8) r |= 1u;
	wr32(R(PPS), r);
	r = (uint32_t)(sps->chroma_format_idc & 7) << 19 | (uint32_t)((sps->width_mbs - 1) & 0xff) << 8 | (uint32_t)((sps->height_map_units - 1) & 0xff);
	if (sps->frame_mbs_only) r |= 1u << 18;
	if (sps->mb_adaptive) r |= 1u << 17;
	if (sps->direct_8x8) r |= 1u << 16;
	wr32(R(SPS), r);
	int mbaff = !sh->field_pic && sps->mb_adaptive;
	r = (uint32_t)((sh->first_mb % sps->width_mbs) & 0xff) << 24 | (uint32_t)(((sh->first_mb / sps->width_mbs) * (mbaff + 1)) & 0xff) << 16;
	if (sh->nal_ref_idc) r |= 1u << 12;
	r |= (uint32_t)(st & 0xf) << 8 | (uint32_t)(sh->cabac_init_idc & 3);
	if (j->first_slice) r |= 1u << 5;
	if (sh->field_pic) r |= 1u << 4;
	if (sh->bottom_field) r |= 1u << 3;
	if (sh->direct_spatial) r |= 1u << 2;
	wr32(R(SHS), r);
	r = 1u << 12 | (uint32_t)(sh->num_ref_idx_l0 & 0x1f) << 24 | (uint32_t)(sh->num_ref_idx_l1 & 0x1f) << 16
	  | (uint32_t)(sh->disable_deblock & 3) << 8 | (uint32_t)(sh->alpha_div2 & 0xf) << 4 | (uint32_t)(sh->beta_div2 & 0xf);
	wr32(R(SHS2), r);
	r = (uint32_t)(pps->second_chroma_qp_offset & 0x3f) << 16 | (uint32_t)(pps->chroma_qp_offset & 0x3f) << 8
	  | (uint32_t)((pps->pic_init_qp + sh->slice_qp_delta) & 0x3f);
	if (!pps->scaling_matrix && !sps->scaling_matrix) r |= 1u << 24;
	wr32(R(SHS_QP), r);
	wr32(R(STATUS), rd32(R(STATUS)));                       /* clear */
	wr32(R(CTRL), 7);                                       /* slice done, error, data request (polled) */
	uint32_t t0 = ticks();
	wr32(R(TRIGGER), 8);                                    /* AVC_SLICE_DECODE */
	uint32_t s;
	for (;;) {
		s = rd32(R(STATUS));
		if (s & 7) break;
		if ((ticks() - t0) / TICKS_PER_US > timeout_us) { s = 0xFFFFFFFFu; break; }
	}
	if (us) *us = (ticks() - t0) / TICKS_PER_US;
	if (s != 0xFFFFFFFFu) wr32(R(STATUS), s & 7);
	wr32(R(CTRL), 0);
	return s;
}
