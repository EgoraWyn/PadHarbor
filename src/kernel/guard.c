/*
 * Safety switch around ds5k_hen.bin for automatic starts (boot_plugins_kernel.txt).
 *
 * The entry only makes a copy of the image and starts a kernel thread. The thread
 * reads the marker file, writes "1" to disk, runs the payload, and writes "0" after
 * three minutes. A freeze in between leaves the "1", and the next start loads nothing
 * until the file is deleted. Anything unexpected also means: load nothing.
 */
#include "kcommon.h"
#include "guard.h"

#define ENOENT_LV2 ((s32)0x80010006)

struct guard_table {
	u32 thread, path, s_ok, s_try, s_no, pad;
	u32 fn[][2];
};

extern void flush_image(void);

/* call a kernel function by its code address */
static __attribute__((noinline)) long k(u32 fn, u64 a, u64 b, u64 c, u64 d, u64 e, u64 f)
{
	volatile u64 opd[3];

	opd[0] = DS5K_K(fn);
	opd[1] = DS5K_TOC;
	opd[2] = 0;
	sync();
	return CALL6(opd, a, b, c, d, e, f);
}

static u64 current_thread(void)
{
#ifdef GUARD_TEST
	return 0x7EAD;                       /* SPRG0 needs supervisor state */
#else
	u64 p;
	__asm__ volatile("mfsprg %0,0" : "=r"(p));
	return U64(U64(p, 0xA0), 0x40);
#endif
}

static void delay(u64 us)
{
	k(GUARD_FN_DELAY, current_thread(), us, 0, 1, 0, 0);
}

static __attribute__((noinline)) int same_kernel(const struct guard_table *t)
{
	const volatile u32 *p;
	u32 h;
	int i, j;

	for (i = 0; t->fn[i][0]; i++) {
		p = (const volatile u32 *)DS5K_K(t->fn[i][0]);
		for (h = 0, j = 0; j < 16; j++)
			h = h * 31 + p[j];
		if (h != t->fn[i][1])
			return 0;
	}
	return U64(DS5K_K(GUARD_FS_SLOT), 0) == DS5K_K(GUARD_FS_PP);
}

/* first character of the marker: 'n' no file, '?' anything unclear */
static __attribute__((noinline)) int marker_read(u64 path)
{
	volatile s32 fd = -1;
	volatile u64 n = 0;
	volatile u8 ch = 0;
	s32 r = (s32)k(GUARD_FN_OPEN, path, 0, (u64)&fd, 0, 0, 0);

	if (r == ENOENT_LV2)
		return 'n';
	if (r)
		return '?';
	r = (s32)k(GUARD_FN_READ, (u64)(s64)fd, (u64)&ch, 1, (u64)&n, 0, 0);
	k(GUARD_FN_CLOSE, (u64)(s64)fd, 0, 0, 0, 0, 0);
	return r || n != 1 ? '?' : ch;
}

/* 0 = the text is on the disk */
static __attribute__((noinline)) int marker_write(u64 path, u64 text)
{
	volatile s32 fd = -1;
	volatile u64 n = 0;
	u64 len = 0;
	int bad;

	while (B8(text, len))
		len++;
	if ((s32)k(GUARD_FN_OPEN, path, 01 | 0100 | 01000, (u64)&fd, 0666, 0, 0))
		return -1;
	bad = (s32)k(GUARD_FN_WRITE, (u64)(s64)fd, text, len, (u64)&n, 0, 0) || n != len;
	bad |= (s32)k(GUARD_FN_FSYNC, U64(DS5K_K(GUARD_FS_PP), 0), (u64)(s64)fd, 0, 0, 0, 0) != 0;
	bad |= (s32)k(GUARD_FN_CLOSE, (u64)(s64)fd, 0, 0, 0, 0, 0) != 0;
	return bad;
}

void guard_thread(u64 base, const struct guard_table *t)
{
	u64 path = base + t->path, img = base + GUARD_IMG_OFF;
	volatile u64 opd[3];
	int m;

	delay(GUARD_SETTLE_US);
	m = marker_read(path);
	if ((m == 'n' || m == '0' || m == '2') && !marker_write(path, base + t->s_try)) {
		delay(GUARD_FLUSH_US);
		opd[0] = img;
		opd[1] = DS5K_TOC;
		opd[2] = 0;
		sync();
		CALL3(opd, 0, 0, 0);
		if (S32(img, DS5K_HEN_STATUS)) {     /* it refused and changed nothing */
			marker_write(path, base + t->s_no);
		} else {
			delay(GUARD_OK_US);
			marker_write(path, base + t->s_ok);
		}
	}
	k(GUARD_FN_EXIT, 0, 0, 0, 0, 0, 0);
}

long guard_entry(u64 base, const struct guard_table *t)
{
	volatile u64 opd[3], thread = 0;
	u64 n;
	u32 i;

	if (!same_kernel(t))
		return -3;
	/* own memory: webMAN's Unload frees the buffer we were loaded to */
	n = (u64)k(GUARD_FN_ALLOC, GUARD_SIZE, 0x27, 0, 0, 0, 0);
	if (!n)
		return -4;
	for (i = 0; i < GUARD_SIZE; i += 8)
		U64(n, i) = U64(base, i);
	{
		register u64 r3 __asm__("r3") = n;
		__asm__ volatile("bl flush_image" : "+r"(r3) :: "r5", "r6", "ctr", "lr", "memory");
	}
	opd[0] = n + t->thread;
	opd[1] = DS5K_TOC;
	opd[2] = 0;
	sync();
	/* priority and stack as PS3HEN's own thread */
	return k(GUARD_FN_THREAD, (u64)&thread, (u64)opd, n, (u64)(s64)-0x1D8, 0x4000, 0);
}
