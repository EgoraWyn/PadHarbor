/*
 * Runs a real payload image (PowerPC code) against a fake LV2 under qemu-ppc64.
 * The payload is built with DS5K_BASE = TEST_BASE; everything else is the code
 * that goes on the console. It is entered the way PS3HEN's
 * inst_and_run_kernel_dynamic does it: copied to a buffer, called through an
 * OPD that carries the kernel TOC.
 *
 *   test_payload hen     <ds5k_hen.bin>        all checks
 *   test_payload control <ds5k.bin> [ds5p.bin] lists writes below the limit
 *
 * What this cannot show: that the 4.93 kernel really has these functions at
 * these addresses (hen/hen_check.py does that on a dump), timing, and how the
 * real driver behaves.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <unistd.h>
#include <signal.h>
#include <sys/mman.h>
#define sync kernel_sync   /* unistd.h has its own */
#include "../../src/kernel/kcommon.h"

#define KSIZE   0x800000
#define HASHED  ((size_t)(DS5K_HASHED_END - DS5K_BASE))
#define PTR(a)  ((void *)(unsigned long)(a))
#define W32(a)  (*(volatile u32 *)(unsigned long)(a))
#define W64(a)  (*(volatile u64 *)(unsigned long)(a))
#define ADDR(p) ((u64)(unsigned long)(p))
#define OFF_REPORT_LEN 64

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %d: ", __LINE__); \
	printf(__VA_ARGS__); printf("\n"); } } while (0)

static u8 *pristine;
static u8 dev[8][0x400] __attribute__((aligned(16)));
static u32 state[8][0x20];
static u64 devarr[16], hgm[32], padmgr[32];

/* ---- fake kernel functions ---- */
static long hid_cb();
static int n_report, n_hid, n_l2cap, n_ioctl4, n_btlink;
static u8 last_out[80];
static u64 last_out_len;
static long hid_ret;

static long f_report(u64 d, u8 *b, u64 len, u64 flag)
{
	u8 btn = b && len >= 64 ? b[10] : b && len >= 10 ? b[7] : 0;
	(void)flag;
	n_report++;
	if (W64(d + DEV_STATE))
		W32(W64(d + DEV_STATE)) = (btn & 1) ? 0x1000 : 0;
	return 7;
}
static long f_read(u64 d, u8 *b, u64 size, u64 flag)
{
	(void)d; (void)flag;
	memset(b, 0, size);
	*(u16 *)(b + 4) = 0x20;               /* right */
	*(u16 *)(b + 6) = 0x40;               /* cross */
	return (long)size;
}
static long f_ioctl(u64 d, u64 cmd, u64 a, u64 b, u64 c)
{
	(void)d; (void)a; (void)b; (void)c;
	if ((u8)cmd == 4) n_ioctl4++;
	return 0;
}
static long f_hid(u64 id, u8 *b, u64 len, u64 cb, u64 arg)
{
	(void)id; (void)cb; (void)arg;
	n_hid++;
	last_out_len = len;
	memcpy(last_out, b, len < 80 ? len : 80);
	return hid_ret;
}
/* ---- Bluetooth: receive path of the 4.93 kernel (FUN_FA6A8, FAB98, F34DC,
 * 1113EC, 110EE0, 10F2BC, 118158) and a DualSense at the other end ---- */
#define NBT 7
#define FCAP 134
struct bt {
	u8 be[0x70] __attribute__((aligned(16)));     /* backend */
	u8 conn[0x1500] __attribute__((aligned(16)));
	u8 fifo[FCAP + 8], hbuf[0x3A + 16];
	u64 link[4], linkobj[4], tr[0x20], tr40[0x10], ent[2], hcb[3];
	u64 dev;
	int stopped, pend, extended, dead_tx, tx_full, got_len, reads, bad_crc;
	u8 last_small, last_large, leds;
	u8 rep[64];                                   /* what the HID layer got */
};
static struct bt bt[NBT];
static u64 btmgr[16], hidlist[8], hident[16], entptr[2];
static int lock, lock_err, n_lock, writer_race;

static u32 *fifo(struct bt *b) { return (u32 *)(b->conn + DS5K_CONN_RXFIFO); }
static struct bt *bt_of_be(u64 be) { return (struct bt *)PTR(be - offsetof(struct bt, be)); }

