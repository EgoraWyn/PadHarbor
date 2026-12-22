#include "ds5k.h"
/* Entry and hook stubs of the ds5k payload (position independent, no TOC).
 * Each stub finds the payload base and passes it as the first free argument
 * register, then tail-calls the C hook. */
	.section .text.start,"ax"
	.globl _start
_start:
	mflr	0
	std	0,16(1)
	stdu	1,-128(1)
	std	2,40(1)
	bl	1f
1:	mflr	3
	addi	3,3,_start-1b		/* r3 = base, r4 = address of the stub table */
	/* The loader copies the image without touching the instruction cache:
	 * write it back and drop stale lines before running any more of it. */
	bl	flush_image
	addi	4,3,stub_table-_start
	bl	payload_entry
	nop
#ifdef DS5K_HEN
	li	3,0			/* a debug PS3HEN calls a non-zero result */
#endif
	ld	2,40(1)
	addi	1,1,128
	ld	0,16(1)
	mtlr	0
	blr

	.globl flush_image
flush_image:	/* r3 = 8 KB image; changes r5, r6, ctr only */
	li	5,DS5K_BIN_SIZE/128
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

	STUB report_stub, 7, ds5k_report	/* report(dev, buf, len, flag, base) */
	STUB read_stub, 6, ds5k_read		/* read(dev, buf, size, base) */
	STUB ioctl_stub, 8, ds5k_ioctl		/* ioctl(dev, cmd, a, b, c, base) */
	STUB read40_stub, 7, ds5k_read40	/* read40(dev, buf, size, flag, base) */

#ifdef DS5K_HEN
	STUB rdq_stub, 7, ds5k_rdq		/* queue read(be, buf, len, cb, base) */
rxcb_stub:
	b	ds5k_rxcb			/* callback(be, len, status, arg) */
#endif

	.balign 8
stub_table:	/* offsets from _start, read by payload_entry */
	.quad report_stub-_start, read_stub-_start, ioctl_stub-_start, read40_stub-_start
#ifdef DS5K_HEN
	.quad rdq_stub-_start, rxcb_stub-_start
	/* OPD, code: every kernel function used, checked before hooking */
	.long 0x319A50,0xDA7BC,  0x319F18,0xDF19C,  0x319F00,0xDEEB0,  0x319E88,0xDDDD8
	.long 0x318538,0xD08EC,  0x31D290,0xFAB98,  0x31D170,0xFA52C,  0x31F840,0x1113EC
	.long 0x31F198,0x10D3C4, 0x31F180,0x10D38C, 0x31F0C0,0x10CAF0, 0x31F810,0x110EE0
	.long 0x320170,0x118158, 0,0
#endif
