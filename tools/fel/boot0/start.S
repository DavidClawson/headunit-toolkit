/*
 * start.S: our boot0's header and entry points (see README.md).
 *
 * 0x20000  eGON.BT0 header: the boot ROM checks the magic, the additive
 *          checksum and the length, loads the image here and jumps to 0x20000.
 * 0x20030  "HUB0", version, boot0_args (0x20038)
 * 0x20040  fel_entry: for tests under FEL (`xfel exec 0x20040`), returns.
 */
#include "../bootsel/fwboot.h"
	.equ RTC_GP3,   0x0709010C

	.section .text.start, "ax"
	.global _start
_start:
	.option push
	.option norvc                       /* a full 4-byte jump: the header layout is fixed */
	j	reset                       /* 0x00 */
	.option pop
	.ascii	"eGON.BT0"                  /* 0x04 */
	.word	0x5F0A6C39                  /* 0x0c checksum, set by mkimage.py */
	.word	0                           /* 0x10 length, set by mkimage.py */
	.word	0x30                        /* 0x14 public header size */
	.word	0                           /* 0x18 */
	.word	0x20000                     /* 0x1c */
	.word	0x20000                     /* 0x20 run address */
	.word	0                           /* 0x24 */
	.org	0x28
	.ascii	"HUB0boot"                  /* 0x28 */
	.word	0x30425548                  /* 0x30 B0_MAGIC */
	.word	1                           /* 0x34 B0_VERSION */
	.org	0x38
	.global boot0_args
boot0_args:
	.word	0                           /* 0x38 */
	.word	0                           /* 0x3c */

	.org	0x40
	.global fel_entry
fel_entry:
	la	t0, saved
	sd	ra, 0(t0)
	sd	sp, 8(t0)
	sd	gp, 16(t0)
	sd	tp, 24(t0)
	sd	s0, 32(t0)
	sd	s1, 40(t0)
	csrr	t1, mstatus
	sd	t1, 48(t0)
	call	setup
	li	a0, 1
	call	boot0_main
	la	t0, saved
	ld	ra, 0(t0)
	ld	sp, 8(t0)
	ld	gp, 16(t0)
	ld	tp, 24(t0)
	ld	s0, 32(t0)
	ld	s1, 40(t0)
	ld	t1, 48(t0)
	csrw	mstatus, t1
	ret

reset:                                  /* from the boot ROM: as stock boot0 0x203c8 */
	csrw	mie, zero
	li	t1, 0x400000                /* mxstatus.MAEE */
	csrs	0x7c0, t1
	li	t2, 0x30013                 /* mcor: invalidate I/D caches, BHT, BTB */
	csrs	0x7c2, t2
	li	sp, 0x48000
	call	setup
	li	a0, 0
	call	boot0_main
1:	j	1b

/* gp, FPU, .bss: shared by both entries (stack already set) */
setup:
	.option push
	.option norelax
	la	gp, __global_pointer$
	.option pop
	li	t0, 0x2000                  /* mstatus.FS = initial */
	csrs	mstatus, t0
	fscsr	zero
	la	t0, __bss_start
	la	t1, __bss_end
1:	bgeu	t0, t1, 2f
	sd	zero, 0(t0)
	addi	t0, t0, 8
	j	1b
2:	ret

/* boot0_jump(entry, a0, a1): caches written back, I-cache invalidated, jump */
	.global boot0_jump
boot0_jump:
	mv	t3, a0
	mv	a0, a1
	mv	a1, a2
	.word	0x0030000b                  /* th.dcache.ciall */
	fence	rw, rw
	.word	0x0100000b                  /* th.icache.iall */
	fence.i
	jr	t3

/*
 * fel_enter(disarm): the boot ROM's FEL mode, as tools/fel/bootsel/stub.S
 * fel_tramp: repeat the ROM's setup from 0x22-0x86, enter at 0x9e (just past
 * its watchdog disarm). disarm != 0: disarm the watchdog first, like the ROM.
 */
	.global fel_enter
fel_enter:
	beqz	a0, 1f
	li	t0, WDT_MODE
	li	t1, WDT_KEY
	sw	t1, 0(t0)
1:	li	s1, 92
	li	t1, 0x400000
	csrs	0x7c0, t1
	li	t2, 0x70013
	csrs	0x7c2, t2
	csrci	mstatus, 8
	csrw	mie, zero
	li	t0, 0x3320
	csrw	mtvec, t0
	li	t0, 0x9e
	jr	t0

	.section .data
	.balign 8
saved:	.fill 7, 8, 0
