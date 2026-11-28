/* ve.h: the Cedar video engine's H.264 decoder, bare metal and polled
   (docs/video-decode.md). Written for this project from register facts; not a port. */
#ifndef VE_H
#define VE_H
#include <stdint.h>
#include "h264.h"

#define VE_BASE 0x01C0E000u

/* one DPB slot as the VE sees it (frame list in VE SRAM): addresses are bus addresses */
typedef struct {
	int used;
	int32_t top_poc, bottom_poc;
	uint32_t luma, chroma, mvcol;     /* mvcol: 2 fields, ve_mvcol_size() bytes in all */
} ve_slot;

#define VE_SLOTS 18

typedef struct {
	/* buffers (bus addresses) */
	uint32_t pic_info, neighbor;      /* ve_pic_info_size(); 32 KiB, 16 KiB aligned */
	int width, height;                /* coded size (macroblock aligned) */
	uint32_t mode_bits;               /* VE_MODE bits besides the codec: rec-write / DDR mode */
	ve_slot slot[VE_SLOTS];
} ve_ctx;

typedef struct {
	uint32_t bs;                      /* bus address of the first byte the VLD reads (16-byte aligned) */
	int bs_bytes;
	int skip_bits;                    /* bits to flush after INIT_SWDEC: start code / NAL header / slice header */
	int out;                          /* output slot */
	int first_slice;
	uint8_t l0[32], l1[32];           /* ref lists: slot << 1 | bottom */
	int ve_addr_shift;                /* unused: reserved for variants */
} ve_job;

void ve_clock_on(void);
void ve_reset(void);                              /* CCU reset pulse */
uint32_t ve_pic_info_size(int height);
uint32_t ve_mvcol_size(const h264_sps *sps);
/* Program and run one slice; returns the final H.264 status (bit 0 done, 1 error, 2 data request),
   or 0xFFFFFFFF on timeout. *us gets the decode time. */
uint32_t ve_decode_slice(ve_ctx *v, const h264_sps *sps, const h264_pps *pps, const h264_slice *sh,
                         const ve_job *j, uint32_t timeout_us, uint32_t *us);

#endif
