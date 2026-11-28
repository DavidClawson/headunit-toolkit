/* audio.h: F133 codec playback over DMA (audio.c). 48 kHz, 16-bit stereo,
   from the headphone driver into BD3702 input 0 (SOUND_IN_F133). */
#pragma once
#include <stdint.h>

#define SOUND_IN_F133 0x00      /* BD3702 input of the F133's own audio (stock armChannelA=0) */

int  audio_init(void);          /* clocks, codec power, DMA ring running (silence); 0 = ok */
void audio_service(void);       /* call often (main loop): tops the ring up ~100 ms ahead */
void audio_beep(unsigned hz, unsigned ms, int level);   /* level 0..256; soft edges */
void audio_click(void);         /* short UI tick */
int  audio_busy(void);          /* any voice still sounding */

/* PCM voices (game sound effects): unsigned 8-bit mono at any rate, resampled to 48 kHz.
   vol 0..127, sep 0 (left) .. 128 (centre) .. 254 (right), as Doom uses them.
   The data must stay valid while it plays. */
#define AUDIO_PCM_VOICES 8
void audio_pcm_start(int ch, const uint8_t *data, uint32_t len, uint32_t rate, int vol, int sep);
void audio_pcm_params(int ch, int vol, int sep);
void audio_pcm_stop(int ch);
int  audio_pcm_playing(int ch);

/* Streamed 16-bit audio at 48 kHz (CarPlay main and alt audio): one FIFO per stream (~340 ms),
   mixed into the output. A stream starts playing once 60 ms is queued and pauses again when it
   runs dry, so network jitter becomes a short gap rather than crackle. */
#define AUDIO_STREAMS 2
int  audio_stream_write(int s, const int16_t *lr, int frames);   /* interleaved L,R; returns frames taken */
void audio_stream_reset(int s);
typedef struct { uint32_t frames_in, frames_out, overflows, underruns, level; int playing; } audio_stream_stats_t;
audio_stream_stats_t audio_stream_stats(int s);

typedef struct { uint32_t underruns, frames, max_gap_ms; } audio_stats_t;
extern audio_stats_t audio_stats;
