/* H.264 header parsing for the hardware decoder (docs/video-decode.md): SPS, PPS and slice
   headers, enough to program the Cedar VE. Written for this project from the H.264 spec
   (ITU-T H.264 §7.3); host-testable (test/h264_check.py compares against ffmpeg's
   trace_headers). The VE decodes the slice data itself. */
#ifndef H264_H
#define H264_H
#include <stdint.h>

typedef struct {
	int valid, id, profile, level, chroma_format_idc, scaling_matrix;
	int log2_max_frame_num, poc_type, log2_max_poc_lsb, delta_pic_order_always_zero;
	int max_num_ref_frames, gaps_allowed;
	int width_mbs, height_map_units, frame_mbs_only, mb_adaptive, direct_8x8;
	int crop_l, crop_r, crop_t, crop_b;
	int width, height;                       /* after cropping */
	int num_ref_frames_in_poc_cycle;         /* poc type 1 (parsed, not otherwise used) */
} h264_sps;

typedef struct {
	int valid, id, sps_id, cabac, bottom_field_poc_present, num_slice_groups;
	int num_ref_idx_l0_default, num_ref_idx_l1_default;     /* minus1 values */
	int weighted_pred, weighted_bipred_idc, pic_init_qp, chroma_qp_offset, second_chroma_qp_offset;
	int deblocking_control, constrained_intra, redundant_pic_cnt_present;
	int transform_8x8, scaling_matrix;
} h264_pps;

typedef struct {
	int nal_ref_idc, nal_type, idr;
	int first_mb, slice_type, pps_id, frame_num, field_pic, bottom_field, idr_pic_id;
	int poc_lsb, delta_poc_bottom, delta_poc[2], redundant_pic_cnt, direct_spatial;
	int num_ref_idx_l0, num_ref_idx_l1;      /* active, minus1 */
	int reorder_l0, reorder_l1;              /* ref_pic_list_modification present */
	int mod_l0[33][2], n_mod_l0, mod_l1[33][2], n_mod_l1;    /* {idc, value} */
	int luma_log2_wd, chroma_log2_wd;
	int no_output_prior, long_term_ref, adaptive_marking, mmco[66][3], n_mmco;
	int cabac_init_idc, slice_qp_delta, disable_deblock, alpha_div2, beta_div2;
	int header_bits;                         /* RBSP bits from the NAL header byte to slice_data() */
	int pred_weights;                        /* a pred_weight_table was parsed */
	int16_t lw[2][32][2], cw[2][32][2][2];   /* {weight, offset} luma, chroma[cb/cr] */
} h264_slice;

/* slice_type % 5 */
enum { H264_P = 0, H264_B = 1, H264_I = 2, H264_SP = 3, H264_SI = 4 };

/* NAL units: n is the NAL size (start code excluded); returns 0 on success */
int h264_parse_sps(h264_sps *s, const uint8_t *nal, int n);
int h264_parse_pps(h264_pps *p, const uint8_t *nal, int n, const h264_sps *sps_table, int n_sps);
int h264_parse_slice(h264_slice *sh, const uint8_t *nal, int n, const h264_sps *sps_table, int n_sps,
                     const h264_pps *pps_table, int n_pps);

/* Annex-B: the next NAL after *pos (start code skipped). Returns its start, sets *len; 0 at the end */
const uint8_t *h264_next_nal(const uint8_t *buf, int n, int *pos, int *len);

#endif
