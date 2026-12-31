/*
 * app.c: event-loop demo. One loop: input events (touch + front-panel keys)
 * change the state, and a changed state is redrawn into the back buffer and
 * flipped on vblank. Runs 60 s.
 *
 *   knob CW/CCW: move the focus ring    knob push: open the focused tile
 *   tap a tile: open it                 "< Back" (or knob push) on a page: return
 *   phone key: banner for 2 s
 *   Radio page: see radio_ui.c (knob push switches the knob mode there; Back leaves)
 *   Bluetooth page: see bt_ui.c (knob = volume, push = play/pause; Back leaves)
 *   hold the status bar 3 s: reboot into stock firmware once (fw.c)
 *   the power icon (right end of the status bar): standby. Backlight, key lights and sound
 *   off, CarPlay hidden, Bluetooth off; any key or touch wakes it where it was
 *   Settings page: see settings_ui.c (button colour, brightness, reboot to
 *   stock, and the watchdog freeze test)
 *   iPhone on USB-A: CarPlay (carplay.c) takes the screen, touch and the F133 audio;
 *   the knob is volume. Unplug it and the last page comes back.
 *
 * Under FEL it runs 60 s and returns:   felrun.py dram/app.bin --timeout 120
 * As boot firmware (mkfw.py app.bin -> NOR 0x120000) it runs forever.
 */
#include "lib.h"
#include "display.h"
#include "gfx.h"
#include "home.h"
#include "input.h"
#include "mcu.h"
#include "fw.h"
#include "radio_ui.h"
#include "bt.h"
#include "bt_ui.h"
#include "call_ui.h"
#include "settings.h"
#include "settings_ui.h"
#include "audio.h"
#include "tuner.h"
#include "carplay.h"
#include "backup.h"

#ifndef SECONDS
#define SECONDS 60
#endif

static struct {
	int page;            /* -1 = home, else the open tile */
	int focus;           /* focused tile on home */
	int pressed;         /* tile (home) or 0 = back button (page) held down, -1 none */
	uint32_t banner_until;
	uint32_t hold_t0;    /* finger down on the status bar since (ms), 0 = no */
	int hold_left;       /* seconds left on the countdown shown */
	char status[200];
	uint32_t press_ms;   /* when the current press started */
	int hold_fired;      /* the current press already counted as a hold */
	int power_down;      /* finger down on the power icon */
} st = { -1, 0, -1, 0, 0, 0, "", 0, 0, 0 };

#define BAR_H 64
#define HOLD_MS 3000

static const uint32_t page_col[HOME_TILES] = { 0xd9480f, 0x1971c2, 0x2f9e44, 0x6741d9 };
#define BACK_X 24
#define BACK_Y 88
#define BACK_W 200
#define BACK_H 72

static uint32_t now_ms(void) { return millis(); }

/* the power icon: right end of the status bar; its touch area is wider than it looks */
#define PWR_X (GW - 64)
#define PWR_HIT_X (GW - 110)
static int in_power(int x, int y) { return y < BAR_H && x >= PWR_HIT_X; }

static void power_icon(uint32_t c)
{
	int cx = PWR_X + 20, cy = BAR_H / 2;
	gfx_rring(cx - 15, cy - 15, 30, 30, 15, 4, c);     /* the ring */
	gfx_fill(cx - 7, cy - 19, 14, 14, st.power_down == 1 ? 0x2b3a5c : 0x0b1222);   /* its gap at the top */
	gfx_fill(cx - 2, cy - 19, 4, 18, c);                /* the stroke */
}

