/* carplay.h: our wired-CarPlay receiver (carplay.c). Single-threaded and polled: call
   carplay_poll() from the main loop. While a phone is on the screen (CP_VIDEO) the module owns
   the VI layer, the UI layer (cleared to transparent), the GT911 and the audio streams; the
   caller stops drawing and stops reading touch, and keeps calling audio_service().
   carplay_show(0) hands the screen and touch back (CP_HIDDEN) while the session, audio and
   decoding carry on; carplay_show(1) brings the latest frame straight back. */
#pragma once

enum { CP_WAITING = 0, CP_CONNECTING = 1, CP_VIDEO = 2, CP_HIDDEN = 3 };

int  carplay_init(void);   /* MFi chip, touch, pairing key, USB0 as host with 5 V on; 0 ok */
void carplay_poll(void);   /* run often; the longest single step is ~2 s (USB reconnect) */
int  carplay_state(void);  /* CP_* */
void carplay_show(int on); /* 0: our UI in front (from CP_VIDEO); 1: CarPlay back (from CP_HIDDEN) */
const char *carplay_line(void);
void carplay_usb_restart(void);   /* someone else (usbms.c) used USB0 while CP_WAITING: set it up as ours again */   /* a one-line summary for a status bar */
extern int carplay_debug;  /* 2: the full diagnostic screen and video strip (carplaytest); 1: the strip over the video only */
#ifdef MACTEST
void carplay_mactest(void);   /* Mac-on-the-cable self-test; doesn't return */
#endif
