/* host test for h264.c: prints every NAL's parsed fields, one line each (h264_check.py) */
#include <stdio.h>
#include <stdlib.h>
#include "../h264.h"
int main(int argc, char **argv)
{
	FILE *f = fopen(argv[1], "rb"); static uint8_t buf[4 << 20]; int n = (int)fread(buf, 1, sizeof buf, f); fclose(f);
	static h264_sps sps[32]; static h264_pps pps[64]; int pos = 0, len;
	const uint8_t *nal;
	while ((nal = h264_next_nal(buf, n, &pos, &len))) {
		int t = nal[0] & 31;
		if (t == 7) { h264_sps s; int r = h264_parse_sps(&s, nal, len); if (!r) sps[s.id] = s;
			printf("SPS %d prof %d lvl %d cf %d log2fn %d poc %d log2poc %d refs %d w %d h %d fmo %d d8 %d %dx%d\n", r, s.profile, s.level, s.chroma_format_idc,
			       s.log2_max_frame_num, s.poc_type, s.log2_max_poc_lsb, s.max_num_ref_frames, s.width_mbs, s.height_map_units, s.frame_mbs_only, s.direct_8x8, s.width, s.height); }
		else if (t == 8) { h264_pps p; int r = h264_parse_pps(&p, nal, len, sps, 32); if (!r) pps[p.id] = p;
			printf("PPS %d cabac %d l0 %d l1 %d wp %d wb %d qp %d cqp %d dbc %d t8 %d cqp2 %d\n", r, p.cabac, p.num_ref_idx_l0_default, p.num_ref_idx_l1_default,
			       p.weighted_pred, p.weighted_bipred_idc, p.pic_init_qp, p.chroma_qp_offset, p.deblocking_control, p.transform_8x8, p.second_chroma_qp_offset); }
		else if (t == 1 || t == 5) { h264_slice s; int r = h264_parse_slice(&s, nal, len, sps, 32, pps, 64);
			printf("SLICE %d type %d fn %d l0 %d qpd %d dbk %d mmco %d pw %d bits %d\n", r, s.slice_type, s.frame_num, s.num_ref_idx_l0, s.slice_qp_delta, s.disable_deblock, s.n_mmco, s.pred_weights, s.header_bits); }
	}
	return 0;
}
