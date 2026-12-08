/*
 * settings.h: what survives a power cycle, kept in the settings sector
 * (FW_SETTINGS, the last 4 KB of our slot). Modules just change cfg; settings_tick()
 * notices the difference and writes it 3 s after the last change.
 */
#pragma once
#include <stdint.h>

#define SET_NFAV 6
enum { SRC_RADIO, SRC_BT };

typedef struct {
	uint8_t vol, muted, source, led;
	uint16_t freq;
	uint8_t bright;         /* 1..10; 0 (older records) = 10 */
	uint8_t no_clicks;      /* touch sounds off (0 = on: the default, and older records) */
	struct { uint16_t f; char name[24]; } fav[SET_NFAV];
	/* added 2026-12-08; older (shorter) records load with these 0 */
	uint8_t bt_off;         /* Bluetooth switched off (AT#CB) */
	uint8_t bt_manual;      /* auto-connect off: drop the module's own reconnect after power-up or wake */
	/* added 2026-12-08 (backup.c) */
	uint8_t backed_up;      /* the flash has been copied to a USB stick */
	uint8_t backup_tries;   /* boots that looked for a stick by themselves */
} settings_t;
#define SETTINGS_V1_LEN __builtin_offsetof(settings_t, bt_off)   /* the record before bt_off */

extern settings_t cfg;

int  settings_load(void);   /* 0 = loaded, 1 = defaults (blank or bad sector) */
int  settings_tick(void);
int  settings_save_now(void);   /* write cfg at once (not 3 s later); 0 ok */   /* call every loop pass; 1 when it just saved */
