/*
 * usbms.h: a USB stick on USB0 (the USB-A port), as host: enumeration, Bulk-Only
 * Transport, and the five SCSI commands a stick needs (INQUIRY, TEST UNIT READY,
 * REQUEST SENSE, READ CAPACITY(10), READ(10)/WRITE(10)). Polled, no interrupts,
 * no hubs, LUN 0, 512-byte blocks only.
 *
 * Shares USB0 with carplay.c: call usbms_open() only while CarPlay is waiting
 * (no phone), and carplay_usb_restart() after usbms_close().
 */
#pragma once
#include <stdint.h>

int  usbms_open(uint32_t wait_ms);     /* host mode, wait for a device, set it up; 0 ok */
const char *usbms_error(void);         /* why usbms_open (or the last transfer) failed */
int  usbms_found(void);                /* usbms_open saw a device on the port (even if not a stick) */
const char *usbms_name(void);          /* the stick's vendor and product (INQUIRY) */
uint32_t usbms_sectors(void);          /* its size in 512-byte blocks */
int  usbms_read(uint32_t lba, void *buf, unsigned count);         /* 0 ok */
int  usbms_write(uint32_t lba, const void *buf, unsigned count);  /* 0 ok */
void usbms_close(void);                /* end the host session (5 V stays on) */