static void status_bar(void)
{
	gfx_fill(0, 0, GW, BAR_H, st.hold_t0 ? 0x5c1a1a : 0x0b1222);
	gfx_text(32, 16, "HEADUNIT", &font16x32, 1, 0xffffff);
	if (st.hold_t0) {
		char s[48], *p = str_cat(s, "keep holding: stock firmware in ");
		p = str_u(p, (unsigned)st.hold_left); str_cat(p, " s");
		gfx_text(GW - 32 - gfx_text_w(s, &font16x32, 1), 16, s, &font16x32, 1, 0xffffff);
		return;
	}
	if (st.power_down == 1) gfx_rrect(PWR_X - 8, 6, 56, BAR_H - 12, 12, 0x2b3a5c);
	power_icon(0xc8d4ec);
	gfx_text(PWR_X - 24 - gfx_text_w(fw_booted() ? "NOR" : "FEL", &font16x32, 1), 16,
	         fw_booted() ? "NOR" : "FEL", &font16x32, 1, 0x8aa0c8);
}

/* ---- standby: dark and quiet until any key or touch ---- */
static int standby, sb_muted, sb_carplay;
static uint32_t sb_since;
static void standby_enter(void)
{
	if (standby) return;
	standby = 1; sb_since = millis();
	sb_muted = snd_muted;
	snd_muted = 1; sound_apply();                       /* not saved: cfg.muted keeps the user's choice */
	sb_carplay = 0;
	display_brightness(0);
	mcu_key_led(LED_OFF);
	bt_policy(1, cfg.bt_manual);                        /* Bluetooth off while we sleep */
	logf("app: standby\n");
}
static void standby_exit(void)
{
	if (!standby) return;
	standby = 0;
	display_brightness(cfg.bright ? cfg.bright : 10);
	mcu_key_led(cfg.led);
	snd_muted = sb_muted; sound_apply();
	if (!cfg.bt_off) bt_policy(0, cfg.bt_manual);       /* back on; with auto-connect off, the 30 s window restarts */
	if (sb_carplay && carplay_state() == CP_HIDDEN) carplay_show(1);
	logf("app: awake after %u s\n", (millis() - sb_since) / 1000);
}

static void draw(void)
{
	if (st.page < 0) {
		home_draw();
		if (st.pressed >= 0) home_tile(st.pressed, 1);
		int x, y, w, h;
		home_tile_rect(st.focus, &x, &y, &w, &h);
		gfx_rring(x - 12, y - 12, w + 24, h + 24, 40, 5, 0xffffff);
		status_bar();
	} else {
		uint32_t c = page_col[st.page];
		gfx_vgrad(0, 0, GW, GH, gfx_mix(c, 0x000000, 120), 0x070a12);
		status_bar();
		gfx_rrect(BACK_X, BACK_Y, BACK_W, BACK_H, 20, st.pressed == 0 ? gfx_mix(c, 0xffffff, 90) : c);
		gfx_text(BACK_X + 36, BACK_Y + 20, "< Back", &font16x32, 1, 0xffffff);
		if (st.page == 0) radio_draw(st.pressed);
		else if (st.page == 1) bt_ui_draw(st.pressed);
		else if (st.page == 3) settings_ui_draw(st.pressed);
		else {
			const char *n = home_tile_name(st.page);
			gfx_text((GW - gfx_text_w(n, &font16x32, 3)) / 2, 260, n, &font16x32, 3, 0xffffff);
			const char *m = st.page == 2 ? (carplay_state() == CP_WAITING ? "Plug an iPhone into the USB port" : "CarPlay is starting...")
			                             : "nothing here yet: knob push or Back to return";
			gfx_text((GW - gfx_text_w(m, &font8x16, 1)) / 2, 400, m, &font8x16, 1, 0xc8d4ec);
		}
	}
	if (bt.call) call_ui_draw(st.pressed);
	const char *note = carplay_state() == CP_CONNECTING ? "iPhone: starting CarPlay..." : st.page == 0 ? radio_note() : 0;
	if (!note && carplay_state() == CP_HIDDEN && st.page < 0) note = "CarPlay: press home to return";
	if (now_ms() < st.banner_until || note) {
		gfx_rrect(340, 160, 600, 90, 30, 0x2b8a3e);
		const char *b = note ? note : "Phone key";
		gfx_text((GW - gfx_text_w(b, &font16x32, 1)) / 2, 589, b, &font16x32, 1, 0xffffff);
	}
	gfx_fill(0, GH - 40, GW, 40, 0x0b1222);
	gfx_text(24, GH - 28, st.status, &font8x16, 1, 0x8aa0c8);
}

