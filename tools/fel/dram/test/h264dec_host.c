/* host test for h264dec.c: VE stubbed; prints each picture's POC, display index and ref lists (as display indices) */
#include <stdio.h>
#include <string.h>
#include "../h264dec.h"
#include "../vdec_vectors.h"
static h264dec D;
static int disp_of_slot[H264DEC_SLOTS], idr_base, total;
static uint8_t L0[32], L1[32]; static int n0, n1, stype;
uint32_t ve_pic_info_size(int h) { return 18 * 0x1000 + (uint32_t)h * 128; }
uint32_t ve_mvcol_size(const h264_sps *s) { (void)s; return 0; }
void ve_reset(void) {}
uint32_t ve_decode_slice(ve_ctx *v, const h264_sps *sps, const h264_pps *pps, const h264_slice *sh, const ve_job *j, uint32_t t, uint32_t *us)
{ (void)v; (void)sps; (void)pps; (void)t; memcpy(L0, j->l0, 32); memcpy(L1, j->l1, 32); n0 = sh->num_ref_idx_l0 + 1; n1 = sh->num_ref_idx_l1 + 1; stype = sh->slice_type; if (us) *us = 0; return 1; }
static void done(void)
{
	int s = h264dec_finish(&D); if (s < 0) return;
	int di = idr_base + D.pic[s].poc / 2; disp_of_slot[s] = di; total++;
	printf("PIC %c poc %d disp %d", "PBISS"[stype], D.pic[s].poc, di);
	if (stype != 2) { printf(" L0"); for (int i = 0; i < n0; i++) printf(" %d", disp_of_slot[L0[i] >> 1]); }
	if (stype == 1) { printf(" L1"); for (int i = 0; i < n1; i++) printf(" %d", disp_of_slot[L1[i] >> 1]); }
	printf("\n");
}
int main(int argc, char **argv)
{
	(void)argc;
	const vdec_seq *q = &vdec_seqs[argv[1][0] - '0'];
	if (h264dec_init(&D, 0x42000000u, 0x01C00000u, 1280, 720)) { printf("init failed\n"); return 1; }
	int pos = 0, len, open = 0; const uint8_t *nal;
	while ((nal = h264_next_nal(q->data, q->len, &pos, &len))) {
		int t = nal[0] & 31;
		if (open && (t == 7 || t == 8 || t == 9 || ((t == 1 || t == 5) && (nal[1] & 0x80)))) { done(); open = 0; }
		if (t == 5 && (nal[1] & 0x80)) idr_base = total;
		int r = h264dec_nal(&D, nal, len);
		if (r < 0) printf("ERR %d at nal type %d\n", r, t);
		if (r == 1) open = 1;
	}
	if (open) done();
	printf("pictures %d errors %u slots %d\n", total, D.n_errors, D.nslots);
	return 0;
}
