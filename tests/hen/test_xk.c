/*
 * Runs xk.bin (PowerPC code) against a fake kernel. With a memory dump of LV2
 * (4.93 CEX) as second argument, the two replaced functions are Sony's own code
 * and the fingerprints in the payload are checked as well.
 */
#define main payload_main
#include "test_payload.c"
#undef main
#include "../../src/kernel/xk.h"

static int orig_info, orig_ioctl, orig_ret;
static u64 io_args[5];

static long x_info(u8 *pad, u8 *b)
{
	orig_info++;
	if (orig_ret) return orig_ret;
	memset(b, 0, 26);
	b[0] = 1; b[1] = pad[108];
	return 0;
}
static long x_ioctl(u64 pad, u64 cmd, u64 buf, u64 len, u64 flag)
{
	orig_ioctl++;
	io_args[0] = pad; io_args[1] = cmd; io_args[2] = buf; io_args[3] = len; io_args[4] = flag;
	return (s32)0x80010037;
}

static const u8 *dump;
static const u32 xfn[] = { XK_FN_INFO, XK_FN_IOCTL, XK_FN_ALLOC };

static void xkernel(void)
{
	fake_kernel();
	alloc_also = XK_SIZE;
	n_alloc = 0;
	munmap(PTR(DS5K_BASE + 0x2004000), 0x3000);
	place(DS5K_K(XK_OPD_INFO), DS5K_K(XK_FN_INFO), x_info);
	place(DS5K_K(XK_OPD_IOCTL), DS5K_K(XK_FN_IOCTL), x_ioctl);
	if (dump) {
		memcpy(PTR(DS5K_K(XK_FN_INFO)), dump + XK_FN_INFO, 0x90);
		memcpy(PTR(DS5K_K(XK_FN_IOCTL)), dump + XK_FN_IOCTL, XK_FN_INFO - XK_FN_IOCTL);
		__builtin___clear_cache(PTR(DS5K_K(XK_FN_IOCTL)), PTR(DS5K_K(XK_FN_INFO + 0x90)));
	}
	W64(DS5K_K(XK_VT_INFO)) = DS5K_K(XK_OPD_INFO);
	W64(DS5K_K(XK_VT_IOCTL)) = DS5K_K(XK_OPD_IOCTL);
	memcpy(pristine, PTR(DS5K_BASE), KSIZE);
}

/* the image as webMAN loads it, with fingerprints of the fake functions */
static u8 *xload(const char *path, long *ret)
{
	u8 *m = mmap(PTR(DS5K_BASE + 0x1000000), 0x1000, PROT_READ | PROT_WRITE | PROT_EXEC,
	             MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0);
	FILE *f = fopen(path, "rb");
	u64 opd[3] __attribute__((aligned(16)));
	u32 *t, h;
	int i, j;

	CHECK(f && fread(m, 1, XK_SIZE, f) == XK_SIZE && fgetc(f) == EOF, "size of xk.bin");
	if (f) fclose(f);
	for (t = (u32 *)m; t[0] != XK_FN_INFO || t[2] != XK_FN_IOCTL; t++)
		if ((u8 *)t > m + XK_CTX_OFF) { CHECK(0, "no table"); exit(1); }
	for (i = 0; i < 3; i++) {
		CHECK(t[2 * i] == xfn[i], "table entry %d", i);
		if (dump) {
			const u32 *k = (const u32 *)(dump + xfn[i]);
			for (h = 0, j = 0; j < 16; j++) h = h * 31 + k[j];
			CHECK(h == t[2 * i + 1], "fingerprint %d does not match the dump", i);
		}
		for (h = 0, j = 0; j < 16; j++) h = h * 31 + ((u32 *)PTR(DS5K_K(xfn[i])))[j];
		t[2 * i + 1] = h;
	}
	CHECK(t[6] == 0, "table end");
	opd[0] = ADDR(m); opd[1] = DS5K_TOC; opd[2] = 0;
	__asm__ volatile("sync");
	*ret = ((long (*)(void))(void *)opd)();
	return m;
}

#define SLOT(o) (*(u64 *)PTR(W64(DS5K_K(o))))
static long call_info(void *pad, void *b)
{
	return ((long (*)(void *, void *))PTR(W64(DS5K_K(XK_VT_INFO))))(pad, b);
}
static long call_ioctl(void *pad, u64 cmd, void *b, u64 len, u64 flag)
{
	return ((long (*)(void *, u64, void *, u64, u64))PTR(W64(DS5K_K(XK_VT_IOCTL))))(pad, cmd, b, len, flag);
}

