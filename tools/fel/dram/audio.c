/*
 * audio.c: the F133 audio codec (D1 family), played by DMA.
 *
 * Clock: PLL_AUDIO1 = 3072 MHz, /5 = 614.4 MHz, /25 = 24.576 MHz DAC clock, FS /512 = 48 kHz.
 * Analog: ALDO + HPLDO on, headphone driver on (the F133's only analog output);
 *   the line-out bits are set too (harmless; the D1 die has them).
 * DMA (0x03002000, sun6i/H6 layout): channel AUD_CH loops over two descriptors, one
 *   per half of a ring buffer, to the codec's TX FIFO (DRQ 7), forever. No interrupts:
 *   audio_service() reads the channel's current source address and refills behind it.
 * The D-cache is write-back, so the ring is cleaned to RAM after each fill.
 * Register sources: Linux sun20i-codec.c (smaeul/linux), sun6i-dma.c, ccu-sun20i-d1.c.
 */
#include "lib.h"
#include "audio.h"
#include "sine256.h"

#define CCU     0x02001000u
#define CODEC   0x02030000u
#define DMAC    0x03002000u
#define AUD_CH  0
#define CH(o)   (DMAC + 0x100u + AUD_CH * 0x40u + (o))

#define RING    8192u                   /* frames (170 ms) */
#define LEAD    (48u * 100u)            /* keep ~100 ms queued */

static uint32_t ring[RING] __attribute__((aligned(64)));   /* L | R << 16 */
static struct lli { uint32_t cfg, src, dst, len, para, next, pad[2]; } lli[2] __attribute__((aligned(64)));
static uint64_t wabs, rabs;             /* absolute frames written / played */
static uint32_t last_r, last_ms;
audio_stats_t audio_stats;

/* voices */
#define NV 4
static struct { uint32_t phase, step, left, total; int level; } v[NV];

static int clocks(void)
{
	uint32_t pll = (1u << 31) | (1u << 30) | (1u << 29) | (127u << 8) | (4u << 20) | (1u << 16);
	if ((rd32(CCU + 0x080) & ~(1u << 28)) != (pll | (1u << 27))) {
		wr32(CCU + 0x080, pll);
		uint32_t t0 = millis();
		while (!(rd32(CCU + 0x080) & (1u << 28)))
			if (millis() - t0 > 50) return -1;
		wr32(CCU + 0x080, pll | (1u << 27));
	}
	wr32(CCU + 0xA50, (1u << 31) | (2u << 24) | 24u);            /* DAC clock 24.576 MHz */
	wr32(CCU + 0xA5C, rd32(CCU + 0xA5C) | 1u | (1u << 16));      /* codec bus gate + reset */
	wr32(CCU + 0x70C, rd32(CCU + 0x70C) | 1u | (1u << 16));      /* DMA bus gate + reset */
	wr32(CCU + 0x804, rd32(CCU + 0x804) | 1u);                   /* DMA MBUS gate */
	udelay(100);
	return 0;
}

static void codec_on(void)
{
	wr32(CODEC + 0x348, rd32(CODEC + 0x348) | (1u << 31) | (1u << 30));   /* ALDO, HPLDO */
	wr32(CODEC + 0x31C, (rd32(CODEC + 0x31C) & ~3u) | 1u);
	wr32(CODEC + 0x004, (1u << 16) | (0xA0u << 8) | 0xA0u);               /* digital vol 0 dB */
	/* 48 kHz, 16-bit at LSB, stereo, TX trigger 15, DRQ on */
	wr32(CODEC + 0x010, (0u << 29) | (1u << 24) | (0xFu << 8) | (1u << 4));
	wr32(CODEC + 0x000, 1u << 31);
	wr32(CODEC + 0x310, (rd32(CODEC + 0x310) & ~((1u << 12) | (1u << 10) | 0x1Fu))
	                    | (1u << 15) | (1u << 14) | (1u << 13) | (1u << 11) | 0x1Au);
	wr32(CODEC + 0x340, (rd32(CODEC + 0x340) & ~(7u << 28)) | (1u << 21) | (1u << 20));
	wr32(CODEC + 0x010, rd32(CODEC + 0x010) | 1u);                         /* flush FIFO */
}

