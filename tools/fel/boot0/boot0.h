/* boot0.h: our own boot0 (see README.md). */
#pragma once
#include <stdint.h>

/* boot0_args (header word at 0x20038): what to do. The boot ROM loads the image
   with 0 there; a FEL test writes another value before `xfel exec 0x20040`. */
#define B0_NOR          0   /* power-up from NOR: FEL window, then pick */
#define B0_TEST_STOCK   1   /* FEL: clocks, DRAM, read + unpack stock, check, return */
#define B0_RUN_STOCK    2   /* FEL: ... and start stock */
#define B0_RUN_OURS     3   /* FEL: start ours as the picker would (GP5, watchdog) */
#define B0_PICK         4   /* FEL: the NOR-boot decision without the FEL window */
#define B0_STOCK_NOUART 5   /* FEL: as RUN_STOCK but no UART on: should hang (docs/session-a.md) */

#define B0_MAGIC        0x30425548      /* "HUB0" at 0x20030: marks our boot0 */
#define B0_VERSION      1

/* result codes, also in the log */
enum { B0_OK = 0, B0_E_DRAM = 1, B0_E_PKG = 2, B0_E_ITEM = 3, B0_E_LZMA = 4, B0_E_FLASH = 5, B0_E_REC = 6 };

void clock_init(void);
unsigned long sunxi_dram_init(void);

/* start.S */
void boot0_jump(uintptr_t entry, uintptr_t a0, uintptr_t a1) __attribute__((noreturn));
void fel_enter(int disarm) __attribute__((noreturn));
