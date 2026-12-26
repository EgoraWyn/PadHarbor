/* The safety switch: a power cut at every step, wrong files, and the kernel parts. */
#include "gippad.h"
#include <ppu-lv2.h>
#include <sys/file.h>
#include <setjmp.h>
#include <string.h>
#define G "/dev_hdd0/padharbor/guard.txt"
static int n, bad, step, cut, notes, logs, open_, runs, fail, usb_off, synced; static jmp_buf power;
static char disk[300], cache[300]; static int dl = -1, cl = -1; static u64 ds, xb, base = 0x8000000000600000ULL; static int refuse;
#define C(x) do{n++;if(!(x)){bad++;printf("FAIL %d %s\n",__LINE__,#x);}}while(0)
static void tick(void) { if (++step == cut) longjmp(power, 1); }
enum { F_OPENR = 1, F_OPENW, F_WRITE, F_SYNC, F_CLOSE, F_READ };
void log_init(void) {} void log_printf(const char *f, ...) { (void)f; logs++; } void vshNotify(const char *s) { (void)s; notes++; }
s32 sysLv2FsMkdir(const char *p, s32 m) { (void)m; tick(); C(!strcmp(p, "/dev_hdd0/padharbor")); return 0x80010014; }
s32 sysLv2FsOpen(const char *p, s32 fl, s32 *fd, u32 m, const void *a, u64 l) { (void)m; (void)a; (void)l; tick(); *fd = 7;
	if (strstr(p, "PADHARBOR_OFF")) { C(!fl); if ((usb_off == 1 && strstr(p, "usb000")) || (usb_off == 2 && strstr(p, "usb001"))) { open_++; return 0; } return (s32)0x80010006; }
	C(!strcmp(p, G)); if (!fl) { if (fail == F_OPENR) return (s32)0x8001002b; if (cl < 0) return (s32)0x80010006; } else { C(fl == (SYS_O_WRONLY | SYS_O_CREAT | SYS_O_TRUNC)); if (fail == F_OPENW) return (s32)0x8001002b; cl = 0; } open_++; return 0; }
s32 sysLv2FsRead(s32 fd, void *b, u64 l, u64 *d) { C(fd == 7 && l == 1); tick(); if (fail == F_READ) return -1; *d = cl > 0; if (cl > 0) *(char *)b = cache[0]; return 0; }
s32 sysLv2FsWrite(s32 fd, const void *b, u64 l, u64 *d) { C(fd == 7 && l < 300); tick(); if (fail == F_WRITE) l = 1; memcpy(cache, b, l); cl = l; *d = l; return 0; }
s32 sysLv2FsFsync(s32 fd) { (void)fd; tick(); if (fail == F_SYNC) return -1; memcpy(disk, cache, 300); dl = cl; synced++; return 0; }
s32 sysLv2FsClose(s32 fd) { (void)fd; tick(); open_--; return fail == F_CLOSE ? -1 : 0; }
u64 k_peek(u64 a) { if (a == 0x8000000000356F10ULL) return ds; if (a == 0x8000000000366658ULL) return xb; C(0); return 0; }
void k_poke(u64 a, u64 v) { (void)a; (void)v; C(0); }
s32 k_call(int k, u64 op, u64 img, u64 size, u64 where) { const u8 *p = (const u8 *)(uintptr_t)img; tick(); C(k == 8 && op == 0x6CE1 && where); C(disk[0] == '1' && dl > 1);
	runs++; if (refuse) return 1; if (size == 0x2000) { C(!memcmp(p + 0x1ff0, "\0\0\0\0\0\0\0\0", 8)); ds = base; } else { C(size == 0x1000); xb = base + 0x4000; } return 1; }
static void set(const char *s) { memset(disk, 0, 300); dl = s ? (int)strlen(s) : -1; if (s) strcpy(disk, s); }
/* one start: 1 = allowed, 0 = not, -1 = power cut; "good" = the three minutes pass */
static int start(int at, int good) { static int r; char keep[300]; int kl = dl, kf = fail; memcpy(keep, disk, 300); cut = fail = 0; start_went_well(); /* a new start knows nothing of the last one */ memcpy(disk, keep, 300); dl = kl; fail = kf; memcpy(cache, disk, 300); cl = dl; step = open_ = runs = notes = 0; cut = at; ds = 0x8000000000319A50ULL; xb = 0x8000000000342100ULL; step = 0;
	if (setjmp(power)) return -1; r = start_allowed(); if (r) { start_kernel_parts(); if (good) start_went_well(); } cut = 0; C(!open_); return r; }
int main(void)
{
	int i, r;
	set(0); C(start(0, 1) == 1 && runs == 2 && disk[0] == '0' && ds == base && xb == base + 0x4000 && !notes);
	C(start(0, 1) == 1 && disk[0] == '0'); start_kernel_parts(); C(runs == 2);      /* plugin exchanged: parts stay */
	C(start(0, 0) == 1 && disk[0] == '1'); { int s = step; (void)s; }
	/* it never came to the "0": off, with a message, until the file is deleted */
	set("1 starting\n"); for (i = 0; i < 3; i++) C(start(0, 1) == 0 && !runs && notes == 1 && disk[0] == '1'); set(0); C(start(0, 1) == 1 && runs == 2);
	const char *odd[] = { "", "x", "\n0", " 0", "2" }; for (i = 0; i < 5; i++) { set(odd[i]); C(start(0, 1) == 0 && !runs && notes == 1); }
	/* a stick with the file */
	for (usb_off = 1; usb_off < 3; usb_off++) { set(0); C(start(0, 1) == 0 && !runs && dl < 0); } usb_off = 0;
	/* file system trouble: load nothing */
	for (fail = F_OPENR; fail <= F_READ; fail++) { set(fail == F_READ ? "0 ok\n" : 0); r = start(0, 1); C(r == 0 && !runs && notes == 1); } fail = 0;
	/* power cut at every step: once a kernel part was touched, the next start stays off; otherwise it may go on */
	int cuts = 0, blocked = 0; for (i = 1; i < 60; i++) { const char *from[] = { 0, "0 ok: the last start went well\n" }; for (int f = 0; f < 2; f++) { set(from[f]); r = start(i, 1); if (r != -1) continue; cuts++; int touched = runs, done = disk[0] == '0'; cut = 0; r = start(0, 1); if (touched && !done) { C(r == 0 && !runs); blocked++; } else if (disk[0] == '0' && r) C(runs == 2); } }
	C(cuts > 25 && blocked >= 4);
	/* another firmware, and a kernel part that refuses */
	set(0); refuse = 1; C(start(0, 1) == 1 && runs == 2 && ds == 0x8000000000319A50ULL); refuse = 0; runs = 0; ds = 0x8000000000123456ULL; xb = 0; start_kernel_parts(); C(!runs);
	printf("%d checks, %d failed (%d power cuts, %d with a kernel part touched)\n", n, bad, cuts, blocked); return bad != 0;
}
