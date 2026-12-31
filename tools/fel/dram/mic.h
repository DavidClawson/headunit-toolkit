/* mic.h: the head unit's microphone (MIC3 -> ADC3 on the F133 codec), captured by DMA (mic.c).
   48 kHz, 16-bit mono. Needs audio_init() first (codec clocks, bus gate, analog power). */
#pragma once
#include <stdint.h>

int  mic_start(void);                    /* ADC on, DMA ring running; 0 = ok (already on is ok) */
void mic_stop(void);                     /* DMA and ADC off, mic bias off */
int  mic_on(void);
int  mic_read(int16_t *out, int max);    /* up to max samples, oldest first; the rest wait. Read at least every
                                            ~120 ms or the oldest are dropped */
int  mic_level(void);                    /* samples waiting */

typedef struct { uint32_t samples, dropped, peak; } mic_stats_t;
extern mic_stats_t mic_stats;            /* peak: largest |sample| since mic_start */
