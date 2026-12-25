/* ds5k_auto.bin: starts the HEN payload with PS3HEN, once per boot, and stays off
 * after a start that did not finish. Layout: this code, then ds5k_hen.bin. */
#ifndef GUARD_H
#define GUARD_H
#define GUARD_IMG_OFF   0x1000            /* ds5k_hen.bin */
#define GUARD_SIZE      0x3000

/* 4.93 CEX; fingerprints of these are in guard.S, checked before any use */
#define GUARD_FN_ALLOC  0x64824
#define GUARD_FN_OPEN   0x297900          /* (path, flags, *fd, mode, 0, 0) */
#define GUARD_FN_CLOSE  0x297768          /* (fd) */
#define GUARD_FN_READ   0x2978A4          /* (fd, buf, n, *done) */
#define GUARD_FN_WRITE  0x297810          /* (fd, buf, n, *done) */
#define GUARD_FN_FSYNC  0x199B00          /* (fs, fd, 0): what syscall 820 calls */
#define GUARD_FN_THREAD 0x13EC8           /* (*thread, opd, arg, prio, stack, flags) */
#define GUARD_FN_EXIT   0x13F80           /* (value) */
#define GUARD_FN_DELAY  0x287A4           /* (current thread, us, 0, 1) */
#define GUARD_FS_SLOT   0x301598          /* -> the variable below */
#define GUARD_FS_PP     0x479F98          /* -> file system object */

#define GUARD_SETTLE_US 5000000           /* let HEN and webMAN finish */
#define GUARD_FLUSH_US  2000000           /* marker written -> payload */
#define GUARD_OK_US     180000000         /* no freeze for so long: fine */
#endif