static int in_back(int x, int y)
{
	return x >= BACK_X && x < BACK_X + BACK_W && y >= BACK_Y && y < BACK_Y + BACK_H;
}

static void describe(const event *e)
{
	static const char *names[] = { "", "touch down", "touch move", "touch up", "key" };
	char *p = str_cat(st.status, "last event: ");
	p = str_cat(p, names[e->type]);
	if (e->type == EV_KEY) {
		p = str_cat(p, e->key == MCU_KEY_CW ? " knob CW" : e->key == MCU_KEY_CCW ? " knob CCW" :
		               e->key == MCU_KEY_KNOB ? " knob push" : e->key == MCU_KEY_PHONE ? " phone" : " ?");
	} else {
		p = str_cat(p, " "); p = str_u(p, (unsigned)e->x); p = str_cat(p, ","); p = str_u(p, (unsigned)e->y);
	}
	p = str_cat(p, "   at "); p = str_u(p, e->ms); str_cat(p, " ms");
}


static void open_page(void)
{
	if (st.page == 2 && carplay_state() == CP_HIDDEN) { carplay_show(1); st.page = -1; return; }   /* the CarPlay tile */
	if (st.page == 0) { radio_open(); cfg.source = SRC_RADIO; }
	if (st.page == 1) { bt_ui_open(); cfg.source = SRC_BT; }
}

/* returns 1 if the screen needs redrawing */
static int handle_call(const event *e)
{
	if (e->type == EV_KEY) {
		if (e->key == MCU_KEY_CW || e->key == MCU_KEY_CCW) sound_step(e->key == MCU_KEY_CW ? 1 : -1);
		if (e->key == MCU_KEY_KNOB) call_ui_knob_push();
		return 1;
	}
	int p = call_ui_hit(e->x, e->y);
	if (e->type == EV_TOUCH_UP) {
		if (st.pressed >= 0 && p == st.pressed) call_ui_press(p);
		st.pressed = -1;
		return 1;
	}
	if (p == st.pressed) return 0;
	st.pressed = p;
	return 1;
}