static long f_lock(u64 t) { (void)t; if (lock) lock_err++; lock++; n_lock++; return 0; }
static long f_unlock(u64 r) { if (lock != 1) lock_err++; lock--; return (long)r; }
static u64 f_conn(u64 how, u64 mac)
{
	int i;

	if (!lock || how != 5) lock_err++;
	for (i = 0; i < NBT; i++)
		if (W64(ADDR(bt[i].conn) + 16) == mac && mac)
			return ADDR(bt[i].conn);
	return 0;
}
static void fget(u32 *f, u8 *d, u32 n)
{
	u8 *b = PTR(W64(ADDR(f) + 0x20));

	while (n--) {
		*d++ = b[f[1]];
		f[1] = f[1] + 1 >= f[3] ? 0 : f[1] + 1;
		f[2]--;
	}
}
static long f_back(u32 *f, u64 n)
{
	if (!lock) lock_err++;
	f[1] -= (u32)n;
	f[2] += (u32)n;
	if ((s32)f[1] < 0)
		f[1] += f[3];
	return 0;
}
static long f_rxtx(u64 conn, u64 dir, u8 *buf, u64 len, u64 user)
{
	u32 *f = PTR(conn + DS5K_CONN_RXFIFO);
	u16 n;

	if (!lock || dir != 1 || user) lock_err++;
	if (f[2] < 2)
		return 0;
	fget(f, (u8 *)&n, 2);
	if (f[2] < n) { f_back(f, 2); return 0; }
	if (len < n) return (long)(s32)0x80010028;    /* the length is gone, the data not */
	fget(f, buf, n);
	return n;
}
static void fput(u32 *f, const u8 *s, u32 n)
{
	u8 *b = PTR(W64(ADDR(f) + 0x20));

	while (n--) {
		b[f[0]] = *s++;
		f[0] = f[0] + 1 >= f[3] ? 0 : f[0] + 1;
		f[2]++;
	}
}
static void bt_write(struct bt *b, const u8 *p, u16 n)  /* FUN_10F2BC */
{
	u32 *f = fifo(b);

	if (f[3] - f[2] < n + 2u)
		f[0] = f[1] = f[2] = 0;
	fput(f, (u8 *)&n, 2);
	fput(f, p, n);
}
static long klink(u64 be, u64 *out)
{
	n_btlink++;
	*out = ADDR(bt_of_be(be)->linkobj);
	return 0;
}
static long kread(struct bt *b, u8 *buf, u16 *len)      /* FUN_F34DC(.., 1) */
{
	static u8 g[0x41];
	long a, c;

	f_lock(-1); a = f_rxtx(ADDR(b->conn), 1, g, 0x41, 0); f_unlock(0);
	if (a < 0) { *len = 0; return a; }
	f_lock(-1); c = f_rxtx(ADDR(b->conn), 1, g, 0x41, 0); f_unlock(0);
	if (c > 0) a = c;
	if (a > 1) memcpy(buf, g + 1, a - 1);
	*len = a ? (u16)(a - 1) : 0;
	return 0;
}
static u8 rep31[79];
static s16 tgyro[3];
static long f_rdq(u64 be, u8 *buf, u64 len, u64 cb)     /* FUN_FAB98 */
{
	struct bt *b = bt_of_be(be);

	if (W64(be + 0x50))
		return (long)(s32)0x8001000A;
	if (!buf || !cb)
		return (long)(s32)0x80010002;
	if (b->be[0x68]) {
		u16 l = (u16)len;
		long r = kread(b, buf, &l);
		CALL4(W64(cb), be, l, r, W64(cb + 8));
		b->be[0x68] = 0;
		return 0;
	}
	*(u16 *)PTR(be + 0x60) = (u16)len;
	W64(be + 0x50) = cb;
	W64(be + 0x58) = ADDR(buf);
	W64(cb + 16) = be;
	return 0;
}
static void bt_arrive(struct bt *b)                     /* FUN_FA6A8 */
{
	u64 be = ADDR(b->be), cb = W64(be + 0x50);
	long r;

	if (!cb) { b->be[0x68] = 1; return; }
	r = kread(b, PTR(W64(be + 0x58)), (u16 *)PTR(be + 0x60));
	if (writer_race)                      /* the writer got in before the callback */
		bt_write(b, rep31, 79);
	CALL4(W64(cb), W64(cb + 16), *(u16 *)PTR(be + 0x60), r, W64(cb + 8));
	W64(be + 0x50) = 0;
	W64(be + 0x58) = 0;
}
/* the HID layer's callback: an error stops reading for good */
static long hid_cb(u64 be, u64 len, s64 status, struct bt *b)
{
	if (be != ADDR(b->be)) lock_err++;
	b->reads++;
	b->pend = 1;
	b->got_len = (int)len;
	if (status) b->stopped = 1;
	return 0;
}
static void hid_queue(struct bt *b)
{
	if (!b->stopped && CALL4(W64(DS5K_BT_VT_RDQ), ADDR(b->be), b->hbuf, 0x3A, b->hcb))
		b->stopped = 1;
}
static long f_l2cap(u64 mac, u64 dir, u64 ch, u8 *p, u64 len)
{
	struct bt *b = 0;
	u32 crc = ~0u;
	int i, k;

	n_l2cap++;
	for (i = 0; i < NBT; i++)
		if (W64(ADDR(bt[i].conn) + 16) == mac) b = &bt[i];
	if (!b || dir || ch != 2 || len != 79) return (long)(s32)0x8001002D;
	if (b->tx_full) return 0;
	memcpy(last_out, p, 79);
	for (i = 0; i < 75; i++)
		for (crc ^= p[i], k = 0; k < 8; k++)
			crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320u : 0);
	crc = ~crc;
	if (p[0] != 0xA2 || p[1] != 0x31 || p[75] != (u8)crc || p[76] != (u8)(crc >> 8) ||
	    p[77] != (u8)(crc >> 16) || p[78] != (u8)(crc >> 24)) { b->bad_crc++; return 79; }
	if (!b->dead_tx) b->extended = 1;
	if (p[4] & 3) { b->last_small = p[6]; b->last_large = p[7]; }
	if (p[5] & 0x10) b->leds = p[4 + 43];
	return 79;
}
static long f_zero(void) { return 0; }
static int alloc_fail, n_alloc;
static u64 alloc_also;                       /* a second size, for test_guard.c */
static u64 f_alloc(u64 size, u64 pool)
{
	void *p;

	n_alloc++;
	if (alloc_fail || (size != DS5K_HEN_ALLOC && size != alloc_also) || pool != 0x27)
		return 0;
	p = mmap(PTR(DS5K_BASE + 0x2000000 + 0x4000 * n_alloc), 0x3000, PROT_READ | PROT_WRITE | PROT_EXEC,
	         MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	memset(p, 0xEE, 0x3000);                 /* the kernel does not clear it */
	return ADDR(p);
}

/* OPD at o -> code at fn -> jumps to the C function */
static void place(u64 o, u64 fn, void *cfn)
{
	u64 t = ADDR(cfn);
	u32 *c = PTR(fn);

	W64(o) = fn;
	W64(o + 8) = DS5K_TOC;
	W64(o + 16) = 0;
	c[0] = 0x3D800000 | (u32)((t >> 48) & 0xFFFF);  /* lis 12 */
	c[1] = 0x618C0000 | (u32)((t >> 32) & 0xFFFF);  /* ori 12,12 */
	c[2] = 0x798C07C6;                              /* sldi 12,12,32 */
	c[3] = 0x658C0000 | (u32)((t >> 16) & 0xFFFF);  /* oris 12,12 */
	c[4] = 0x618C0000 | (u32)(t & 0xFFFF);          /* ori 12,12 */
	c[5] = 0xE80C0000;                              /* ld 0,0(12) */
	c[6] = 0xE84C0008;                              /* ld 2,8(12) */
	c[7] = 0x7C0903A6;                              /* mtctr 0 */
	c[8] = 0x4E800420;                              /* bctr */
	__builtin___clear_cache((char *)c, (char *)(c + 9));
}

static void unprotect(void)
{
	mprotect(PTR(DS5K_BASE), KSIZE, PROT_READ | PROT_WRITE | PROT_EXEC);
}

static void fake_kernel(void)
{
	size_t i;

	unprotect();
	for (i = 0; i < KSIZE; i += 4)
		W32(DS5K_BASE + i) = 0x60000000u ^ (u32)(i * 2654435761u >> 12);
	place(DS5K_OPD_REPORT, DS5K_K(DS5K_FN_REPORT), f_report);
	place(DS5K_OPD_READ, DS5K_K(DS5K_FN_READ), f_read);
	place(DS5K_OPD_READ40, DS5K_K(DS5K_FN_READ40), f_read);
	place(DS5K_OPD_IOCTL, DS5K_K(DS5K_FN_IOCTL), f_ioctl);
	place(DS5K_OPD_HID_SEND, DS5K_K(DS5K_FN_HID_SEND), f_hid);
	place(DS5K_OPD_L2CAP_SEND, DS5K_K(0x1113EC), f_l2cap);
	place(DS5K_OPD_BT_LINK, DS5K_K(0xFA52C), klink);
	place(DS5K_OPD_BT_RDQ, DS5K_K(0xFAB98), f_rdq);
	place(DS5K_OPD_BT_LOCK, DS5K_K(0x10D3C4), f_lock);
	place(DS5K_OPD_BT_UNLOCK, DS5K_K(0x10D38C), f_unlock);
	place(DS5K_OPD_BT_CONN, DS5K_K(0x10CAF0), f_conn);
	place(DS5K_OPD_BT_RXTX, DS5K_K(0x110EE0), f_rxtx);
	place(DS5K_OPD_FIFO_BACK, DS5K_K(0x118158), f_back);
	W64(DS5K_BT_VT_RDQ) = DS5K_OPD_BT_RDQ;
	W64(DS5K_BTMGR_PP) = DS5K_K(0x400020); W64(DS5K_K(0x400020)) = ADDR(btmgr);
	memset(btmgr, 0, sizeof btmgr);
	place(DS5K_OPD_PM_FLAGS, DS5K_K(0xE59BC), f_zero);
	place(DS5K_K(0x700000), DS5K_K(DS5K_FN_ALLOC), f_alloc);
	place(DS5K_OPD_TIMER, DS5K_K(0xCDABC), f_zero);
	W64(DS5K_VTABLE + DS5K_VT_REPORT) = DS5K_OPD_REPORT;
	W64(DS5K_VTABLE + DS5K_VT_READ) = DS5K_OPD_READ;
	W64(DS5K_VTABLE + DS5K_VT_READ40) = DS5K_OPD_READ40;
	W64(DS5K_VTABLE + DS5K_VT_IOCTL) = DS5K_OPD_IOCTL;
	W64(DS5K_LDD_VTABLE + DS5K_LDD_VT_ATTACH) = DS5K_OPD_ATTACH;
	/* words the CFW build patches */
	W64(DS5K_TOC_RXBUF) = DS5K_RXBUF_ORIG;
	W64(DS5K_TOC_RXBUF1) = DS5K_RXBUF_ORIG + 1;
	W32(DS5K_RX_LI1) = 0x38A00041; W32(DS5K_RX_LI2) = 0x38E00041; W32(DS5K_RX_LI3) = 0x38E00041;
	W32(DS5K_PM_MATCH_BNE) = 0x409EFF8C; W32(DS5K_PM_MATCH_B) = 0x4BFFFFBC;
	W32(DS5K_PM_GETID) = 0x38000004; W32(DS5K_PM_SETID) = 0x38000005;
	W32(DS5K_PM_DONE) = 0x4BFFEF2C; W32(DS5K_PM_REGISTER) = 0x48017845;
	W32(DS5K_BT_SETREC) = 0x48001485; W32(DS5K_PM_PAIRED) = 0x4BFFFF18;
	W32(DS5K_HGM_REG_CALL) = DS5K_HGM_REG_WORD;
	/* managers: TOC entry -> variable in kernel data -> object */
	W64(DS5K_PADMGR_PP) = DS5K_K(0x400000); W64(DS5K_K(0x400000)) = ADDR(padmgr);
	W64(DS5K_HGM_PP) = DS5K_K(0x400008);    W64(DS5K_K(0x400008)) = ADDR(hgm);
	W64(DS5K_BT_READY_P) = DS5K_K(0x400010);
	W64(DS5K_HIDLIST_PP) = DS5K_K(0x400018); W64(DS5K_K(0x400018)) = ADDR(hidlist);
	memset(hgm, 0, sizeof hgm); memset(padmgr, 0, sizeof padmgr);
	hgm[0x60 / 8] = ADDR(devarr);
	memset(devarr, 0, sizeof devarr);
	memcpy(pristine, PTR(DS5K_BASE), KSIZE);
}

static u64 mkdev(int i, u16 vid, u16 pid, int bus)
{
	u64 d = ADDR(dev[i]);

	memset(dev[i], 0, sizeof dev[i]);
	memset(state[i], 0, sizeof state[i]);
	W64(d) = DS5K_VTABLE;
	*(u16 *)(dev[i] + DEV_VID) = vid;
	*(u16 *)(dev[i] + DEV_PID) = pid;
	dev[i][DEV_BUS] = (u8)bus;
	*(s32 *)(dev[i] + DEV_ID) = 100 + i;
	W64(d + DEV_STATE) = ADDR(state[i]);
	W64(d + DEV_MAP) = DS5K_DEFAULT_MAP;
	devarr[i] = d;
	((u8 *)padmgr)[DS5K_PADMGR_PORTS + i] = (u8)(0x40 | i);   /* port i + 1 */
	return d;
}

/* PS3HEN: memcpy to a new buffer, call through {addr, TOC} */
static u8 *load(const char *file, long *ret)
{
	u8 *m = mmap(PTR(DS5K_BASE + 0x1000000 + 0x10000 * (unsigned)(rand() % 64)), 0x2000,
	             PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	static u64 opd[3];
	FILE *f = fopen(file, "rb");
	long r;

	if (m == MAP_FAILED || !f || fread(m, 1, 0x2000, f) != 0x2000) {
		printf("cannot load %s\n", file);
		exit(2);
	}
	fclose(f);
	opd[0] = ADDR(m);
	opd[1] = DS5K_TOC;
	r = ((long (*)(void))opd)();
	if (ret)
		*ret = r;
	return m;
}

#define VT(slot) W64(DS5K_VTABLE + (slot))
static long report(u64 d, u8 *b, u64 len) { return CALL4(VT(DS5K_VT_REPORT), d, b, len, 0); }
static long rd38(u64 d, u8 *b, u64 n) { return CALL3(VT(DS5K_VT_READ), d, b, n); }
static long rd40(u64 d, u8 *b, u64 n) { return CALL4(VT(DS5K_VT_READ40), d, b, n, 0); }
static long ioc(u64 d, u64 cmd, void *a, u64 n) { return CALL5(VT(DS5K_VT_IOCTL), d, cmd, a, n, 0); }

/* the payload's own copy, from the hooked vtable */
static struct ds5k_ctx *ctx(void)
{
	return PTR(VT(DS5K_VT_REPORT) - offsetof(struct ds5k_ctx, opd_report));
}

static s32 status(u8 *m)
{
	return *(s32 *)(m + DS5K_HEN_STATUS);
}

static int hashed_changes(int print)
{
	size_t i;
	int n = 0;

	for (i = 0; i + 4 <= HASHED; i += 4)
		if (W32(DS5K_BASE + i) != *(u32 *)(pristine + i)) {
			n++;
			if (print)
				printf("  writes 0x%06zx: %08x -> %08x\n", i, *(u32 *)(pristine + i),
				       W32(DS5K_BASE + i));
		}
	return n;
}

static void test_bt(void)
{
	u64 d = mkdev(0, 0x054C, 0x0CE6, 2);
	u8 r[10] = { 1, 128, 128, 128, 128, 8, 0, 0, 77, 200 }, b[0x30], bat = 0x5A;
	int i, h = n_hid, l = n_l2cap;

	*(u32 *)(dev[0] + 0x68) = 0;
	for (i = 0; i < 200; i++) {
		CHECK(report(d, r, 10) == 7, "BT report result");
		if (i % 50 == 0)
			usleep(15000);
	}
	CHECK(dev[0][DEV_PSFLAG] == 0, "PS idle");
	r[7] = 1; report(d, r, 10);
	CHECK(dev[0][DEV_PSFLAG] == 1, "BT PS press");
	r[7] = 0; report(d, r, 10);
	CHECK(dev[0][DEV_PSFLAG] == 0, "BT PS release");
	/* rumble request must not reach the pad (it would leave the short report) */
	dev[0][DEV_RUMBLE] = 1; dev[0][DEV_MOTORS + 1] = 255;
	report(d, r, 10); usleep(15000); report(d, r, 10);
	CHECK(n_hid == h && n_l2cap == l && !n_btlink, "BT: output sent");
	ioc(d, 2, b, 0x15);
	CHECK((dev[0][DEV_CAP70] & 0x0B) == 1, "BT caps %x", dev[0][DEV_CAP70]);
	CHECK(dev[0][DEV_RUMBLE_OK] == 0, "BT rumble advertised");
	i = n_ioctl4;
	ioc(d, 4, &bat, 1);
	CHECK(n_ioctl4 == i + 1 && bat == 0x5A, "BT battery must be the kernel's answer");
	for (i = 0; i < 2; i++) {
		long n = i ? rd40(d, b, 0x30) : rd38(d, b, 0x30);
		CHECK(n == 0x30, "read size");
		CHECK(*(u16 *)(b + 16) == 255 && *(u16 *)(b + 28) == 255 && *(u16 *)(b + 18) == 0, "BT pressure");
		CHECK(*(u16 *)(b + 36) == 77 && *(u16 *)(b + 38) == 200, "BT L2/R2");
		CHECK(*(u16 *)(b + 42) == 0, "BT motion must stay the kernel's");
	}
}

/* pad i connects over Bluetooth in the short report */
static u64 bt_connect(int i, u16 pid)
{
	struct bt *b = &bt[i];
	u64 d = mkdev(i, 0x054C, pid, 2), mac = 0x112233440000ULL + i;
	static s32 id = 1000;

	memset(b, 0, sizeof *b);
	*(s32 *)(dev[i] + DEV_ID) = ++id;
	b->dev = d;
	W64(ADDR(b->be)) = DS5K_K(0x3578A8);
	*(u16 *)(b->be + 0x16) = 0x054C;
	*(u16 *)(b->be + 0x18) = pid;
	W64(ADDR(b->conn) + 16) = mac;
	*(u32 *)b->conn = 0x90005B;
	fifo(b)[-2] = 1;
	fifo(b)[3] = FCAP;
	W64(ADDR(fifo(b)) + 0x20) = ADDR(b->fifo);
	memset(b->fifo + FCAP, 0x5A, 8);
	memset(b->hbuf + 0x3A, 0x5A, 16);
	b->linkobj[1] = ADDR(b->link);
	((u32 *)b->link)[2] = (u32)mac & 0xFFFFFF;
	((u8 *)b->link)[12] = (u8)(mac >> 24);
	((u16 *)b->link)[7] = (u16)(mac >> 32);
	/* HID transport list -> transport -> backend */
	b->ent[0] = 0; b->ent[1] = 0;
	W64(ADDR(b->tr) + 0xC0) = ADDR(b->tr40);
	W64(ADDR(b->tr40) + 0x40) = ADDR(b->be);
	*(s32 *)(ADDR(b->tr) + 0xD0) = id;
	{
		static u64 item[NBT][4], items[NBT];
		item[i][2] = ADDR(b->tr);
		items[i] = ADDR(item[i]);
		hident[7] = ADDR(items); hident[8] = ADDR(items + NBT);
		if (!item[0][2]) for (int k = 0; k < NBT; k++) if (!items[k]) items[k] = ADDR(item[k]);
		for (int k = 0; k < NBT; k++) if (!items[k]) items[k] = ADDR(item[k]);
		entptr[0] = ADDR(hident);
		hidlist[4] = ADDR(entptr); hidlist[5] = ADDR(entptr + 1);
	}
	btmgr[3 + i] = ADDR(b->be);
	{
		static u64 opd[NBT][3];
		u64 *o = (u64 *)hid_cb;
		opd[i][0] = o[0]; opd[i][1] = o[1]; opd[i][2] = o[2];
		b->hcb[0] = ADDR(opd[i]); b->hcb[1] = ADDR(b);
	}
	return d;
}

/* one packet from the pad, then the HID layer's thread */
static void bt_step(struct bt *b, int deliver, u8 btn)
{
	u8 s[11] = { 0xA1, 1, 10, 20, 30, 40, 0x28, 0x02, btn, 77, 200 };

	memset(rep31, 0, sizeof rep31);
	rep31[0] = 0xA1; rep31[1] = 0x31; rep31[2] = 0x01;
	rep31[3] = 10; rep31[4] = 20; rep31[5] = 30; rep31[6] = 40;  /* sticks */
	rep31[7] = 77; rep31[8] = 200;                                /* L2 R2 */
	rep31[10] = 0x28; rep31[11] = 0x02; rep31[12] = btn;
	rep31[3 + 24] = 0x20;                                         /* acc y = 1 g */
	rep31[3 + 52] = 0x15; rep31[3 + 53] = 0x08;                   /* charging */
	for (int k = 0; k < 3; k++) {
		rep31[3 + 15 + 2 * k] = (u8)tgyro[k];
		rep31[3 + 16 + 2 * k] = (u8)(tgyro[k] >> 8);
	}
	if (b->extended) bt_write(b, rep31, 79); else bt_write(b, s, 11);
	if (deliver) bt_arrive(b);
	if (b->pend) {
		b->pend = 0;
		memcpy(b->rep, b->hbuf, 58);
		report(b->dev, b->hbuf, b->got_len);
		hid_queue(b);
	}
}

static unsigned long tb(void)
{
	unsigned long v;
	__asm__ volatile("mftb %0" : "=r"(v));
	return v;
}

/* steps until something is sent: 1 = due ms after the last send, 0 = nothing
 * for 1.5 x ms, -1 = too early */
static int bt_wait_send(struct bt *b, unsigned long ms);

/* one request: strength after each report, against a first-order motor */
static void rotor_run(struct bt *b, int small, int large, double tau)
{
	double from = b->last_large, ms = 0, t63 = 0;
	unsigned long t0 = tb(), end = t0 + (unsigned long)(tau * 8 * TB_PER_MS);
	int last = b->last_large, mid = 0, down = large < last;

	dev[0][DEV_RUMBLE] = 1; dev[0][DEV_MOTORS] = (u8)small; dev[0][DEV_MOTORS + 1] = (u8)large;
	while (tb() < end) {
		unsigned long a = tb();
		int sent = n_l2cap;
		bt_step(b, 1, 0);
		if (n_l2cap == sent)
			continue;
		ms = (double)(a - t0) / TB_PER_MS;
		CHECK(down ? b->last_large == large : b->last_large >= last && b->last_large <= large,
		      "motor: %d after %d towards %d", b->last_large, last, large);
		last = b->last_large;
		if (!t63 && (last - from) / (large - from) >= 0.632)
			t63 = ms;
		mid += last != large && last != (int)from;
	}
	CHECK(b->last_large == large && b->last_small == (small ? 0xC0 : 0),
	      "motor: ends at %d %x, wanted %d", b->last_large, b->last_small, large);
	if (!down)
		CHECK(t63 > tau * 0.9 && t63 < tau * 1.25 && mid >= 3,
		      "motor: 63%% after %.0f ms, wanted %.0f, %d steps", t63, tau, mid);
}

static void bt_rotors(struct bt *b)
{
	/* requested, sent */
	static const u8 curve[][2] = { {255, 255}, {189, 255}, {188, 252}, {128, 72}, {105, 3}, {104, 1},
				       {76, 1}, {64, 1}, {63, 0}, {200, 255}, {1, 0}, {70, 1}, {0, 0} };
	struct ds5k_ctx *c = ctx();
	unsigned i;

	c->spin_ms = 600;
	bt_step(b, 1, 0);
	for (i = 0; i < 2; i++) {
		rotor_run(b, 1, 100, 600);
		rotor_run(b, 1, 255, 600);
		rotor_run(b, 0, 60, 600);
		rotor_run(b, 0, 180, 600);
		rotor_run(b, 0, 0, 600);
	}
	CHECK(bt_wait_send(b, 5000) == 0, "motor: sends at rest");
	/* a stop halfway up, with a full send queue */
	dev[0][DEV_RUMBLE] = 1; dev[0][DEV_MOTORS + 1] = 255;
	bt_step(b, 1, 0); bt_step(b, 1, 0);
	b->tx_full = 1;
	dev[0][DEV_RUMBLE] = 1; dev[0][DEV_MOTORS + 1] = 0;
	for (i = 0; i < 50; i++) bt_step(b, 1, 0);
	b->tx_full = 0; usleep(15000);
	bt_step(b, 1, 0); bt_step(b, 1, 0);
	CHECK(!b->last_large && !b->last_small, "motor: stuck at %d", b->last_large);
	c->spin_ms = 0;
	c->large_min = 64;
	for (i = 0; i < sizeof curve / 2; i++) {
		usleep(15000);
		dev[0][DEV_RUMBLE] = 1; dev[0][DEV_MOTORS + 1] = curve[i][0];
		bt_step(b, 1, 0);
		CHECK(b->last_large == curve[i][1], "curve: %d gives %d", curve[i][0], b->last_large);
	}
	c->large_min = 0;
}

static int bt_wait_send(struct bt *b, unsigned long ms)
{
	unsigned long t = tb(), t0, el;
	int n = n_l2cap;

	for (;;) {
		t0 = tb();
		bt_step(b, 1, 0);
		el = tb() - t;
		if (n_l2cap != n) {
			if (n_l2cap != n + 1 || el < (ms - 5) * TB_PER_MS) return -1;
			return 1;
		}
		if (t0 - t > ms * TB_PER_MS * 3 / 2) return 0;
	}
}

static void test_wrapped(int on)
{
	struct bt *b = &bt[0];
	u8 pad[0x30], bat = 0x5A;
	int i, sent = n_l2cap, before;
	u64 d;

	/* first read is queued with the hook, as after a reconnect */
	d = bt_connect(0, 0x0CE6);
	hid_queue(b);
	CHECK(W64(ADDR(b->be) + 0x50) != ADDR(b->hcb), "read not wrapped");
	for (i = 0; i < DS5K_RX_PROVEN - 1; i++)
		bt_step(b, 1, 0);
	CHECK(n_l2cap == sent && !b->stopped, "output before the wrapper is proven");
	CHECK(b->got_len == 10 && b->rep[1] == 10 && b->rep[9] == 200, "short report altered");
	bt_step(b, 1, 0); bt_step(b, 1, 0);
	if (!on) {
		for (i = 0; i < 200; i++) bt_step(b, 1, 0);
		CHECK(n_l2cap == sent && !b->extended && b->got_len == 10, "EN_BT off: output sent");
		CHECK(!lock && !lock_err, "lock");
		return;
	}
	CHECK(n_l2cap > sent && b->extended && !b->bad_crc, "mode switch not sent");
	for (i = 0; i < 300; i++) {
		bt_step(b, 1, (u8)(i & 1));
		if (i == 0) continue;
		CHECK(!b->stopped && b->got_len == 10, "extended report %d: len %d stopped %d", i, b->got_len, b->stopped);
		CHECK(b->rep[0] == 1 && b->rep[1] == 10 && b->rep[4] == 40 && b->rep[5] == 0x28 && b->rep[6] == 0x02 &&
		      (b->rep[7] & 3) == (i & 1) && b->rep[8] == 77 && b->rep[9] == 200, "converted report");
		CHECK(dev[0][DEV_PSFLAG] == (i & 1), "PS button in extended mode");
	}
	CHECK(ctx()->n_conv > 290 && ctx()->n_init == 0, "n_conv %u", ctx()->n_conv);
	/* rumble on, off, and a full send queue (rotor model off: as requested) */
	CHECK(ctx()->spin_ms == SPIN_MS && ctx()->large_min == LARGE_MIN, "motor defaults");
	ctx()->spin_ms = ctx()->large_min = 0;
	usleep(15000);
	dev[0][DEV_RUMBLE] = 1; dev[0][DEV_MOTORS] = 1; dev[0][DEV_MOTORS + 1] = 123;
	bt_step(b, 1, 0);
	CHECK(b->last_small == 0xC0 && b->last_large == 123, "BT rumble %x %d", b->last_small, b->last_large);
	/* held: refreshed after 2 s of timebase (the emulator's runs faster than the
	 * console's), never earlier, same strength */
	for (i = 0; i < 3; i++) {
		b->last_large = 0;
		CHECK(bt_wait_send(b, 2000) == 1, "held rumble: refresh %d early or late", i);
		CHECK(b->last_large == 123 && b->last_small == 0xC0, "refresh: %d", b->last_large);
	}
	b->tx_full = 1; usleep(15000);
	dev[0][DEV_RUMBLE] = 1; dev[0][DEV_MOTORS] = 0; dev[0][DEV_MOTORS + 1] = 0;
	bt_step(b, 1, 0);
	CHECK(b->last_large == 123, "queue full");
	b->tx_full = 0; usleep(15000);
	bt_step(b, 1, 0);
	CHECK(!b->last_small && !b->last_large, "rumble stop lost when the send queue was full");
	CHECK(bt_wait_send(b, 5000) == 0, "sends while the motors are off");
	bt_rotors(b);
	for (i = 0; i < 70; i++) { bt_step(b, 1, 0); if (i % 20 == 0) usleep(15000); }
	CHECK(b->leds == 0x04, "BT player 1 LEDs %x", b->leds);
	ioc(d, 2, pad, 0x15);
	CHECK((dev[0][DEV_CAP70] & 0x0B) == 0x0B && dev[0][DEV_RUMBLE_OK] == 1, "BT caps");
	CHECK(ioc(d, 4, &bat, 1) == 0 && bat == 0xEE, "BT battery %x", bat);
	rd38(d, pad, 0x30);
	CHECK(*(u16 *)(pad + 42) == 399 && *(u16 *)(pad + 36) == 77, "BT gravity %d", *(u16 *)(pad + 42));
	{	/* motion look-ahead and neutral position; off = unchanged */
		static const int c[][8] = { /* pitch yaw roll lead trimx trimz -> X Z */
			{ 1000, 0, 2000, 0, 0, 0, 512, 512 },
			{ 1000, 0, 0, 100, 0, 0, 512, 500 },      /* z -= 8192*1000*100/939850/72 */
			{ -1000, 0, 0, 100, 0, 0, 512, 524 },
			{ 0, 0, 1000, 100, 0, 0, 500, 512 },      /* x += .., negated */
			{ 0, 3000, 0, 100, 0, 0, 512, 512 },      /* yaw does not tilt a flat pad */
			{ 1000, 0, 0, -100, 0, 0, 512, 524 },
			{ 0, 0, 0, 0, 720, -1440, 502, 492 },
			{ 32767, 0, -32768, 10000, 0, 0, 1023, 0 },
		};
		for (i = 0; i < 8; i++) {
			int k;
			for (k = 0; k < 3; k++) tgyro[k] = (s16)c[i][k];
			ctx()->lead_ms = c[i][3]; ctx()->trim[0] = c[i][4]; ctx()->trim[1] = c[i][5];
			bt_step(b, 1, 0); bt_step(b, 1, 0);
			for (k = 0; k < 2; k++) {
				if (k) rd40(d, pad, 0x30); else rd38(d, pad, 0x30);
				CHECK(*(u16 *)(pad + 40) == c[i][6] && *(u16 *)(pad + 44) == c[i][7] &&
				      *(u16 *)(pad + 42) == 399, "motion %d: X %d Y %d Z %d", i,
				      *(u16 *)(pad + 40), *(u16 *)(pad + 42), *(u16 *)(pad + 44));
			}
		}
		tgyro[0] = tgyro[1] = tgyro[2] = 0;
		ctx()->lead_ms = ctx()->trim[0] = ctx()->trim[1] = 0;
	}
	/* several packets per event, events without a packet, late HID thread */
	for (i = 0; i < 400; i++) {
		int k = rand() % 4;
		if (k == 0) bt_write(b, rep31, 79);
		if (k == 1) bt_arrive(b);
		if (k == 2) { bt_step(b, 0, 0); continue; }
		bt_step(b, 1, 0);
		CHECK(!b->stopped && (b->got_len == 10 || !b->got_len), "burst: len %d", b->got_len);
	}
	writer_race = 1;
	for (i = 0; i < 100; i++) {
		bt_step(b, 1, 0);
		CHECK(!b->stopped && b->got_len == 10, "writer between read and callback: len %d", b->got_len);
	}
	writer_race = 0;
	/* connection not found: the report is lost, reading must go on */
	{
		u64 m = W64(ADDR(b->conn) + 16);
		W64(ADDR(b->conn) + 16) = 0;
		for (i = 0; i < 5; i++) {
			bt_step(b, 1, 0);
			CHECK(!b->stopped && !b->got_len, "unrecoverable read reached the HID layer");
		}
		W64(ADDR(b->conn) + 16) = m;
		bt_step(b, 1, 0); bt_step(b, 1, 0);
		CHECK(!b->stopped && b->got_len == 10, "no recovery");
	}
	/* the pad falls back to short reports next to long ones in the FIFO */
	for (i = 0; i < 100; i++) {
		b->extended = i & 1;
		bt_step(b, i % 3 != 0, 0);
		CHECK(!b->stopped, "mixed reports");
	}
	/* reconnect at the same address: short again, switched again */
	d = bt_connect(0, 0x0CE6);
	hid_queue(b);
	for (i = 0; i < 100; i++) bt_step(b, 1, 0);
	CHECK(b->extended && !b->stopped && b->got_len == 10, "reconnect");
	for (i = 0; i < 16; i++) CHECK(b->hbuf[0x3A + i] == 0x5A, "HID buffer overrun");
	for (i = 0; i < 8; i++) CHECK(b->fifo[FCAP + i] == 0x5A, "FIFO overrun");
	/* four pads get everything; with more, every pad must still work */
	for (i = 1; i < 4; i++) { bt_connect(i, 0x0CE6); hid_queue(&bt[i]); }
	for (before = 0; before < 200; before++)
		for (i = 0; i < 4; i++) bt_step(&bt[i], 1, 0);
	for (i = 0; i < 4; i++)
		CHECK(bt[i].extended && !bt[i].stopped && bt[i].got_len == 10, "pad %d of 4", i);
	for (i = 4; i < 6; i++) { bt_connect(i, 0x0CE6); hid_queue(&bt[i]); }
	for (before = 0; before < 200; before++)
		for (i = 0; i < 6; i++) {
			bt_step(&bt[i], 1, 0);
			CHECK(!bt[i].stopped && bt[i].got_len == 10, "pad %d of 6", i);
		}
	/* pads gone: their wrappers are free again */
	for (i = 1; i < 6; i++) btmgr[3 + i] = 0;
	d = bt_connect(6, 0x0DF2); hid_queue(&bt[6]);
	for (i = 0; i < 100; i++) bt_step(&bt[6], 1, 0);
	CHECK(bt[6].extended && !bt[6].stopped, "wrapper not reused");
	/* another controller (DS3) is never wrapped */
	bt_connect(5, 0x0268); hid_queue(&bt[5]);
	CHECK(W64(ADDR(bt[5].be) + 0x50) == ADDR(bt[5].hcb), "foreign read wrapped");
	/* a pad that never answers: give up, keep the short report */
	btmgr[3 + 6] = 0;
	bt_connect(1, 0x0CE6); bt[1].dead_tx = 1; hid_queue(&bt[1]);
	before = n_l2cap;
	for (i = 0; i < 460; i++) { bt_step(&bt[1], 1, 0); usleep(10000); }
	CHECK(n_l2cap - before == DS5K_INIT_MAX, "%d mode switches", n_l2cap - before);
	CHECK(!bt[1].stopped && bt[1].got_len == 10, "no fallback");
	ioc(bt[1].dev, 2, pad, 0x15);
	CHECK((dev[1][DEV_CAP70] & 0x0B) == 1, "caps after giving up");
	ctx()->n_init = 0;
	CHECK(!lock && !lock_err, "lock use: %d", lock_err);
	CHECK(ctx()->n_lost <= ctx()->n_long && ctx()->n_back, "counters");
	printf("BT: %u reports, %u converted, %u rejected by the kernel, %u lost\n",
	       ctx()->n_report, ctx()->n_conv, ctx()->n_long, ctx()->n_lost);
	memset(btmgr, 0, sizeof btmgr);
}

static void test_usb(void)
{
	u64 d = mkdev(1, 0x054C, 0x0CE6, 1);
	u8 r[OFF_REPORT_LEN] = { 1, 128, 128, 128, 128, 11, 22 }, b[0x30], bat = 0;
	int h = n_hid;

	r[23] = 0x20;                           /* acc y = 0x2000 = 1 g (e + 23) */
	r[24] = 0x00; r[25] = 0x20; r[23] = 0x00;
	r[24] = 0x00;
	r[53] = 0x15;                           /* charging, level 5 */
	hid_ret = 0;
	report(d, r, 64);
	CHECK(n_hid == h + 1 && last_out_len == 48 && last_out[0] == 0x02, "USB first output");
	CHECK(last_out[1 + 43] == 0x0A, "port 2 LEDs %x", last_out[1 + 43]);
	usleep(15000);
	r[10] = 1; report(d, r, 64);
	CHECK(dev[1][DEV_PSFLAG] == 1, "USB PS press");
	r[10] = 0; report(d, r, 64);
	CHECK(dev[1][DEV_PSFLAG] == 0, "USB PS release");
	h = n_hid;
	dev[1][DEV_RUMBLE] = 1; dev[1][DEV_MOTORS] = 1; dev[1][DEV_MOTORS + 1] = 99;
	usleep(15000);
	report(d, r, 64);
	CHECK(n_hid == h + 1 && last_out[3] == 0xC0 && last_out[4] == 99, "USB rumble");
	ioc(d, 2, b, 0x15);
	CHECK((dev[1][DEV_CAP70] & 0x0B) == 0x0B, "USB caps %x", dev[1][DEV_CAP70]);
	CHECK(dev[1][DEV_RUMBLE_OK] == 1, "USB rumble cap");
	CHECK(ioc(d, 4, &bat, 1) == 0 && bat == 0xEE, "USB battery %x", bat);
	rd38(d, b, 0x30);
	CHECK(*(u16 *)(b + 36) == 11 && *(u16 *)(b + 38) == 22, "USB L2/R2");
	CHECK(*(u16 *)(b + 42) == 399, "USB gravity %d", *(u16 *)(b + 42));
	/* unplugged mid-send: retried, not lost */
	hid_ret = -1; dev[1][DEV_RUMBLE] = 1; dev[1][DEV_MOTORS + 1] = 0;
	usleep(15000); report(d, r, 64);
	h = n_hid; hid_ret = 0;
	usleep(15000); report(d, r, 64);
	CHECK(n_hid == h + 1 && last_out[4] == 0, "failed send must be retried");
}

static void test_others(void)
{
	u64 d = mkdev(2, 0x054C, 0x09CC, 2), x = mkdev(3, 0x046D, 0x0CE6, 1);
	u8 r[10] = { 1, 128, 128, 128, 128, 8, 0, 1, 0, 0 }, before[0x400];
	int h = n_hid, i;

	report(d, r, 10);
	CHECK(dev[2][DEV_PSFLAG] == 1, "DS4 PS press");
	r[7] = 0; report(d, r, 10);
	CHECK(dev[2][DEV_PSFLAG] == 0, "DS4 PS release");
	W64(d + DEV_MAP) = 0x1234; r[7] = 1; report(d, r, 10);
	CHECK(dev[2][DEV_PSFLAG] == 0, "DS4 with its own map: the kernel handles PS");
	memcpy(before, dev[3], sizeof before);
	report(x, r, 10); ioc(x, 2, r, 0x15);
	CHECK(!memcmp(before, dev[3], sizeof before), "foreign pad modified");
	r[0] = 1;
	for (i = 0; i < 500; i++)               /* more pads than slots */
		report(mkdev(i % 7, 0x054C, i & 1 ? 0x0CE6 : 0x0DF2, 2), r, 10);
	CHECK(n_hid == h, "output to BT pads");
	CHECK(report(ADDR(dev[0]), 0, 0) == 7, "empty report");
}

static void segv(int s, siginfo_t *si, void *u)
{
	(void)s; (void)u;
	printf("FAIL: access fault at %p%s\n", si->si_addr,
	       ADDR(si->si_addr) - DS5K_BASE < HASHED ? " = WRITE BELOW hash_checked_area" : "");
	fflush(stdout);
	_exit(1);
}

int main(int argc, char **argv)
{
	struct sigaction sa;
	long ret = 0;
	u8 *m;
	int i;

	if (argc < 3)
		return 2;
	setvbuf(stdout, 0, _IONBF, 0);
	memset(&sa, 0, sizeof sa);
	sa.sa_sigaction = segv;
	sa.sa_flags = SA_SIGINFO;
	sigaction(SIGSEGV, &sa, 0);
	pristine = malloc(KSIZE);
	if (mmap(PTR(DS5K_BASE), KSIZE, PROT_READ | PROT_WRITE | PROT_EXEC,
	         MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED, -1, 0) == MAP_FAILED)
		return 2;
	fake_kernel();

	if (!strcmp(argv[1], "control")) {
		for (i = 2; i < argc; i++) {
			load(argv[i], &ret);
			printf("%s: returned %ld, words changed below hash_checked_area so far: %d\n",
			       argv[i], ret, hashed_changes(0));
		}
		hashed_changes(1);
		return 0;
	}

	/* a kernel that differs anywhere: nothing may be written */
	{
		u64 bad[] = { DS5K_VTABLE + DS5K_VT_REPORT, DS5K_VTABLE + DS5K_VT_READ,
			DS5K_VTABLE + DS5K_VT_READ40, DS5K_VTABLE + DS5K_VT_IOCTL,
			DS5K_OPD_REPORT, DS5K_OPD_REPORT + 8, DS5K_OPD_READ, DS5K_OPD_READ40,
			DS5K_OPD_IOCTL, DS5K_OPD_HID_SEND, DS5K_OPD_HID_SEND + 8,
			DS5K_BT_VT_RDQ, DS5K_OPD_BT_RDQ, DS5K_OPD_BT_LINK, DS5K_OPD_L2CAP_SEND,
			DS5K_OPD_BT_LOCK, DS5K_OPD_BT_UNLOCK, DS5K_OPD_BT_CONN, DS5K_OPD_BT_RXTX,
			DS5K_OPD_FIFO_BACK, DS5K_BTMGR_PP, DS5K_HIDLIST_PP,
			DS5K_PADMGR_PP, DS5K_HGM_PP };
		for (i = 0; i < (int)(sizeof bad / sizeof *bad); i++) {
			fake_kernel();
			W64(bad[i]) += 0x7000004;
			memcpy(pristine, PTR(DS5K_BASE), KSIZE);
			m = load(argv[2], &ret);
			CHECK(ret == 0, "HEN must get 0, got %ld", ret);
			CHECK(status(m) < 0, "bad kernel word %d accepted", i);
			CHECK(!memcmp(pristine, PTR(DS5K_BASE), KSIZE), "bad kernel word %d: memory changed", i);
		}
	}

	fake_kernel();
	alloc_fail = 1;
	m = load(argv[2], &ret);
	CHECK(ret == 0 && status(m) == -4 && !memcmp(pristine, PTR(DS5K_BASE), KSIZE), "out of memory");
	alloc_fail = n_alloc = 0;

	mprotect(PTR(DS5K_BASE), HASHED & ~0xFFFUL, PROT_READ | PROT_EXEC);
	m = load(argv[2], &ret);
	CHECK(ret == 0 && status(m) == 0, "load returned %ld, status %d", ret, status(m));
	CHECK(ctx()->magic == DS5K_MAGIC && ctx()->base != ADDR(m) && !ctx()->rx_ok && ctx()->enable == 63, "not relocated");
	munmap(m, 0x2000);                      /* webMAN "Unload": the buffer is gone */
	{	/* only the five vtable slots may differ in the whole kernel image */
		int n = 0;
		for (i = 0; i < KSIZE; i += 8)
			n += W64(DS5K_BASE + i) != *(u64 *)(pristine + i);
		CHECK(n == 5, "%d kernel words changed, expected the 5 vtable slots", n);
	}
	{	/* a second load must not hook twice */
		u64 v = VT(DS5K_VT_REPORT);
		m = load(argv[2], &ret);
		CHECK(ret == 0 && status(m) < 0 && VT(DS5K_VT_REPORT) == v && n_alloc == 1, "hooked twice");
		munmap(m, 0x2000);
	}
	ctx()->enable = 31;                     /* EN_BT off: as v1 */
	test_bt();
	test_wrapped(0);
	ctx()->enable = 63;
	test_wrapped(1);
	test_usb();
	test_others();
	CHECK(hashed_changes(1) == 0, "kernel code changed");
	printf("%d checks, %d failed\n", checks, fails);
	return fails != 0;
}
