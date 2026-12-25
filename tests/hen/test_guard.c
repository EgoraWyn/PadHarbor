/*
 * Runs ds5k_auto.bin (PowerPC code) against the fake LV2 of test_payload.c plus a
 * fake file system and kernel thread. "Crash" stops everything at a kernel call and
 * starts over with a fresh kernel and only what is on the disk.
 */
#define main payload_main
#include "test_payload.c"
#undef main
#include <setjmp.h>
#include "../../src/kernel/guard.h"

enum { NONE = -1 };
static char disk[256], cache[256];            /* the marker: on disk, as seen */
static int disk_len = NONE, cache_len = NONE; /* NONE = no such file */
static int is_open, step, crash_at, n_sync, entered;
static int err_open_r, err_open_w, err_write, err_sync, err_close, err_read, no_thread;
static u64 th_fn, th_arg, waited, waited_on;
static jmp_buf power_off;
static const u32 fns[] = { GUARD_FN_ALLOC, GUARD_FN_OPEN, GUARD_FN_CLOSE, GUARD_FN_READ, GUARD_FN_WRITE,
	GUARD_FN_FSYNC, GUARD_FN_THREAD, GUARD_FN_EXIT, GUARD_FN_DELAY };

static int hooked(void) { return VT(DS5K_VT_REPORT) != DS5K_OPD_REPORT; }
static void tick(void) { if (++step == crash_at) longjmp(power_off, 1); }

static long g_alloc(u64 size, u64 pool)
{
	if (size == DS5K_HEN_ALLOC) {                /* the payload is running now */
		entered = 1;
		CHECK(disk_len > 0 && disk[0] == '1' && waited == GUARD_SETTLE_US + GUARD_FLUSH_US,
		      "payload runs before the marker is safe");
	}
	tick();
	alloc_also = GUARD_SIZE;
	munmap(PTR(DS5K_BASE + 0x2000000 + 0x4000 * (n_alloc + 1)), 0x3000);  /* earlier starts */
	return (long)f_alloc(size, pool);
}
static long g_open(const char *p, u64 fl, s32 *fd, u64 mode, u64 a, u64 b)
{
	tick();
	CHECK(!strcmp(p, "/dev_hdd0/tmp/ds5k_guard.txt") && !a && !b && !is_open, "open %s", p);
	if (fl == 0) {
		if (err_open_r) return (s32)0x8001002B;
		if (cache_len == NONE) return (s32)0x80010006;
	} else {
		CHECK(fl == 0x241 && mode == 0666, "open flags %lx", (long)fl);
		if (err_open_w) return (s32)0x8001002B;
		cache_len = 0;
	}
	is_open = 1;
	*fd = 5;
	return 0;
}
static long g_close(u64 fd)
{
	tick();
	CHECK(fd == 5 && is_open, "close");
	is_open = 0;
	return err_close ? (s32)0x8001002B : 0;
}
static long g_read(u64 fd, char *b, u64 n, u64 *done)
{
	tick();
	CHECK(fd == 5 && is_open && n == 1, "read");
	if (err_read) return (s32)0x8001002B;
	*done = cache_len > 0;
	if (cache_len > 0) *b = cache[0];
	return 0;
}
static long g_write(u64 fd, const char *b, u64 n, u64 *done)
{
	tick();
	CHECK(fd == 5 && is_open && n > 2 && n < 250 && b[n - 1] == '\n', "write %ld", (long)n);
	if (err_write) n = 1;
	memcpy(cache, b, n); cache_len = (int)n;
	*done = n;
	return 0;
}
static long g_sync(u64 fs, u64 fd, u64 z)
{
	tick();
	CHECK(fs == 0xF5 && fd == 5 && is_open && !z, "fsync");
	if (err_sync) return (s32)0x8001002B;
	memcpy(disk, cache, sizeof disk); disk_len = cache_len; n_sync++;
	return 0;
}
static long g_thread(u64 *t, u64 *opd, u64 arg, long prio, u64 stack, u64 flags)
{
	tick();
	if (no_thread) return (s32)0x80010004;
	CHECK(opd[1] == DS5K_TOC && prio == -0x1D8 && stack == 0x4000 && !flags, "thread");
	*t = 1; th_fn = opd[0]; th_arg = arg;
	return 0;
}
static jmp_buf th_end;
static long g_exit(u64 v) { tick(); (void)v; longjmp(th_end, 1); }
static long g_delay(u64 t, u64 us, u64 a, u64 b)
{
	tick();
	CHECK(t == 0x7EAD && !a && b == 1 && !is_open, "delay");
	waited += us;
	if (hooked()) waited_on += us;
	return 0;
}