static int handle(const event *e)
{
	if (bt.call) return handle_call(e);
	int home = st.page < 0;
	switch (e->type) {
	case EV_KEY:
		if (st.page == 0 && (e->key == MCU_KEY_CW || e->key == MCU_KEY_CCW))
			return radio_knob(e->key == MCU_KEY_CW ? 1 : -1);
		if (st.page == 1 && (e->key == MCU_KEY_CW || e->key == MCU_KEY_CCW))
			return bt_ui_knob(e->key == MCU_KEY_CW ? 1 : -1);
		if (st.page == 1 && e->key == MCU_KEY_KNOB) return bt_ui_knob_push();
		if (st.page == 3 && (e->key == MCU_KEY_CW || e->key == MCU_KEY_CCW))
			return settings_ui_knob(e->key == MCU_KEY_CW ? 1 : -1);
		if (e->key == MCU_KEY_CW && home) st.focus = (st.focus + 1) % HOME_TILES;
		else if (e->key == MCU_KEY_CCW && home) st.focus = (st.focus + HOME_TILES - 1) % HOME_TILES;
		else if (e->key == MCU_KEY_KNOB && st.page == 0) return radio_knob_push();   /* Back button leaves */
		else if (e->key == MCU_KEY_KNOB) { st.page = home ? st.focus : -1; open_page(); }
		else if (e->key == MCU_KEY_PHONE) st.banner_until = now_ms() + 2000;
		else if (e->key == MCU_KEY_HOME) {
			if (st.page < 0 && carplay_state() == CP_HIDDEN) carplay_show(1);   /* home screen: back to CarPlay */
			else st.page = -1;                                                 /* a page: our home screen */
		}
		return 1;
	case EV_TOUCH_DOWN:
	case EV_TOUCH_MOVE: {
		int on_bar = e->y < BAR_H;
		if (e->type == EV_TOUCH_DOWN && in_power(e->x, e->y)) { st.power_down = 1; st.pressed = -1; return 1; }
		if (st.power_down) {
			int was = st.power_down; st.power_down = in_power(e->x, e->y) ? 1 : 2;   /* 2: slid off, still held */
			return was != st.power_down;
		}
		if (on_bar && e->type == EV_TOUCH_DOWN) {
			st.hold_t0 = e->ms ? e->ms : 1; st.hold_left = HOLD_MS / 1000; st.pressed = -1;
			return 1;
		}
		if (st.hold_t0) {
			if (on_bar) return 0;
			st.hold_t0 = 0;                          /* slid off the bar: cancel */
			return 1;
		}
		if (e->type == EV_TOUCH_MOVE && st.hold_fired) return 0;   /* a hold took this touch */
		int p = home ? home_hit(e->x, e->y) :
		        st.page == 0 && radio_modal() ? radio_hit(e->x, e->y) :
		        in_back(e->x, e->y) ? 0 : st.page == 0 ? radio_hit(e->x, e->y) :
		        st.page == 1 ? bt_ui_hit(e->x, e->y) :
		        st.page == 3 ? settings_ui_hit(e->x, e->y) : -1;
		if (e->type == EV_TOUCH_DOWN) {
			st.press_ms = e->ms; st.hold_fired = 0;
			if (p >= 0 && !cfg.no_clicks) audio_click();
		}
		else if (p != st.pressed) { st.press_ms = e->ms; st.hold_fired = 0; }   /* slid onto another button */
		if (p == st.pressed) return e->type == EV_TOUCH_DOWN;
		st.pressed = p;
		return 1;
	}
	case EV_TOUCH_UP:
		if (st.power_down) { int go = st.power_down == 1; st.power_down = 0; if (go) standby_enter(); return 1; }
		if (st.hold_t0) { st.hold_t0 = 0; return 1; }
		if (st.pressed >= 0) {
			if (home) { st.focus = st.pressed; st.page = st.pressed; open_page(); }
			else if (st.pressed == 0) st.page = -1;
			else if (st.page == 0 && !st.hold_fired) radio_press(st.pressed);
			else if (st.page == 1) bt_ui_press(st.pressed);
			else if (st.page == 3) settings_ui_press(st.pressed);
		}
		st.pressed = -1;
		return 1;
	}
	return 0;
}

/* over CarPlay: a translucent volume box on the UI layer (ARGB above the video) for 1.5 s */
#define OV_X 390
#define OV_Y 560
#define OV_W 500
#define OV_H 110
static int cp_key_seen = -1;                          /* an unrecognised key, shown instead of the volume */
static void cp_volume_overlay(int show)
{
	static uint32_t until; static int up;
	if (show) {
		until = millis() + 1500;
		gfx_target(display_fb());
		gfx_rrect(OV_X, OV_Y, OV_W, OV_H, 24, 0xB0101830);
		char s[24], *p;
		if (cp_key_seen >= 0) { p = str_cat(s, "key 0x"); *p++ = "0123456789ABCDEF"[(cp_key_seen >> 4) & 15]; *p++ = "0123456789ABCDEF"[cp_key_seen & 15]; *p = 0; }
		else { p = str_cat(s, snd_muted ? "Muted" : "Volume "); if (!snd_muted) p = str_u(p, (unsigned)snd_vol); }
		gfx_text(OV_X + 28, OV_Y + 16, s, &font16x32, 1, 0xFFFFFFFF);
		int bw = OV_W - 56, fill = snd_muted ? 0 : bw * snd_vol / SOUND_MAX;
		gfx_fill(OV_X + 28, OV_Y + 68, bw, 16, 0x80FFFFFF);
		gfx_fill(OV_X + 28, OV_Y + 68, fill, 16, snd_muted ? 0xFFFF6060 : 0xFF40C060);
		dcache_flush();
		up = 1;
	} else if (up && (int32_t)(millis() - until) > 0) {
		gfx_target(display_fb());
		gfx_fill(OV_X, OV_Y, OV_W, OV_H, 0);           /* fully transparent again */
		dcache_flush();
		up = 0;
	}
}

