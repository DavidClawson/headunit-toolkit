/*
 * carplaytest.c: the CarPlay receiver (carplay.c) on its own under FEL, with the full diagnostic
 * screen: USB, iAP2, MFi, network, pairing and session state, then the video with a two-line
 * stats strip. Unplug and plug the phone back in to test a second session.
 *
 * Run with: tools/fel/felrun.py dram/carplaytest.bin --detach
 * Mac self-test (no iPhone): build with -DMACTEST (carplaymac.bin).
 */
#include "lib.h"
#include "display.h"
#include "gfx.h"
#include "audio.h"
#include "tuner.h"
#include "carplay.h"

static char *hex8(char *p, uint32_t v) { for (int i = 28; i >= 0; i -= 4) *p++ = "0123456789abcdef"[(v >> i) & 15]; *p = 0; return p; }

void on_trap(void)
{
	uint64_t cause, epc, tval;
	__asm__ volatile("csrr %0, mcause\n\tcsrr %1, mepc\n\tcsrr %2, mtval" : "=r"(cause), "=r"(epc), "=r"(tval));
	uint32_t fb = display_fb() == FB0 ? FB1 : FB0;
	gfx_target(fb);
	gfx_clear(0xa00000);
	char s[64], *p;
	gfx_text(40, 60, "CarPlay test crashed", &font16x32, 3, 0xffffff);
	p = str_cat(s, (cause >> 63) ? "interrupt " : "cause "); p = hex8(p, (uint32_t)cause);
	gfx_text(40, 200, s, &font16x32, 2, 0xffffff);
	p = str_cat(s, "pc    "); p = hex8(p, (uint32_t)epc);
	gfx_text(40, 270, s, &font16x32, 2, 0xffffff);
	p = str_cat(s, "addr  "); p = hex8(p, (uint32_t)tval);
	gfx_text(40, 340, s, &font16x32, 2, 0xffffff);
	dcache_flush();
	display_flip(fb);
	for (;;) ;
}
__asm__(".align 4\n cp_trap_entry:\n la sp, __stack_top\n call on_trap\n 1: j 1b\n");
extern char cp_trap_entry[];

int main(void)
{
	log_reset();
	if (display_up(FB0)) logf("carplaytest: display failed\n");
	display_brightness(10);
	dcache_enable();                                     /* pairing maths and the video rotate (13x); USB is PIO, DMA readers get flushes */
	__asm__ volatile("csrw mtvec, %0" :: "r"(cp_trap_entry));
	__asm__ volatile("csrci mstatus, 8\n\tcsrw mie, zero");   /* keep the boot ROM's USB handler out */
	carplay_debug = 1;
#ifdef MACTEST
	carplay_mactest();
#else
	sound_init(); snd_vol = 24; snd_muted = 0; sound_input(SOUND_IN_F133); sound_apply();   /* amp: the F133's own audio */
	if (audio_init()) logf("carplaytest: audio init failed\n");
	carplay_init();
	for (;;) {
		carplay_poll();
		audio_service();
	}
#endif
	return 0;
}