int main(int argc, char **argv)
{
	static u64 pad[46], other[46];
	static u8 b[64], lddm[512];
	struct xk_ctx *c;
	struct sigaction sa;
	long ret;
	u8 *m;
	int i, n;

	setvbuf(stdout, 0, _IONBF, 0);
	memset(&sa, 0, sizeof sa);
	sa.sa_sigaction = segv; sa.sa_flags = SA_SIGINFO;
	sigaction(SIGSEGV, &sa, 0); sigaction(SIGILL, &sa, 0); sigaction(SIGBUS, &sa, 0);
	if (mmap(PTR(DS5K_BASE), KSIZE, PROT_READ | PROT_WRITE | PROT_EXEC,
	         MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED) return 2;
	pristine = malloc(KSIZE);
	if (argc > 2) {
		u8 *d = malloc(0x380000);
		FILE *f = fopen(argv[2], "rb");
		if (!f || fread(d, 1, 0x380000, f) != 0x380000) { printf("cannot read the dump\n"); return 2; }
		fclose(f);
		dump = d;
	}

	/* a kernel that differs: nothing may be written */
	{
		u64 bad[] = { DS5K_K(XK_VT_INFO), DS5K_K(XK_VT_IOCTL), DS5K_K(XK_OPD_INFO), DS5K_K(XK_OPD_IOCTL) };
		for (i = 0; i < 4; i++) {
			xkernel();
			W64(bad[i]) += 8;
			memcpy(pristine, PTR(DS5K_BASE), KSIZE);
			xload(argv[1], &ret);
			CHECK(ret == 0 && !n_alloc && !memcmp(pristine, PTR(DS5K_BASE), KSIZE), "bad word %d accepted", i);
		}
		for (i = 0; i < 3; i++) {            /* other code than expected */
			u32 *t;
			u64 opd[3] = { DS5K_BASE + 0x1000000, DS5K_TOC, 0 };
			xkernel();
			m = xload(argv[1], &ret);    /* hooks; undo, then spoil a fingerprint */
			memcpy(PTR(DS5K_BASE), pristine, KSIZE);
			for (t = (u32 *)m; t[0] != XK_FN_INFO || t[2] != XK_FN_IOCTL; t++) ;
			t[2 * i + 1] ^= 1;
			n_alloc = 0;
			__asm__ volatile("sync");
			ret = ((long (*)(void))(void *)opd)();
			CHECK(ret == 0 && !n_alloc && !memcmp(pristine, PTR(DS5K_BASE), KSIZE), "fingerprint %d ignored", i);
		}
	}
	xkernel();
	alloc_fail = 1;
	xload(argv[1], &ret);
	CHECK(ret == 0 && !memcmp(pristine, PTR(DS5K_BASE), KSIZE), "out of memory");
	alloc_fail = 0;

	/* the real load, with the area HEN restores write-protected */
	xkernel();
	mprotect(PTR(DS5K_BASE), HASHED & ~0xFFFUL, PROT_READ | PROT_EXEC);
	m = xload(argv[1], &ret);
	CHECK(ret == 0 && n_alloc == 1, "load");
	munmap(m, 0x1000);                           /* webMAN "Unload" */
	for (n = i = 0; i < KSIZE; i += 8)
		n += W64(DS5K_BASE + i) != *(u64 *)(pristine + i);
	CHECK(n == 2, "%d kernel words changed instead of 2", n);
	c = PTR(W64(DS5K_K(XK_VT_IOCTL)));
	CHECK(c->magic == XK_MAGIC && ADDR(&c->magic) - ADDR(c) == 0x30, "context");
	CHECK(ADDR(&c->rumble_seq) - ADDR(c) == 0x38 && ADDR(c->motor) - ADDR(c) == 0x40, "layout");
	CHECK(SLOT(XK_VT_INFO) > DS5K_BASE + 0x2000000, "hook in our own memory");
	{
		u64 v = W64(DS5K_K(XK_VT_IOCTL));
		m = xload(argv[1], &ret);
		CHECK(ret == 0 && n_alloc == 1 && W64(DS5K_K(XK_VT_IOCTL)) == v, "hooked twice");
		munmap(m, 0x1000);
	}

	/* announcement: virtual pad -> DualShock 3 */
	pad[0] = DS5K_K(XK_VT); pad[13] = XK_VIRTUAL; pad[16] = ADDR(lddm);
	memset(b, 0xEE, sizeof b);
	CHECK(call_info(pad, b) == 0, "info");
	CHECK(b[0] == 1 && b[1] == 2, "type %d", b[1]);
	CHECK(b[10] == 0x05 && b[11] == 0x4C && b[12] == 0x02 && b[13] == 0x68, "vendor and product");
	CHECK(pad[13] == XK_DS3 && c->n_info == 1 && c->n_changed == 1, "pad object");
	for (i = 26; i < 64; i++) CHECK(b[i] == 0xEE, "wrote behind the event, byte %d", i);
	for (i = 0; i < 46; i++) CHECK(i == 0 || i == 13 || i == 16 || !pad[i], "pad object word %d", i);
	memset(b, 0xEE, sizeof b);                   /* already changed: same answer */
	CHECK(call_info(pad, b) == 0 && b[1] == 2 && b[11] == 0x4C && c->n_changed == 2, "second time");

	/* not our pad: unknown identity or another class stay as they are */
	memcpy(other, pad, sizeof pad);
	other[13] = 0x1234567805000000ULL;
	CHECK(call_info(other, b) == 0 && b[1] == 5 && !b[10] && !b[13] && other[13] == 0x1234567805000000ULL, "other identity");
	other[0] += 8; other[13] = XK_VIRTUAL;
	CHECK(call_info(other, b) == 0 && b[1] == 5 && !b[11] && other[13] == XK_VIRTUAL, "other class");
	CHECK(c->n_changed == 2 && c->n_info == 4, "counters");
	if (!dump) {
		orig_ret = -5;
		memset(b, 0xEE, sizeof b);
		CHECK(call_info(pad, b) == -5 && b[10] == 0xEE, "an error must pass through untouched");
		orig_ret = 0;
	}

	/* rumble */
	{
		u8 r[8] = { 1, 200, 3, 4, 5, 6, 7, 8 };
		n = orig_ioctl;
		CHECK(call_ioctl(pad, 0xB, r, 8, 0) == 0 && orig_ioctl == n, "rumble request");
		CHECK(!memcmp((void *)c->motor, r, 8) && c->rumble_seq == 1 && c->rumble_len == 8, "motor values");
		r[0] = 0; r[1] = 9;
		CHECK(call_ioctl(pad, 0xB, r, 2, 0) == 0 && c->motor[1] == 9 && !c->motor[2] && c->rumble_seq == 2, "short request");
		CHECK(call_ioctl(pad, 0xB, 0, 8, 0) == (s32)0x80010037 && c->rumble_seq == 2, "no buffer");
		CHECK(call_ioctl(pad, 0xB, r, 1, 0) == (s32)0x80010037 && c->rumble_seq == 2, "too short");
	}
	/* battery: the original refuses until the plugin has given a level */
	{
		u8 r[2] = { 0xEE, 0xEE };
		CHECK(ADDR(c->battery) - ADDR(c) == 0x58, "layout");
		CHECK(call_ioctl(pad, 4, r, 1, 0) == (s32)0x80010037 && r[0] == 0xEE, "unknown level");
		W64(ADDR(c->battery)) = 0x0103000000000000ULL;       /* as the plugin pokes it */
		CHECK(call_ioctl(pad, 4, r, 1, 0) == 0 && r[0] == 3 && r[1] == 0xEE, "level");
		CHECK(call_ioctl(pad, 4, 0, 1, 0) == (s32)0x80010037, "battery, no buffer");
		r[0] = 0xEE;
		call_ioctl(pad, 4, r, 2, 0);
		CHECK(r[1] == 0xEE, "battery, other length");
		W64(ADDR(c->battery)) = 0;
		CHECK(call_ioctl(pad, 4, r, 1, 0) == (s32)0x80010037, "gone again");
	}
	/* everything else goes to the original with all arguments */
	n = (int)c->n_ioctl;
	memset(b, 0xEE, sizeof b);
	ret = call_ioctl(pad, 2, b, 0x15, 1);
	CHECK((int)c->n_ioctl == n + 1 && c->last_cmd == 2, "passed on");
	if (dump)
		CHECK(ret == 0 && b[0] == 0x05 && b[1] == 0x4C && b[2] == 2 && b[3] == 0x68 && b[4] == 2, "device info");
	else
		CHECK(io_args[0] == ADDR(pad) && io_args[1] == 2 && io_args[2] == ADDR(b) && io_args[3] == 0x15 && io_args[4] == 1, "arguments");
	CHECK(call_ioctl(pad, 77, b, 4, 0) == (s32)0x80010037, "unknown command");

	printf("%d checks%s, %d failed\n", checks, dump ? " with Sony's functions" : "", fails);
	return fails != 0;
}
