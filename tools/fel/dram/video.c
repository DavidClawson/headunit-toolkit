/* video.c: see video.h. Register facts from Linux sun8i_mixer/vi_layer/vi_scaler/csc (D1:
   CCSC_D1_MIXER0_LAYOUT, VI scaler at 0x20000); coefficients and code are ours. */
#include "lib.h"
#include "video.h"

#define MIXER   0x05100000u
#define BLD     (MIXER + 0x1000)
#define VI_CH   (MIXER + 0x2000)
#define UI_CH   (MIXER + 0x3000)
#define CSC0    (MIXER + 0xAA050)
#define VSU0    (MIXER + 0x20000)
#define SIZE(w, h) ((((uint32_t)(h) - 1) << 16) | ((uint32_t)(w) - 1))
#define W  VID_W
#define H  VID_H
#define PW VID_PW
#define PH VID_PH

/* BT.601 limited range -> RGB, 10-bit fixed point (1.164, 1.596, 0.392, 0.813, 2.018), with the
   -16/-128 offsets folded into the constant column, as the DE2 CSC wants: R,G,B rows of {Y, U, V, const} */
static void csc_setup(void)
{
	static const int32_t m[3][3] = { { 1192, 0, 1634 }, { 1192, -401, -833 }, { 1192, 2066, 0 } };
	for (int r = 0; r < 3; r++) {
		int32_t c = -(m[r][0] * 16 + m[r][1] * 128 + m[r][2] * 128);    /* in 1/1024 units of the output */
		for (int k = 0; k < 3; k++) wr32(CSC0 + 0x10 + 4u * (uint32_t)(r * 4 + k), (uint32_t)m[r][k]);
		wr32(CSC0 + 0x10 + 4u * (uint32_t)(r * 4 + 3), (uint32_t)c);          /* constant: same 10-bit scale */
	}
	wr32(CSC0, 1);
}

/* The VI scaler must run for subsampled YUV even at 1:1: it is what brings the chroma up to the
   luma size. Steps are 12.20 fixed point. Filters are our own linear interpolation over 32 phases:
   vertical words hold 4 signed 8-bit taps (pixel -1, 0, +1, +2 in bytes 0..3), horizontal ones 8 taps
   over two words (pixel 0 in byte 3 of the first, pixel +1 in byte 0 of the second); taps sum to 64. */
static void vsu_setup(void)
{
	const uint32_t one = 1u << 20;
	wr32(VSU0 + 0x40, SIZE(PW, PH));                 /* out */
	wr32(VSU0 + 0x80, SIZE(PW, PH));                 /* luma in */
	wr32(VSU0 + 0x88, one); wr32(VSU0 + 0x8C, one);
	wr32(VSU0 + 0x90, 0);   wr32(VSU0 + 0x98, 0);
	wr32(VSU0 + 0xC0, SIZE(PW / 2, PH / 2));         /* chroma in */
	wr32(VSU0 + 0xC8, one / 2); wr32(VSU0 + 0xCC, one / 2);
	wr32(VSU0 + 0xD0, 0);
	wr32(VSU0 + 0xD8, (uint32_t)-(int32_t)(one / 4)); /* 4:2:0 chroma sits half a line lower */
	for (uint32_t p = 0; p < 32; p++) {
		uint32_t a = 64 - 2 * p, b = 2 * p;           /* weights of pixel 0 and pixel +1 */
		uint32_t hl = a << 24, hr = b, v = a << 8 | b << 16;
		wr32(VSU0 + 0x200 + 4 * p, hl); wr32(VSU0 + 0x300 + 4 * p, hr); wr32(VSU0 + 0x400 + 4 * p, v);
		wr32(VSU0 + 0x600 + 4 * p, hl); wr32(VSU0 + 0x700 + 4 * p, hr); wr32(VSU0 + 0x800 + 4 * p, v);
	}
	wr32(VSU0, (1u << 4) | 1u);                      /* enable, coefficients ready */
}

