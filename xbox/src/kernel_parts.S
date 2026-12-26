/* The kernel parts, built from src/kernel (hen/dev/build.sh).  Copied by the kernel
   as they are; the alignment is only for speed. */
	.section .rodata
	.balign	16
	.globl	part_dualsense, part_dualsense_end, part_xbox, part_xbox_end
part_dualsense:
	.incbin	"ds5k_hen.bin"
part_dualsense_end:
	.balign	16
part_xbox:
	.incbin	"xk.bin"
part_xbox_end:
