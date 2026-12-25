#include "xk.h"
/* Entry and hook stubs of xk.bin (position independent, no TOC), see start.S. */
	.section .text.start,"ax"
	.globl _start
_start:
	mflr	0
	std	0,16(1)
	stdu	1,-128(1)
	std	2,40(1)
	bl	1f
1:	mflr	3
	addi	3,3,_start-1b
	bl	flush_image
	addi	4,3,table-_start
	bl	xk_entry
	nop
	li	3,0			/* a debug PS3HEN calls a non-zero result */
	ld	2,40(1)
	addi	1,1,128
	ld	0,16(1)
	mtlr	0
	blr

	.globl flush_image
flush_image:	/* r3 = image; changes r5, r6, ctr only */
	li	5,XK_SIZE/128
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

.macro STUB name, reg, target
\name:
	mflr	0
	bl	2f
2:	mflr	\reg
	mtlr	0
	addi	\reg,\reg,_start-2b
	b	\target
.endm
	STUB info_stub, 5, xk_info		/* info(pad, buf, base) */
	STUB ioctl_stub, 8, xk_ioctl		/* ioctl(pad, cmd, buf, len, flag, base) */

	.balign 8
table:	/* stub offsets, then address and hash of the first 16 instructions */
	.long info_stub-_start, ioctl_stub-_start
	.long XK_FN_INFO,  0xA1B2BF97
	.long XK_FN_IOCTL, 0x7A0F413D
	.long XK_FN_ALLOC, 0x08B33133
	.long 0, 0