static void dma_start(void)
{
	/* src: SDRAM (drq 1), linear, burst 8, 16-bit; dst: codec (drq 7), IO mode, burst 8, 16-bit */
	uint32_t cfg = 1u | (0u << 8) | (2u << 6) | (1u << 9) | (7u << 16) | (1u << 24) | (2u << 22) | (1u << 25);
	for (int i = 0; i < 2; i++) {
		lli[i].cfg = cfg;
		lli[i].src = (uint32_t)(uintptr_t)&ring[i * RING / 2];
		lli[i].dst = CODEC + 0x020;
		lli[i].len = RING / 2 * 4;
		lli[i].para = 8;                                       /* NORMAL_WAIT */
		lli[i].next = (uint32_t)(uintptr_t)&lli[i ^ 1];
	}
	dcache_flush();
	wr32(DMAC + 0x28, 0x4);                                        /* clock auto-gate (H3+) */
	wr32(CH(0x00), 0);
	wr32(CH(0x08), (uint32_t)(uintptr_t)&lli[0]);
	wr32(CH(0x00), 1);
}

/* Frame the DMA is reading. Around a descriptor switch the current-source register can
   read a stale or in-between value, so take it only when two reads agree and it's in
   the ring; otherwise keep the last good one. */
static uint32_t last_good;
static uint32_t rpos(void)
{
	uint32_t a = rd32(CH(0x10)), b = rd32(CH(0x10));
	uint32_t base = (uint32_t)(uintptr_t)ring;
	if (a != b || a < base || a >= base + RING * 4) return last_good;
	return last_good = (a - base) / 4;
}

int audio_init(void)
{
	if (clocks()) { logf("audio: PLL_AUDIO1 didn't lock\n"); return -1; }
	codec_on();
	for (unsigned i = 0; i < RING; i++) ring[i] = 0;
	dma_start();
	udelay(2000);
	last_r = rpos();
	rabs = last_r;
	wabs = rabs + 48 * 10;                                         /* the ring is silence already */
	last_ms = millis();
	logf("audio: up; DMA ch%d cfg %08x cur src %08x left %u\n", AUD_CH, rd32(CH(0x0C)), rd32(CH(0x10)), rd32(CH(0x18)));
	return 0;
}

static struct { const uint8_t *d; uint32_t len, pos, step; int32_t gl, gr; } pcm[AUDIO_PCM_VOICES];

static void gains(int ch, int vol, int sep)
{
	if (vol < 0) vol = 0;
	if (vol > 127) vol = 127;
	if (sep < 0) sep = 0;
	if (sep > 254) sep = 254;
	pcm[ch].gl = vol * (254 - sep) / 127;          /* 0..254 */
	pcm[ch].gr = vol * sep / 127;
}
void audio_pcm_start(int ch, const uint8_t *data, uint32_t len, uint32_t rate, int vol, int sep)
{
	if (ch < 0 || ch >= AUDIO_PCM_VOICES) return;
	pcm[ch].len = 0;
	gains(ch, vol, sep);
	pcm[ch].d = data;
	pcm[ch].pos = 0;
	pcm[ch].step = (uint32_t)(((uint64_t)rate << 16) / 48000u);
	pcm[ch].len = len;
}
void audio_pcm_params(int ch, int vol, int sep) { if (ch >= 0 && ch < AUDIO_PCM_VOICES) gains(ch, vol, sep); }
void audio_pcm_stop(int ch) { if (ch >= 0 && ch < AUDIO_PCM_VOICES) pcm[ch].len = 0; }
int audio_pcm_playing(int ch) { return ch >= 0 && ch < AUDIO_PCM_VOICES && pcm[ch].len; }

#define SQ 65536u                               /* frames per stream FIFO (1.37 s): the phone sends ahead */
#define SQ_START (48u * 200u)                   /* queued before a stream (re)starts: a 200 ms cushion for UI redraws */
static uint32_t sq[AUDIO_STREAMS][SQ];          /* L | R << 16 */
static volatile uint32_t sq_w[AUDIO_STREAMS], sq_r[AUDIO_STREAMS];
static int sq_run[AUDIO_STREAMS];
static audio_stream_stats_t sst[AUDIO_STREAMS];

