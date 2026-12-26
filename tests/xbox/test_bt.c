/* usb.c, bt.c, ble.c and gip.c together, on a made-up cellUsbd with the made-up
   dongle and controller of test_ble.c and a controller on a cable. */
#include "test_ble.c"
#include "gippad.h"
#include <sys/file.h>
#undef ble_tick
int t_locked; static int notes; static CellUsbdLddOps *lo[2]; static u16 lp[2];
typedef struct { int open, dev, ep; opd32 *cb; void *arg, *buf; s32 len; } Pipe; static Pipe pp[40]; static int npipe = 1, sub_fail;
void t_usleep(unsigned us) { (void)us; }
void vshNotify(const char *s) { C(!t_locked || strstr(s, "dongle") || strstr(s, "controller")); notes++; if (verbose) printf("NOTE %s\n", s); }
void log_printf(const char *f, ...) { va_list a; if (!verbose) return; va_start(a, f); vprintf(f, a); va_end(a); puts(""); }
void log_hex(const char *t, const u8 *d, u32 l) { (void)t; (void)d; (void)l; }
/* files */
static int f_open, no_fw; static B keyfile[64]; static u32 keylen, fpos;
s32 sysLv2FsOpen(const char *p, s32 fl, s32 *fd, u32 m, const void *a, u64 l) { (void)m; (void)a; (void)l; C(!t_locked); *fd = strstr(p, "_fw.bin") ? 1 : strstr(p, "_config") ? 2 : strstr(p, "/key.bin") ? 3 : 4; if (*fd == 4 || (no_fw && *fd < 3) || (*fd == 3 && !(fl & 1) && !keylen)) return -1; if (fl & SYS_O_TRUNC) keylen = 0; f_open++; fpos = 0; return 0; }
s32 sysLv2FsRead(s32 fd, void *b, u64 l, u64 *d) { const B *s = fd == 1 ? fw : fd == 2 ? cfg : keyfile; u32 t = fd == 1 ? fwlen : fd == 2 ? 6 : keylen; if (l > t) l = t; memcpy(b, s, l); *d = l; return 0; }
s32 sysLv2FsWrite(s32 fd, const void *b, u64 l, u64 *d) { C(fd == 3 && l <= 64); memcpy(keyfile, b, l); keylen = l; *d = l; return 0; }
s32 sysLv2FsClose(s32 fd) { (void)fd; f_open--; return 0; }
/* virtual pad */
static int reg, held, upd; static pad_state lastp;
s32 vpad_connect(void) { reg = 1; held = 0; return 0; } void vpad_disconnect(void) { reg = 0; } void vpad_release(void) { if (reg) held = 1; } s32 vpad_resume(void) { if (!reg || !held) return 0; held = 0; return 1; }
void vpad_hold(u32 ms) { (void)ms; } void vpad_repeat(u32 ms) { (void)ms; C(t_locked); } void vpad_update(const pad_state *s) { C(t_locked && reg && !held); lastp = *s; upd++; }
u64 k_peek(u64 a) { (void)a; return 0; } void k_poke(u64 a, u64 v) { (void)a; (void)v; } s32 k_call(int k, u64 a, u64 b, u64 c, u64 d) { (void)k; (void)a; (void)b; (void)c; (void)d; return 0; }
/* cellUsbd: device 5 is the dongle, 6 the cable */
static B ddon[] = { 18, 1, 0, 2, 0xe0, 1, 1, 64, 0x4e, 0x2c, 0x15, 1, 0, 2, 1, 2, 3, 1, 9, 2, 0, 0, 2, 1, 0, 0, 0,
	9, 4, 0, 0, 3, 0xe0, 1, 1, 0, 7, 5, 0x81, 3, 16, 0, 1, 7, 5, 2, 2, 64, 0, 0, 7, 5, 0x82, 2, 64, 0, 0, 9, 4, 1, 0, 2, 0xe0, 1, 1, 0, 7, 5, 3, 1, 0, 0, 1, 7, 5, 0x83, 1, 0, 0, 1, 0 };
