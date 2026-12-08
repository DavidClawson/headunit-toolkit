/* backup.c: see backup.h. */
#include "lib.h"
#include "gfx.h"
#include "display.h"
#include "fw.h"
#include "spinor.h"
#include "usbms.h"
#include "fat32w.h"
#include "settings.h"
#include "carplay.h"
#include "backup.h"

#define FLASH_SIZE 0x1000000u

static const char *stick;
static uint32_t last_draw;

static void screen(const char *title, const char *a, const char *b, int pct, uint32_t accent)
{
	uint32_t fb = display_fb() == FB0 ? FB1 : FB0;
	gfx_target(fb);
	gfx_clear(0x0b1224);
	gfx_text((GW - gfx_text_w(title, &font16x32, 1)) / 2, 200, title, &font16x32, 1, accent);
	if (a) gfx_text((GW - gfx_text_w(a, &font16x32, 1)) / 2, 300, a, &font16x32, 1, 0xffffff);
	if (b) gfx_text((GW - gfx_text_w(b, &font8x16, 1)) / 2, 360, b, &font8x16, 1, 0xc8d4ec);
	if (pct >= 0) {
		gfx_rrect(240, 430, 800, 36, 12, 0x2a3f6a);
		gfx_rrect(240, 430, 8 + 792 * (pct > 100 ? 100 : pct) / 100, 36, 12, accent);
	}
	const char *k = "This copy holds this unit's own settings and calibration. Keep it.";
	gfx_text((GW - gfx_text_w(k, &font8x16, 1)) / 2, 560, k, &font8x16, 1, 0x8aa0c8);
	display_flip(fb);
}

static void progress(int phase, uint32_t done, uint32_t total)
{
	fw_pet();
	if (done < total && millis() - last_draw < 250) return;
	last_draw = millis();
	char s[64], *p = str_cat(s, phase ? "Checking the copy: " : "Copying the flash: ");
	p = str_u(p, done >> 20); p = str_cat(p, " of "); p = str_u(p, total >> 20); str_cat(p, " MB");
	screen("Backing up the flash to the USB stick", s, stick, (int)(((uint64_t)done * 50) / total) + phase * 50, 0x4dabf7);
}

static int src(void *ctx, uint32_t off, void *buf, unsigned n) { (void)ctx; return spinor_read(off, buf, n); }
static int dev_rd(void *c, uint32_t lba, void *b, unsigned n) { (void)c; fw_pet(); return usbms_read(lba, b, n); }
static int dev_wr(void *c, uint32_t lba, const void *b, unsigned n) { (void)c; fw_pet(); return usbms_write(lba, b, n); }

static void hold(uint32_t ms)
{
	uint32_t t0 = millis();
	while (millis() - t0 < ms) { fw_pet(); udelay(10000); }
}

int backup_run(int automatic)
{
	if (carplay_state() != CP_WAITING) {
		screen("Backing up the flash", "Unplug the iPhone first", "the USB port is in use", -1, 0xff8787);
		hold(3000);
		return -1;
	}
	if (!automatic) screen("Backing up the flash", "Looking for a USB stick...", "in the USB port; FAT32, 17 MB free", -1, 0x4dabf7);
	logf("backup: looking for a stick (%s)\n", automatic ? "first boots" : "Settings");
	int r = usbms_open(automatic ? 2500 : 10000);
	if (r) {
		logf("backup: %s\n", usbms_error());
		int none = !usbms_found();
		usbms_close(); carplay_usb_restart();
		if (automatic && none) return 1;
		screen("Backing up the flash: no stick", usbms_error(), "plug a FAT32 USB stick into the USB port and try again", -1, 0xff8787);
		hold(4000);
		return none ? 1 : -1;
	}
	stick = usbms_name();
	last_draw = 0;
	struct fat_dev d = { dev_rd, dev_wr, 0, usbms_sectors() };
	char name[13];
	uint32_t crc = 0, t0 = millis();
	int e = fat_write_new(&d, "FLASH", FLASH_SIZE, src, 0, progress, name, &crc);
	usbms_close(); carplay_usb_restart();
	if (e) {
		logf("backup: failed: %s (%d)\n", fat_err(e), e);
		screen("The backup didn't finish", fat_err(e), "nothing on the stick was changed except unused space", -1, 0xff8787);
		hold(6000);
		return -1;
	}
	cfg.backed_up = 1;
	settings_save_now();
	static const char hx[] = "0123456789abcdef";
	char a[64], b[96], *p = str_cat(a, "Saved ");
	p = str_cat(p, name); p = str_cat(p, " to the stick");
	p = str_cat(b, "16 MB, CRC-32 ");
	for (int i = 28; i >= 0; i -= 4) *p++ = hx[(crc >> i) & 15];
	*p = 0;
	p = str_cat(p, ", "); p = str_u(p, (millis() - t0) / 1000); str_cat(p, " s");
	logf("backup: %s on %s, crc32 %x, %u ms\n", name, stick, crc, millis() - t0);
	screen("Flash backed up", a, b, 100, 0x51cf66);
	hold(5000);
	return 0;
}
