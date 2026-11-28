/* video.h: decoded video on the panel (docs/video-decode.md §4.4): DE2 mixer 0 channel 0 (VI
   layer, NV12 through the DE's scaler and CSC) under channel 1 (UI layer, switched to ARGB so our
   drawing sits on top), and the CPU's 90-degree NV12 turn for the portrait panel buffer. */
#pragma once
#include <stdint.h>

#define VID_W 1280                  /* decoded, landscape */
#define VID_H 720
#define VID_PW 720                  /* panel buffer, portrait */
#define VID_PH 1280
#define VID_ROT0 0x43000000u        /* two rotated NV12 buffers: luma VID_PW*VID_PH, then CbCr */
#define VID_ROT1 0x43200000u

void video_layers_up(uint32_t first);   /* VI layer on (showing first), UI layer to ARGB */
void video_show(uint32_t buf);          /* latched at the next frame */
void video_layers_down(void);           /* VI layer off, UI layer back to XRGB on its own */
/* landscape NV12 (VID_W x VID_H) -> portrait NV12 (VID_PW x VID_PH): screen (sx, sy) = buffer (719 - sy, sx) */
void nv12_rotate(const uint8_t *src_y, const uint8_t *src_uv, uint8_t *dst_y, uint8_t *dst_uv);