int audio_stream_write(int s, const int16_t *lr, int frames)
{
	if (s < 0 || s >= AUDIO_STREAMS) return 0;
	int k = 0;
	for (; k < frames; k++) {
		if (sq_w[s] - sq_r[s] >= SQ) { sst[s].overflows++; break; }
		sq[s][sq_w[s] % SQ] = (uint16_t)lr[2 * k] | (uint32_t)(uint16_t)lr[2 * k + 1] << 16;
		sq_w[s]++;
	}
	sst[s].frames_in += (uint32_t)k;
	return k;
}
void audio_stream_reset(int s) { if (s >= 0 && s < AUDIO_STREAMS) { sq_r[s] = sq_w[s]; sq_run[s] = 0; } }
audio_stream_stats_t audio_stream_stats(int s)
{
	audio_stream_stats_t t = sst[s];
	t.level = sq_w[s] - sq_r[s]; t.playing = sq_run[s];
	return t;
}

static int32_t pcm_r;                     /* right channel of the last mix() */
static int16_t mix(void)
{
	int32_t s = 0, l = 0, r = 0;
	for (int i = 0; i < AUDIO_PCM_VOICES; i++) {
		if (!pcm[i].len) continue;
		uint32_t k = pcm[i].pos >> 16;
		if (k >= pcm[i].len) { pcm[i].len = 0; continue; }
		int32_t x = ((int32_t)pcm[i].d[k] - 128) * 256;            /* 8-bit unsigned -> 16-bit */
		l += x * pcm[i].gl / 254 / 2;                               /* /2: headroom for several */
		r += x * pcm[i].gr / 254 / 2;
		pcm[i].pos += pcm[i].step;
	}
	for (int i = 0; i < NV; i++) {
		if (!v[i].left) continue;
		uint32_t done = v[i].total - v[i].left, ramp = 48 * 3;  /* 3 ms fade in/out */
		int32_t env = 256;
		if (done < ramp) env = (int32_t)(done * 256 / ramp);
		if (v[i].left < ramp) env = (int32_t)(v[i].left * 256 / ramp);
		v[i].phase += v[i].step;
		s += sine256[(v[i].phase >> 16) & 255] * v[i].level / 256 * env / 256;
		v[i].left--;
	}
	l += s; r += s;
	for (int i = 0; i < AUDIO_STREAMS; i++) {
		uint32_t have = sq_w[i] - sq_r[i];
		if (!sq_run[i]) { if (have < SQ_START) continue; sq_run[i] = 1; }
		if (!have) { sq_run[i] = 0; sst[i].underruns++; continue; }
		uint32_t f = sq[i][sq_r[i] % SQ];
		sq_r[i]++;
		sst[i].frames_out++;
		l += (int16_t)(f & 0xFFFF); r += (int16_t)(f >> 16);
	}
	if (r > 32767) r = 32767;
	if (r < -32768) r = -32768;
	pcm_r = r;
	if (l > 32767) l = 32767;
	if (l < -32768) l = -32768;
	return (int16_t)l;
}

void audio_service(void)
{
	uint32_t now = millis();
	if (now - last_ms > audio_stats.max_gap_ms) audio_stats.max_gap_ms = now - last_ms;
	last_ms = now;
	uint32_t r = rpos(), d = (r - last_r + RING) % RING;
	if (d > RING - RING / 8) d = 0;          /* a small step backwards: a glitchy read, not a lap */
	rabs += d;
	last_r = r;
	if (wabs < rabs + 48) {                                        /* we fell behind: what's left is stale */
		audio_stats.underruns++;
		wabs = rabs + 48 * 5;
	}
	uint64_t target = rabs + LEAD;
	if (target > rabs + RING - 256) target = rabs + RING - 256;
	if (wabs >= target) return;
	while (wabs < target) {
		int16_t s = mix();
		ring[wabs % RING] = (uint16_t)s | ((uint32_t)(uint16_t)pcm_r << 16);
		wabs++;
		audio_stats.frames++;
	}
	dcache_flush();
}

void audio_beep(unsigned hz, unsigned ms, int level)
{
	int k = 0;
	for (int i = 0; i < NV; i++) if (!v[i].left) { k = i; break; }
	v[k].phase = 0;
	v[k].step = (uint32_t)(((uint64_t)hz * 256u * 65536u) / 48000u);
	v[k].level = level;
	v[k].total = v[k].left = 48u * ms;
}

void audio_click(void) { audio_beep(2400, 12, 160); }

int audio_busy(void)
{
	for (int i = 0; i < NV; i++) if (v[i].left) return 1;
	return 0;
}