/* a crash shows where, instead of a frozen or blank screen */
static char *hex8(char *p, uint32_t v) { for (int i = 28; i >= 0; i -= 4) *p++ = "0123456789abcdef"[(v >> i) & 15]; *p = 0; return p; }
void on_trap(void)
{
	uint64_t cause, epc, tval;
	__asm__ volatile("csrr %0, mcause\n\tcsrr %1, mepc\n\tcsrr %2, mtval" : "=r"(cause), "=r"(epc), "=r"(tval));
	uint32_t fb = display_fb() == FB0 ? FB1 : FB0;
	gfx_target(fb);
	gfx_clear(0xa00000);
	char s[64], *p;
	gfx_text(40, 60, "Firmware crashed", &font16x32, 3, 0xffffff);
	p = str_cat(s, (cause >> 63) ? "interrupt " : "cause "); p = hex8(p, (uint32_t)cause);
	gfx_text(40, 200, s, &font16x32, 2, 0xffffff);
	p = str_cat(s, "pc    "); p = hex8(p, (uint32_t)epc);
	gfx_text(40, 270, s, &font16x32, 2, 0xffffff);
	p = str_cat(s, "addr  "); p = hex8(p, (uint32_t)tval);
	gfx_text(40, 340, s, &font16x32, 2, 0xffffff);
	logf("app: TRAP cause %x pc %x addr %x\n", (uint32_t)cause, (uint32_t)epc, (uint32_t)tval);
	dcache_flush();
	display_flip(fb);
	for (;;) ;                                         /* the watchdog (booted from NOR) restarts us */
}
__asm__(".align 4\n app_trap_entry:\n la sp, __stack_top\n call on_trap\n 1: j 1b\n");
extern char app_trap_entry[];

static int audio_up;
void display_idle(void) { if (audio_up) audio_service(); }   /* the vblank wait keeps the ring topped up */

