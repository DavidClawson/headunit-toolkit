/* h264dec.h: H.264 frame-sequence decoding on the VE: parameter sets, picture order count,
   reference marking (sliding window + MMCO), reference lists (P and B, with modification),
   frame slots. Progressive (frame_mbs_only) streams; POC types 0 and 2. Written for this
   project from the H.264 spec (§8.2.1, §8.2.4, §8.2.5). */
#ifndef H264DEC_H
#define H264DEC_H
#include <stdint.h>
#include "h264.h"
#include "ve.h"

#define H264DEC_SLOTS 8

typedef struct {
	int ref;                        /* 0 unused for reference, 1 short-term, 2 long-term */
	int busy;                       /* being decoded, or held for display */
	int frame_num, frame_num_wrap, long_idx;
	int32_t poc;
	uint32_t seq;                   /* decode order */
} h264dec_pic;

typedef struct {
	h264_sps sps[32];
	h264_pps pps[64];
	ve_ctx ve;
	h264dec_pic pic[H264DEC_SLOTS];
	uint32_t slot_luma[H264DEC_SLOTS], slot_chroma[H264DEC_SLOTS], slot_mvcol[H264DEC_SLOTS];
	uint32_t bs_addr, bs_cap;       /* bitstream staging buffer (16-byte aligned) */
	int nslots;
	/* current picture */
	int cur;                        /* slot, or -1 */
	h264_slice cur_sh;              /* first slice's header */
	int cur_idr, cur_ref_idc, cur_mmco5;
	/* POC state */
	int prev_poc_msb, prev_poc_lsb, prev_frame_num, prev_frame_num_offset, prev_ref_frame_num;
	int max_long_idx;               /* -1: no long-term frames allowed */
	uint32_t seq;
	int held;                       /* slot shown on screen (not reused), or -1 */
	/* stats */
	uint32_t n_slices, n_pics, n_errors, last_status, last_us, max_us;
	int last_err;
} h264dec;

/* buffers: bitstream staging, pic_info, neighbor (16 KiB aligned), and nslots frame slots
   (each: luma, chroma, mvcol) all inside [mem, mem + size). Returns 0 or -1 if it doesn't fit. */
int h264dec_init(h264dec *d, uint32_t mem, uint32_t size, int width, int height);
/* one NAL (no start code / length prefix). Returns 1 if a slice was decoded, 0 if nothing to do
   (parameter set, SEI, ...), negative on error. */
int h264dec_nal(h264dec *d, const uint8_t *nal, int len);
/* end of an access unit: marks the current picture and returns its slot (or -1). The slot stays
   untouched until the next h264dec_release() or h264dec_finish() call that holds another. */
int h264dec_finish(h264dec *d);
void h264dec_hold(h264dec *d, int slot);         /* keep this slot for display (releases the previous) */

#endif
