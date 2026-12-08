/* backup.h: copy the whole 16 MB flash to a USB stick in the USB-A port, as
   FLASHnn.BIN in its top folder (fat32w.c: a new file only, read back and checked).
   Blocking, with its own screen; pets the watchdog. Needs USB0 free: not while an
   iPhone is connected. */
#pragma once
#define BACKUP_AUTO_TRIES 3     /* boots that look for a stick by themselves */
int backup_run(int automatic);  /* 0 saved; 1 no stick (automatic: nothing shown); <0 failed */
