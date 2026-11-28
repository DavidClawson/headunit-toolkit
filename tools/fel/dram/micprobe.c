/* micprobe.c: is a microphone wired to the F133's codec? Stock's CarPlay/Siri capture uses
   MIC3 -> ADC3 (single-ended, PGA gain 21, mic bias on; see docs/devlog.md 2026-11-28). For a
   few input settings this asks for 4 s of quiet, then 4 s of talking near the mic, showing the
   live level on screen and logging RMS / peak for each half. A setting whose "talk" level is
   clearly above its "quiet" level is a working mic. Register facts: Linux sun20i-codec.c.
   Read-only: nothing is written to flash.  Run: felrun.py dram/micprobe.bin --timeout 120 */
#include "lib.h"
#include "display.h"
#include "gfx.h"
#include "audio.h"

#define CODEC 0x02030000u
#define CCU   0x02001000u

static uint32_t isqrt(uint32_t v)
{
	uint32_t r = 0, b = 1u << 30;
	while (b > v) b >>= 2;
	while (b) { if (v >= r + b) { v -= r + b; r = (r >> 1) + b; } else r >>= 1; b >>= 2; }
	return r;
}

static void screen(const char *what, const char *say, uint32_t level, uint32_t col)
{
	uint32_t fb = display_fb() == FB0 ? FB1 : FB0;
	gfx_target(fb);
	gfx_clear(0x101820);
	gfx_text(40, 40, "Microphone probe", &font16x32, 2, 0xffffff);
	gfx_text(40, 140, what, &font16x32, 1, 0x8aa0c8);
	gfx_text(40, 220, say, &font16x32, 3, col);
	uint32_t w = level > 4000 ? 1200 : level * 1200 / 4000;
	gfx_fill(40, 400, 1200, 60, 0x303848);
	gfx_fill(40, 400, (int)w, 60, col);
	char s[32], *p = str_cat(s, "level "); str_u(p, level);
	gfx_text(40, 480, s, &font16x32, 1, 0xffffff);
	dcache_flush();
	display_flip(fb);
}

/* sample for ms, interleaved channels nch; returns rms of channel 0, peak in *pk; live display */
static uint32_t listen(const char *what, const char *say, uint32_t col, int nch, uint32_t ms, uint32_t *pk)
{
	wr32(CODEC + 0x030, rd32(CODEC + 0x030) | 1u);               /* flush */
	uint64_t sq = 0, wsq = 0; uint32_t n = 0, wn = 0, peak = 0, shown = 0, lvl = 0, i = 0;
	uint32_t t0 = millis();
	while (millis() - t0 < ms) {
		uint32_t cnt = (rd32(CODEC + 0x038) >> 8) & 0xFF;
		while (cnt--) {
			int16_t v = (int16_t)rd32(CODEC + 0x040);
			if ((i++ % (uint32_t)nch) != 0) continue;
			uint32_t a = (uint32_t)(v < 0 ? -v : v);
			if (a > peak) peak = a;
			sq += (uint64_t)a * a; n++;
			wsq += (uint64_t)a * a; wn++;
		}
		if (millis() - shown > 150) { shown = millis(); if (wn) lvl = isqrt((uint32_t)(wsq / wn)); wsq = 0; wn = 0; screen(what, say, lvl, col); }
	}
	*pk = peak;
	return n ? isqrt((uint32_t)(sq / n)) : 0;
}

static void trial(const char *what, uint32_t r300, uint32_t r304, uint32_t r308, uint32_t bias, uint32_t mask)
{
	wr32(CODEC + 0x300, r300);
	wr32(CODEC + 0x304, r304);
	wr32(CODEC + 0x308, r308);
	wr32(CODEC + 0x318, (rd32(CODEC + 0x318) & ~((1u << 7) | (1u << 20))) | bias);
	wr32(CODEC + 0x050, (3u << 16) | mask);
	int nch = (mask & 1) + ((mask >> 1) & 1) + ((mask >> 2) & 1);
	udelay(300000);
	uint32_t pq, pt;
	uint32_t q = listen(what, "Stay quiet...", 0x8aa0c8, nch, 4000, &pq);
	uint32_t t = listen(what, "TALK now (near the mic)", 0x40c060, nch, 4000, &pt);
	logf("  %-34s quiet rms %5u peak %5u | talk rms %5u peak %5u%s\n", what, q, pq, t, pt, t > 3 * q + 20 ? "   <-- responds" : "");
}

int main(void)
{
	log_reset();
	if (display_up(FB0)) logf("micprobe: display failed\n");
	display_brightness(10);
	logf("microphone probe\n");
	if (audio_init()) return 1;                                   /* clocks, analog power */
	wr32(CCU + 0xA54, (1u << 31) | (2u << 24) | 24u);              /* ADC clock 24.576 MHz */
	wr32(CODEC + 0x034, (0xA0u << 16) | (0xA0u << 8) | 0xA0u);     /* ADC digital volumes 0 dB */
	wr32(CODEC + 0x030, (0u << 29) | (1u << 28) | (1u << 24) | (0xFu << 4));   /* 48 kHz, on, 16-bit */
	const uint32_t EN = 1u << 31, PRE = 1u << 30, SE = 1u << 28, BIAS = (1u << 7) | (1u << 20);
	for (int k = 3; k > 0; k--) { char s[24], *p = str_cat(s, "starting in "); str_u(p, (unsigned)k); screen("get near the head unit's mic", s, 0, 0xffc040); udelay(1000000); }
	trial("MIC3 single-ended, gain 21, bias", 0, 0, EN | PRE | SE | (21u << 8), BIAS, 4);
	trial("MIC3 single-ended, gain 31, bias", 0, 0, EN | PRE | SE | (31u << 8), BIAS, 4);
	trial("MIC3 differential, gain 21, bias", 0, 0, EN | PRE | (21u << 8), BIAS, 4);
	trial("MIC3 single-ended, gain 21, no bias", 0, 0, EN | PRE | SE | (21u << 8), 0, 4);
	trial("MIC1 single-ended, gain 21, bias", EN | PRE | SE | (21u << 8), 0, 0, BIAS, 1);
	trial("MIC2 single-ended, gain 21, bias", 0, EN | PRE | SE | (21u << 8), 0, BIAS, 2);
	screen("done", "Finished: thanks!", 0, 0xffffff);
	logf("done\n");
	return 0;
}
