/*
 * mic.c: the head unit's microphone, captured by DMA.
 *
 * Input: MIC3 -> ADC3, single-ended, preamp on, PGA gain 21, mic bias on: the settings
 *   micprobe.c found on the bench (2026-11-28; talking ~12x the quiet level), and the ones
 *   stock's kernel uses for CarPlay/Siri. Only ADC3 is enabled, so the FIFO carries one
 *   16-bit sample per frame, at 48 kHz.
 * DMA: channel MIC_CH loops over two descriptors, one per half of a ring, from the codec's
 *   RX FIFO (DRQ 7, the codec's port for both directions) into RAM, forever. No interrupts:
 *   mic_read() reads the channel's current destination address and copies out what's new.
 *   The CPU never writes the ring after start, so a whole-cache write-back+invalidate before
 *   each read is enough to see what the DMA wrote.
 * Registers: Linux sun20i-codec.c (smaeul/linux), as in audio.c and micprobe.c. ADC_FIFOC
 *   (0x30): bits 31:29 rate (0 = 48 kHz), 28 ADC on, 24 FIFO mode (sample in the low bits),
 *   9:4 RX trigger level, 3 DRQ enable, 0 flush.
 */
#include "lib.h"
#include "mic.h"

#define CCU     0x02001000u
#define CODEC   0x02030000u
#define DMAC    0x03002000u
#define MIC_CH  1                       /* audio.c plays on channel 0 */
#define CH(o)   (DMAC + 0x100u + MIC_CH * 0x40u + (o))

#define RING    8192u                   /* samples (170 ms) */

static int16_t ring[RING] __attribute__((aligned(64)));
static struct lli { uint32_t cfg, src, dst, len, para, next, pad[2]; } lli[2] __attribute__((aligned(64)));
static uint32_t rd, last_good;
static int running;
mic_stats_t mic_stats;

#define EN   (1u << 31)
#define PRE  (1u << 30)
#define SE   (1u << 28)
#define BIAS ((1u << 7) | (1u << 20))

/* Sample the DMA is writing next. Take the current-destination register only when two reads
   agree and it's in the ring (the same care as audio.c's read side). */
static uint32_t wpos(void)
{
	uint32_t a = rd32(CH(0x14)), b = rd32(CH(0x14));
	uint32_t base = (uint32_t)(uintptr_t)ring;
	if (a != b || a < base || a >= base + RING * 2) return last_good;
	return last_good = (a - base) / 2;
}

int mic_start(void)
{
	if (running) return 0;
	wr32(CCU + 0xA54, (1u << 31) | (2u << 24) | 24u);              /* ADC clock 24.576 MHz */
	wr32(CODEC + 0x034, (0xA0u << 16) | (0xA0u << 8) | 0xA0u);     /* ADC digital volumes 0 dB */
	wr32(CODEC + 0x300, 0);                                         /* MIC1, MIC2 off */
	wr32(CODEC + 0x304, 0);
	wr32(CODEC + 0x308, EN | PRE | SE | (21u << 8));               /* MIC3: on, preamp, single-ended, gain 21 */
	wr32(CODEC + 0x318, (rd32(CODEC + 0x318) & ~BIAS) | BIAS);     /* mic bias */
	wr32(CODEC + 0x050, (3u << 16) | 4u);                           /* ADC3 only */
	wr32(CODEC + 0x030, (0u << 29) | (1u << 28) | (1u << 24) | (0xFu << 4) | (1u << 3));   /* 48 kHz, on, DRQ */
	wr32(CODEC + 0x030, rd32(CODEC + 0x030) | 1u);                 /* flush */

	for (unsigned i = 0; i < RING; i++) ring[i] = 0;
	/* src: codec RX FIFO (drq 7), IO mode, burst 4, 16-bit; dst: SDRAM (drq 1), linear, burst 4, 16-bit */
	uint32_t cfg = 7u | (1u << 8) | (1u << 6) | (1u << 9) | (1u << 16) | (0u << 24) | (1u << 22) | (1u << 25);
	for (int i = 0; i < 2; i++) {
		lli[i].cfg = cfg;
		lli[i].src = CODEC + 0x040;
		lli[i].dst = (uint32_t)(uintptr_t)&ring[i * RING / 2];
		lli[i].len = RING / 2 * 2;
		lli[i].para = 8;                                           /* NORMAL_WAIT */
		lli[i].next = (uint32_t)(uintptr_t)&lli[i ^ 1];
	}
	dcache_flush();
	wr32(DMAC + 0x28, 0x4);                                        /* clock auto-gate (as audio.c) */
	wr32(CH(0x00), 0);
	wr32(CH(0x08), (uint32_t)(uintptr_t)&lli[0]);
	wr32(CH(0x00), 1);
	udelay(2000);
	last_good = 0;
	rd = wpos();
	mic_stats.samples = mic_stats.dropped = mic_stats.peak = 0;
	running = 1;
	logf("mic: up; DMA ch%d cfg %08x cur dst %08x\n", MIC_CH, rd32(CH(0x0C)), rd32(CH(0x14)));
	return 0;
}

void mic_stop(void)
{
	if (!running) return;
	wr32(CH(0x00), 0);
	wr32(CODEC + 0x030, rd32(CODEC + 0x030) & ~((1u << 28) | (1u << 3)));   /* ADC and DRQ off */
	wr32(CODEC + 0x308, 0);
	wr32(CODEC + 0x318, rd32(CODEC + 0x318) & ~BIAS);
	running = 0;
	logf("mic: off; %u samples, %u dropped, peak %u\n", mic_stats.samples, mic_stats.dropped, mic_stats.peak);
}

int mic_on(void) { return running; }

int mic_read(int16_t *out, int max)
{
	if (!running || max <= 0) return 0;
	uint32_t w = wpos(), n = (w - rd + RING) % RING;
	if (n > RING * 3 / 4) {                                        /* close to a lap: drop the oldest */
		mic_stats.dropped += n - RING / 4;
		rd = (w + RING - RING / 4) % RING;
		n = RING / 4;
	}
	if (n > (uint32_t)max) n = (uint32_t)max;                      /* the rest waits for the next call */
	dcache_flush();                                                /* see what the DMA wrote */
	for (uint32_t k = 0; k < n; k++) {
		int16_t v = ring[(rd + k) % RING];
		uint32_t a = (uint32_t)(v < 0 ? -v : v);
		if (a > mic_stats.peak) mic_stats.peak = a;
		out[k] = v;
	}
	rd = (rd + n) % RING;
	mic_stats.samples += n;
	return (int)n;
}

int mic_level(void)
{
	if (!running) return 0;
	return (int)((wpos() - rd + RING) % RING);
}