static u8 image[GUARD_SIZE];
static int bad_fn = NONE, bad_slot, bad_kernel;

/* one start of the console with the payload in the boot list; 1 = it crashed */
static int start(int crash)
{
	void *f[] = { g_alloc, g_open, g_close, g_read, g_write, g_sync, g_thread, g_exit, g_delay };
	u64 opd[3] __attribute__((aligned(16)));
	u8 *m;
	u32 *t;
	int i, j;

	fake_kernel();
	for (i = 0; i < 9; i++)
		place(DS5K_K(0x700100 + 32 * i), DS5K_K(fns[i]), f[i]);
	W64(DS5K_K(GUARD_FS_SLOT)) = DS5K_K(GUARD_FS_PP);
	W64(DS5K_K(GUARD_FS_PP)) = 0xF5;
	if (bad_kernel) W64(DS5K_BTMGR_PP) += 4;
	n_alloc = is_open = step = n_sync = entered = 0; crash_at = crash; waited = waited_on = 0; th_fn = 0;
	memcpy(cache, disk, sizeof cache); cache_len = disk_len;

	m = mmap(PTR(DS5K_BASE + 0x1000000), GUARD_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC,
	         MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
	memcpy(m, image, GUARD_SIZE);
	/* fingerprints of the fake functions instead of Sony's */
	for (t = (u32 *)m; t[0] != GUARD_FN_ALLOC || t[2] != GUARD_FN_OPEN; t++)
		if ((u8 *)t > m + 0x1000) { CHECK(0, "no table"); return 0; }
	for (i = 0; i < 9; i++) {
		u32 h = 0;
		for (j = 0; j < 16; j++) h = h * 31 + W32(DS5K_K(fns[i]) + 4 * j);
		CHECK(t[2 * i] == fns[i], "table entry %d", i);
		t[2 * i + 1] = h;
	}
	CHECK(t[18] == 0, "table end");
	if (bad_fn >= 0) W32(DS5K_K(fns[bad_fn]) + 40) ^= 0x10;
	if (bad_slot) W64(DS5K_K(GUARD_FS_SLOT)) += 8;
	mprotect(PTR(DS5K_BASE), HASHED & ~0xFFFUL, PROT_READ | PROT_EXEC);
	if (setjmp(power_off)) return 1;
	opd[0] = ADDR(m); opd[1] = DS5K_TOC; opd[2] = 0;
	__asm__ volatile("sync");
	CHECK(((long (*)(void))(void *)opd)() == 0, "HEN must get 0");
	CHECK(!hooked() && !waited, "the entry itself must not wait or hook");
	munmap(m, GUARD_SIZE);                       /* webMAN "Unload" */
	if (th_fn && !setjmp(th_end)) {
		opd[0] = th_fn;
		((void (*)(u64))(void *)opd)(th_arg);
		CHECK(0, "thread returned instead of exiting");
	}
	CHECK(!is_open, "file left open");
	return 0;
}

static void set_disk(const char *s)
{
	memset(disk, 0, sizeof disk);
	disk_len = s ? (int)strlen(s) : NONE;
	if (s) strcpy(disk, s);
}

int main(int argc, char **argv)
{
	static const char *old[] = { 0, "0 ok\n", "2 not loaded\n" };
	static const char *stay[] = { "1 starting", "", "x", "\n", " 0" };
	int *errs[] = { &err_open_r, &err_open_w, &err_write, &err_sync, &err_close, &err_read };
	struct sigaction sa;
	FILE *f;
	int i, k, v, o, total[3], points = 0, blocked = 0;

	setvbuf(stdout, 0, _IONBF, 0);
	memset(&sa, 0, sizeof sa);
	sa.sa_sigaction = segv; sa.sa_flags = SA_SIGINFO;
	sigaction(SIGSEGV, &sa, 0);
	if (argc < 2 || !(f = fopen(argv[1], "rb")) || fread(image, 1, GUARD_SIZE, f) != GUARD_SIZE || fgetc(f) != EOF)
		return 2;
	pristine = malloc(KSIZE);
	if (mmap(PTR(DS5K_BASE), KSIZE, PROT_READ | PROT_WRITE | PROT_EXEC,
	         MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED)
		return 2;

	for (o = 0; o < 3; o++) {                    /* good starts */
		set_disk(old[o]);
		for (i = 0; i < 3; i++) {
			start(0);
			CHECK(hooked() && disk[0] == '0', "start %d after '%s'", i, old[o] ? old[o] : "no file");
			CHECK(n_sync == 2, "%d writes", n_sync);
			CHECK(waited_on == GUARD_OK_US && waited == GUARD_OK_US + GUARD_SETTLE_US + GUARD_FLUSH_US, "waits");
			if (!i) total[o] = step;
		}
		points += total[o];
	}

	/* a crash at every kernel call; v: was the last write still in the cache? */
	for (o = 0; o < 3; o++)
		for (k = 1; k <= total[o]; k++)
			for (v = 0; v < 2; v++) {
				int ran, done;
				set_disk(old[o]);
				CHECK(start(k) == 1, "no crash at %d", k);
				ran = entered || hooked();
				done = waited_on >= GUARD_OK_US;
				if (v) { memcpy(disk, cache, sizeof disk); disk_len = cache_len; }
				if (ran && !done) {
					char before = disk[0];
					CHECK(before == '1', "payload ran without a marker on disk (step %d)", k);
					for (i = 0; i < 3; i++) {
						start(0);
						CHECK(!hooked() && n_alloc == 1 && disk[0] == '1', "loaded again after a crash at step %d", k);
					}
					blocked++;
					set_disk(0);                 /* the user deletes the file */
					start(0);
					CHECK(hooked() && disk[0] == '0', "reset does not work");
				} else {
					start(0);                    /* must at least not break */
				}
			}
	CHECK(blocked > 0, "no crash case reached the payload");

	for (i = 0; i < 5; i++) {                    /* tripped, or not readable as fine */
		set_disk(stay[i]);
		start(0);
		CHECK(!hooked() && disk_len == (int)strlen(stay[i]) && !strcmp(disk, stay[i]), "loaded with marker '%s'", stay[i]);
	}
	for (i = 0; i < 6; i++) {                    /* disk trouble */
		set_disk("0 ok\n");
		*errs[i] = 1;
		start(0);
		CHECK(!hooked(), "loaded in spite of file error %d", i);
		*errs[i] = 0;
	}
	for (i = 0; i < 10; i++) {                   /* another kernel: no call at all */
		set_disk(0);
		bad_fn = i < 9 ? i : NONE; bad_slot = i == 9;
		start(0);
		CHECK(!hooked() && !step && disk_len == NONE, "other kernel %d: %d calls", i, step);
		bad_fn = NONE; bad_slot = 0;
	}
	set_disk(0); alloc_fail = 1; start(0); alloc_fail = 0;
	CHECK(!hooked() && !th_fn && disk_len == NONE, "out of memory");
	set_disk(0); no_thread = 1; start(0); no_thread = 0;
	CHECK(!hooked() && disk_len == NONE, "no thread");
	set_disk(0); bad_kernel = 1; start(0); bad_kernel = 0;
	CHECK(!hooked() && disk[0] == '2', "payload refused: '%.20s'", disk);
	start(0);
	CHECK(hooked() && disk[0] == '0', "start after a refusal");
	printf("guard: %d crashes simulated, %d of them with the payload running\n", 2 * points, blocked);
	printf("%d checks, %d failed\n", checks, fails);
	return fails != 0;
}