static B dcab[] = { 18, 1, 0, 2, 0xff, 0x47, 0xd0, 64, 0x5e, 4, 0x12, 0xb, 0, 5, 1, 2, 3, 1, 9, 2, 0, 0, 1, 1, 0, 0, 0, 9, 4, 0, 0, 2, 0xff, 0x47, 0xd0, 0, 7, 5, 2, 3, 64, 0, 4, 7, 5, 0x82, 3, 64, 0, 4, 0 };
void *cellUsbdScanStaticDescriptor(s32 dev, void *st, u8 type) { B *b = dev == 5 ? ddon : dcab, *p = st ? (B *)st + *(B *)st : b; for (; *p; p += *p) if (!type || p[1] == type) return p; return 0; }
s32 cellUsbdRegisterExtraLdd(CellUsbdLddOps *o, u16 v, u16 p) { int i = v == 0x2c4e; lo[i] = o; lp[i] = p; return 0; }
s32 cellUsbdUnregisterExtraLdd(CellUsbdLddOps *o) { (void)o; return 0; }
s32 cellUsbdOpenPipe(s32 dev, usbEndpointDescriptor *e) { int i = npipe = npipe % 39 + 1; pp[i] = (Pipe){ 1, dev, e ? e->bEndpointAddress : 0, 0, 0, 0, 0 }; return i; }
s32 cellUsbdClosePipe(s32 i) { C(pp[i].open); pp[i].open = 0; return 0; }
static struct { opd32 *cb; void *arg; s32 r, l; } dq[64]; static unsigned dh_, dt_;
static void later(opd32 *cb, void *arg, s32 r, s32 l) { dq[dt_ % 64].cb = cb; dq[dt_ % 64].arg = arg; dq[dt_ % 64].r = r; dq[dt_++ % 64].l = l; }
static void call(opd32 *cb, s32 r, s32 l, void *arg) { C(!t_locked); ((usb_done_fn)(uintptr_t)cb)(r, l, arg); C(!t_locked); }
static int ctl_busy; static int cable_out;
s32 cellUsbdControlTransfer(s32 i, usbDeviceRequest *r, void *b, opd32 *cb, void *arg)
{
	C(pp[i].open && pp[i].ep == 0);
	if (r->bmRequestType == 0x20) { C(pp[i].dev == 5 && t_locked && !ctl_busy); if (sub_fail && !--sub_fail) return -1; q[qt % 256].acl = 0; q[qt % 256].len = r->wLength; memcpy(q[qt++ % 256].d, b, r->wLength); }
	later(cb, arg, 0, r->wLength); return 0;
}
static s32 xfer(int i, void *b, s32 l, opd32 *cb, void *arg)
{
	C(pp[i].open);
	if (pp[i].ep & 0x80) { C(!pp[i].cb); pp[i].cb = cb; pp[i].arg = arg; pp[i].buf = b; pp[i].len = l; return 0; }
	if (pp[i].dev == 5) { C(l <= 31); q[qt % 256].acl = 1; q[qt % 256].len = l; memcpy(q[qt++ % 256].d, b, l); if (++inflight > maxfl) maxfl = inflight; } else cable_out++;
	later(cb, arg, 0, l); return 0;
}
s32 cellUsbdBulkTransfer(s32 i, void *b, s32 l, opd32 *cb, void *arg) { C(pp[i].dev == 5 && (pp[i].ep & 0x7f) == 2); return xfer(i, b, l, cb, arg); }
s32 cellUsbdInterruptTransfer(s32 i, void *b, s32 l, opd32 *cb, void *arg) { C(pp[i].dev == 6 || pp[i].ep == 0x81); return xfer(i, b, l, cb, arg); }
static void deliver(int dev, int ep, const B *d, u32 l)
{
	for (int i = 1; i < 40; i++) if (pp[i].open && pp[i].dev == dev && pp[i].ep == ep) while (l && pp[i].cb) {
		opd32 *cb = pp[i].cb; u32 k = l < (u32)pp[i].len ? l : (u32)pp[i].len; memcpy(pp[i].buf, d, k); pp[i].cb = 0; d += k; l -= k; call(cb, 0, k, pp[i].arg); }
}
static void usb_in(int acl, const B *d, u32 l) { B c[2000]; memcpy(c, d, l); deliver(5, acl ? 0x82 : 0x81, c, l); }
static void done(void) { while (dh_ != dt_) { unsigned i = dh_++ % 64; call(dq[i].cb, dq[i].r, dq[i].l, dq[i].arg); } }
static void bt_step(void) { done(); usb_repeat(4); bt_work(4); C(!t_locked && !f_open); }
static s32 plug(int k) { int dev = k ? 5 : 6; s32 (*p)(s32) = (void *)(uintptr_t)lo[k]->probe, (*a)(s32) = (void *)(uintptr_t)lo[k]->attach; return p(dev) ? -1 : a(dev); }
/* cancelled reads come back after the detach callback has returned, as seen on the console */
static s32 unplug(int k) { int dev = k ? 5 : 6; Pipe old[40]; memcpy(old, pp, sizeof pp); s32 (*f)(s32) = (void *)(uintptr_t)lo[k]->detach; s32 r = f(dev);
	for (int i = 1; i < 40; i++) if (old[i].dev == dev && old[i].cb) { call(old[i].cb, 5, 0, old[i].arg); pp[i].cb = 0; } done(); C(!t_locked); if (k) { link_up = enc = scanning = connecting = 0; qh = qt; } return r; }
static void report(const B *r) { B p[19] = { 0x1b, 14, 0 }; memcpy(p + 3, r, 16); tx(4, p, 19); }
static const B rest[16] = { 0, 0x80, 0, 0x80, 0, 0x80, 0, 0x80 };