int main(void)
{
	log_reset();
	__asm__ volatile("csrw mtvec, %0" :: "r"(app_trap_entry));
	__asm__ volatile("csrci mstatus, 8\n\tcsrw mie, zero");   /* no interrupts: under FEL the boot ROM's USB handler would take USB0 from CarPlay */
	int nor = fw_init();
	uint32_t mhcr0 = mhcr();
	dcache_enable();                                   /* every flip flushes; audio DMA flushes too */
	if (display_up(FB0)) { logf("app: display_up failed\n"); return 1; }
	int ti = input_init();
	settings_load();
	snd_vol = cfg.vol; snd_muted = cfg.muted;
	display_brightness(cfg.bright ? cfg.bright : 10);
	mcu_start();                                       /* the key LED command needs it */
	if (cfg.led < LED_PURPLE || cfg.led > LED_GREEN) cfg.led = LED_WHITE;   /* solid colours only */
	mcu_key_led(cfg.led);
	bt_init();
	bt_policy(cfg.bt_off, cfg.bt_manual);              /* the module reconnects by itself: apply our switches */
	if (audio_init()) logf("app: audio init failed\n");
	else audio_up = 1;
	int cpi = carplay_init();                          /* USB-A waits for an iPhone */
	/* resume the last source, on its page (Back goes home) */
	st.page = st.focus = cfg.source == SRC_BT ? 1 : 0;
	open_page();
	/* the first boots after the stick install: copy the flash to the stick still in the port.
	   Before fw_boot_ok(), so a hang here leaves TRYING set and the next boot is stock */
	if (nor && !cfg.backed_up && cfg.backup_tries < BACKUP_AUTO_TRIES) {
		cfg.backup_tries++;
		settings_save_now();                           /* counted before trying: a crash here can't repeat forever */
		backup_run(1);
	}
	fw_boot_ok();                                      /* up: the selector's watchdog can stand down */
	str_cat(st.status, ti ? "touch not answering; keys only" : "ready: touch a tile or turn the knob");
	logf("app: input_init %d, carplay_init %d, %s; mhcr %x -> %x\n", ti, cpi, nor ? "booted from NOR" : "under FEL", mhcr0, mhcr());

	uint32_t back = display_fb() == FB0 ? FB1 : FB0;
	int dirty = 1, banner = 0;
	unsigned events = 0, redraws = 0, worst = 0, logged = 0;
	uint32_t t0 = millis();
	while (nor || millis() - t0 < SECONDS * 1000u) {
		fw_pet();
		settings_tick();
		audio_service();
		/* touch sounds: only while the source is Bluetooth with nothing playing (the BD3702
		   switches inputs, it doesn't mix), so the F133 can be heard instead */
		sound_idle_f133(!cfg.no_clicks && snd_input == SOUND_IN_BT && !bt.playing && !bt.call);
		/* CarPlay: while the phone is on screen it has the display, touch and the F133 audio;
		   we keep the knob (volume) and everything in the background */
		{
			static int cp_prev = CP_WAITING; static uint8_t in_before;
			carplay_poll();
			int cps = carplay_state();
			if (cps != cp_prev) {
				logf("app: carplay %d -> %d\n", cp_prev, cps);
				int was_cp = cp_prev == CP_VIDEO || cp_prev == CP_HIDDEN, is_cp = cps == CP_VIDEO || cps == CP_HIDDEN;
				if (cps == CP_VIDEO) { input_touch_pause(1); if (!was_cp) { in_before = snd_input; audio_stats.max_gap_ms = 0; } sound_input(SOUND_IN_F133); }   /* the gap stat counts from CarPlay's start */
				if (cp_prev == CP_VIDEO) input_touch_pause(0);
				if (cps == CP_HIDDEN) { st.page = -1; st.pressed = -1; }   /* home: our home screen */
				if (was_cp && !is_cp) sound_input(in_before);   /* the phone went: back to what played before */
				cp_prev = cps;
				dirty = 1;
			}
			static uint32_t cp_shown;
			if (cps != CP_VIDEO && millis() - cp_shown > 500) {   /* diagnostic line in the status bar */
				cp_shown = millis();
				const char *l = carplay_line();
				int k = 0, diff = 0;
				while (l[k] && k < (int)sizeof st.status - 1) { diff |= st.status[k] != l[k]; st.status[k] = l[k]; k++; }
				diff |= st.status[k] != 0; st.status[k] = 0;
				if (diff) dirty = 1;                     /* a full redraw only when the line changed */
			}
			if (standby) {                               /* dark: wait for any key or touch */
				if (cps == CP_VIDEO) { carplay_show(0); sb_carplay = 1; }   /* the phone came up while we slept: keep it hidden */
				event e; int wake = 0;
				while (input_next(&e)) if (e.type == EV_KEY || e.type == EV_TOUCH_UP) wake = 1;   /* the waking touch presses nothing */
				radio_tick(); bt_poll(); bt_policy_tick();
				if (!wake) { udelay(1000); continue; }
				standby_exit();
				st.pressed = -1; st.hold_t0 = 0;
				dirty = 1;
				continue;
			}
			if (cps == CP_VIDEO) {
				event e;
				while (input_next(&e)) {
					if (e.type != EV_KEY) continue;
					if (e.key == MCU_KEY_CW || e.key == MCU_KEY_CCW) sound_step(e.key == MCU_KEY_CW ? 1 : -1);   /* unmutes too */
					else if (e.key == MCU_KEY_KNOB || e.key == MCU_KEY_MUTE) {   /* one toggle per push: a second event within 400 ms is the same push */
						static uint32_t last_push;
						if (millis() - last_push < 400) continue;
						last_push = millis();
						snd_muted = !snd_muted; sound_apply();
					}
					else if (e.key == MCU_KEY_HOME) {      /* our screens in front; CarPlay keeps running */
						carplay_show(0);
						break;
					}
					else { cp_key_seen = e.key; cp_volume_overlay(1); cp_key_seen = -1; continue; }   /* unknown: show its code */
					cfg.vol = snd_vol; cfg.muted = snd_muted;
					cp_volume_overlay(1);
				}
				cp_volume_overlay(0);
				radio_tick(); call_ui_tick(); bt_poll(); bt_policy_tick();
				continue;
			}
		}
		event e;
		while (input_next(&e)) {
			events++;
			if (e.type != EV_TOUCH_MOVE && logged < 40) {
				logf("  %5u ms  type %u key %02x  %d,%d\n", e.ms, e.type, e.key, e.x, e.y);
				logged++;
			}
			if (e.type == EV_KEY && e.key == MCU_KEY_MUTE) e.key = MCU_KEY_KNOB;   /* this unit's knob push (2026-11-28) */
			if (e.type != EV_TOUCH_MOVE) describe(&e);
			dirty |= handle(&e);
		}
		if (st.hold_t0) {
			uint32_t held = millis() - input_t0() - st.hold_t0;
			if (held >= HOLD_MS) {
				st.hold_t0 = 0;
				gfx_target(back);
				gfx_clear(0x000000);
				const char *m = "Rebooting into stock firmware...";
				gfx_text((GW - gfx_text_w(m, &font16x32, 1)) / 2, GH / 2 - 16, m, &font16x32, 1, 0xffffff);
				display_flip(back);
				logf("app: status bar held: rebooting to stock\n");
				udelay(300000);
				fw_boot_stock();
			}
			int left = (int)((HOLD_MS - held + 999) / 1000);
			if (left != st.hold_left) { st.hold_left = left; dirty = 1; }
		}
		if (st.page == 0 && st.pressed > 0 && !st.hold_fired &&
		    millis() - input_t0() - st.press_ms >= RADIO_HOLD_MS) {
			st.hold_fired = 1;
			if (radio_hold(st.pressed)) { st.pressed = -1; dirty = 1; }   /* the popup takes over */
		}
		dirty |= radio_tick() && st.page == 0;
		if (call_ui_tick()) { dirty = 1; st.pressed = -1; st.hold_t0 = 0; }
		{
			static int was_playing;
			dirty |= bt_poll() && (st.page == 1 || bt.call);
			bt_policy_tick();
			/* the phone started playing: follow it, unless the Radio page is open */
			if (bt.playing && !was_playing && !bt.call && st.page != 0 && snd_input != SOUND_IN_BT) {
				sound_input(SOUND_IN_BT);
				cfg.source = SRC_BT;
			}
			was_playing = bt.playing;
		}
		dirty |= st.page == 1 && bt_ui_tick();
		dirty |= st.page == 3 && settings_ui_tick();
		int b = now_ms() < st.banner_until || (st.page == 0 && radio_note());
		if (b != banner) { banner = b; dirty = 1; }
		if (!dirty) { udelay(1000); continue; }
		uint32_t a = ticks();
		gfx_target(back);
		draw();
		display_flip(back);
		back = back == FB0 ? FB1 : FB0;
		unsigned ms = (ticks() - a) / (1000 * TICKS_PER_US);
		if (ms > worst) worst = ms;
		redraws++;
		dirty = 0;
	}
	logf("app: %u events, %u redraws (slowest %u ms incl. vblank wait), %u bad MCU frames\n",
	     events, redraws, worst, mcu_bad_frames);
	return 0;
}
