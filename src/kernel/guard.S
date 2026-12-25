#include "guard.h"
/* Entry of ds5k_auto.bin (position independent, no TOC). */
	.section .text.start,"ax"
	.globl _start
_start:
	mflr	0
	std	0,16(1)
	stdu	1,-128(1)
	std	2,40(1)
	bl	1f
1:	mflr	3
	addi	3,3,_start-1b		/* r3 = base */
	bl	flush_image		/* the loader leaves the instruction cache alone */
	addi	4,3,table-_start
	bl	guard_entry
	nop
	li	3,0			/* a debug PS3HEN calls a non-zero result */
	ld	2,40(1)
	addi	1,1,128
	ld	0,16(1)
	mtlr	0
	blr

	.globl flush_image
flush_image:	/* r3 = image; changes r5, r6, ctr only */
	li	5,GUARD_SIZE/128
	mtctr	5
	mr	6,3
3:	dcbst	0,6
	sync
	icbi	0,6
	addi	6,6,128
	bdnz	3b
	sync
	isync
	blr

	.globl thread_stub
thread_stub:	/* kernel thread, r3 = base of our own copy */
	addi	4,3,table-_start
	b	guard_thread

	.balign 8
table:	/* struct guard_table: offsets from _start, then function fingerprints */
	.long thread_stub-_start, path-_start, s_ok-_start, s_try-_start, s_no-_start, 0
	/* address, hash of the first 16 instructions (h = h * 31 + word) */
	.long GUARD_FN_ALLOC,  0x08B33133
	.long GUARD_FN_OPEN,   0x7DB7A71C
	.long GUARD_FN_CLOSE,  0x6AEA1DFF
	.long GUARD_FN_READ,   0xCC61C764
	.long GUARD_FN_WRITE,  0x95FDEB2E
	.long GUARD_FN_FSYNC,  0xA871D3FD
	.long GUARD_FN_THREAD, 0xD5887A06
	.long GUARD_FN_EXIT,   0x6143A35E
	.long GUARD_FN_DELAY,  0xE5F14275
	.long 0, 0
path:	.asciz "/dev_hdd0/tmp/ds5k_guard.txt"
s_ok:	.asciz "0 ok: the last start went well\n"
s_try:	.asciz "1 starting. If this text stays, the last start froze or was cut short and the DualSense payload is switched off. Delete this file to switch it on again.\n"
s_no:	.asciz "2 not loaded: another kernel, or it was loaded already\n"
	.balign 8