int main(int c, char **v)
{
	(void)v; verbose = c > 1; chunk = 64;
	memcpy(fw, "Realtech\x22\xd9\xc6\xdf\x02\x00\x01\x00\x02\x00", 18); { B h[12] = { 50, 0, 1000 & 255, 1000 >> 8, 40, 0, 0, 0, 100, 0, 0, 0 }; memcpy(fw + 18, h, 12); } for (int i = 40; i < 1100; i++) fw[i] = rand(); fwlen = 1100;
	C(usb_register() == 0 && lo[0] && lo[1] && lp[1] == 0x0115); fresh(); run(100);
	/* dongle, pairing, reports, rumble */
	C(plug(1) == 0 && plug(1) != 0); run(4000); C(gotlen == 1006 && !memcmp(got, fw + 100, 996)); C(ble_state() == BLE_READY && keylen == sizeof(ble_bond) && pad_owner() == PAD_BLUETOOTH && reg && !held);
	{ B r[16]; report(rest); C(upd == 1 && !lastp.buttons && !lastp.lx && !lastp.ly && !lastp.rx && !lastp.ry);
	static const struct { int at, bit; u32 b; } t[] = { {13,1,PAD_BTN_A}, {13,2,PAD_BTN_B}, {13,8,PAD_BTN_X}, {13,16,PAD_BTN_Y}, {13,64,PAD_BTN_LB}, {13,128,PAD_BTN_RB}, {14,4,PAD_BTN_VIEW}, {14,8,PAD_BTN_MENU}, {14,16,PAD_BTN_GUIDE}, {14,32,PAD_BTN_LS}, {14,64,PAD_BTN_RS}, {15,1,PAD_BTN_VIEW}, {12,1,PAD_BTN_UP}, {12,3,PAD_BTN_RIGHT}, {12,5,PAD_BTN_DOWN}, {12,7,PAD_BTN_LEFT}, {12,2,PAD_BTN_UP|PAD_BTN_RIGHT}, {12,6,PAD_BTN_DOWN|PAD_BTN_LEFT}, {12,9,0} };
	for (unsigned i = 0; i < sizeof t / sizeof *t; i++) { memcpy(r, rest, 16); r[t[i].at] = t[i].bit; report(r); C(lastp.buttons == t[i].b); }
	memcpy(r, rest, 16); r[0] = r[1] = 0; r[2] = r[3] = 0; r[4] = r[5] = r[6] = r[7] = 255; r[8] = 255; r[9] = 3; r[11] = 2; report(r); C(lastp.lx == -32768 && lastp.ly == 32767 && lastp.rx == 32767 && lastp.ry == -32767 && lastp.lt == 1023 && lastp.rt == 512); }
	C(pad_rumble(12, 34) == 0); run(20); C(out_strong == 12 && out_weak == 34 && !cable_out);
	/* off and on: no message for a short break, one for a long one */
	{ int k = notes; down(8); run(8); C(held && pad_owner() == PAD_NOBODY); run(1000); C(!held && pad_owner() == PAD_BLUETOOTH); run(20000); C(notes == k);
	silent_pad = 1; down(8); run(14000); C(notes == k); run(1200); C(notes == k + 1); silent_pad = 0; run(16000); C(pad_owner() == PAD_BLUETOOTH && notes == k + 2); }
	/* the cable has priority, afterwards Bluetooth goes on */
	C(plug(0) == 0); run(100); C(pad_owner() == PAD_CABLE && reg && !held); { int u = upd; report(rest); C(upd == u); B g[48] = { 0x20, 0, 1, 0x2c, 0x10 }; deliver(6, 0x82, g, 48); C(upd == u + 1 && lastp.buttons == PAD_BTN_A); int o = cable_out; run(8); C(pad_rumble(5, 5) == 0 && cable_out > o); run(8); }
	C(unplug(0) == 0); run(8); C(pad_owner() == PAD_BLUETOOTH && !held); { int u = upd; report(rest); C(upd == u + 1); }
	/* dongle pulled, put back with its memory lost: known controller, no new pairing */
	{ B k[64]; memcpy(k, keyfile, 64); C(unplug(1) == 0); run(100); C(held && pad_owner() == PAD_NOBODY && ble_state() == BLE_OFF); patched = 0; dl = gotlen = 0; C(plug(1) == 0); run(4000); C(ble_state() == BLE_READY && !memcmp(k, keyfile, 64) && gotlen == 1006); }
	/* a command that cannot be sent is noticed and tried again */
	unplug(1); run(8); patched = 0; dl = gotlen = 0; sub_fail = 5; plug(1); run(9000); C(ble_state() == BLE_READY);
	/* pulled at any moment, 400 times */
	for (int i = 0; i < 400; i++) { unplug(1); run(rand() % 40); patched = i & 1; dl = gotlen = 0; C(plug(1) == 0); run(rand() % 900); if (i % 7 == 0) { C(plug(0) == 0); run(rand() % 60); C(unplug(0) == 0); } if (i % 5 == 0) down(8); }
	run(8000); C(ble_state() == BLE_READY && pad_owner() == PAD_BLUETOOTH);
	/* plugin unloaded, cable and dongle in */
	C(plug(0) == 0); run(50); usb_unregister(); C(!reg && pad_owner() == PAD_NOBODY && ble_state() == BLE_OFF); { int o = 0; for (int i = 1; i < 40; i++) o += pp[i].open; C(o == 0); }
	C(!t_locked); printf("%d checks, %d failed\n", n, bad); return bad != 0;
}