void video_show(uint32_t buf)
{
	wr32(VI_CH + 0x18, buf);                         /* plane 0: Y */
	wr32(VI_CH + 0x1C, buf + PW * PH);               /* plane 1: CbCr */
	wr32(MIXER + 0x8, 1);                            /* latch at the next frame */
}

void video_layers_up(uint32_t first)
{
	vsu_setup();
	wr32(VI_CH + 0x00, (8u << 8) | 1u);              /* NV12, enabled */
	wr32(VI_CH + 0x04, SIZE(PW, PH));
	wr32(VI_CH + 0x08, 0);
	wr32(VI_CH + 0x0C, PW);                          /* Y pitch */
	wr32(VI_CH + 0x10, PW);                          /* CbCr pitch (pairs x 2 bytes) */
	wr32(VI_CH + 0xE8, SIZE(PW, PH));                /* overlay size */
	wr32(VI_CH + 0xF0, 0); wr32(VI_CH + 0xF4, 0); wr32(VI_CH + 0xF8, 0); wr32(VI_CH + 0xFC, 0);
	wr32(MIXER + 0xAA090, 0xffu << 24);              /* FCC global alpha for the VI layer (DE2 on D1) */
	csc_setup();
	/* UI layer becomes ARGB8888 with per-pixel alpha (mode 2: pixel x global) */
	wr32(UI_CH + 0x00, (0xffu << 24) | (0u << 8) | (2u << 1) | 1u);
	/* blender: pipe 0 = channel 0 (VI, bottom), pipe 1 = channel 1 (UI, top) */
	wr32(BLD + 0x08, SIZE(PW, PH)); wr32(BLD + 0x0C, 0);
	wr32(BLD + 0x18, SIZE(PW, PH)); wr32(BLD + 0x1C, 0);
	wr32(BLD + 0x80, (0u << 0) | (1u << 4));
	wr32(BLD + 0x00, (1u << 9) | (1u << 8) | 1u);
	video_show(first);
}

void video_layers_down(void)
{
	wr32(VI_CH + 0x00, 0);                           /* VI layer off */
	wr32(VSU0, 0);
	wr32(UI_CH + 0x00, (0xffu << 24) | (4u << 8) | (2u << 1) | 1u);   /* XRGB8888 again, as display.c sets it */
	wr32(BLD + 0x80, 1u);                            /* pipe 0 = channel 1 (UI) only */
	wr32(BLD + 0x00, (1u << 8) | 1u);
	wr32(MIXER + 0x8, 1);
}

/* landscape NV12 (W x H) -> portrait NV12 (PW x PH): screen (sx, sy) = buffer (719 - sy, sx) */
void nv12_rotate(const uint8_t *sy_, const uint8_t *suv, uint8_t *dy, uint8_t *duv)
{
	for (int by = 0; by < H; by += 16)                /* luma, 16x16 tiles */
		for (int bx = 0; bx < W; bx += 16)
			for (int y = by; y < by + 16; y++) {
				const uint8_t *s = sy_ + y * W + bx;
				uint8_t *d = dy + bx * PW + (PW - 1 - y);
				for (int x = 0; x < 16; x++) d[x * PW] = s[x];
			}
	const uint16_t *cs = (const uint16_t *)suv; uint16_t *cd = (uint16_t *)duv;
	for (int by = 0; by < H / 2; by += 8)             /* chroma pairs: 640 x 360 -> 360 x 640 */
		for (int bx = 0; bx < W / 2; bx += 8)
			for (int y = by; y < by + 8; y++) {
				const uint16_t *s = cs + y * (W / 2) + bx;
				uint16_t *d = cd + bx * (PW / 2) + (PW / 2 - 1 - y);
				for (int x = 0; x < 8; x++) d[x * (PW / 2)] = s[x];
			}
}

