/* The Bluetooth LE driver against a made-up dongle and controller. */
#include "ble.h"
#include "p256.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef unsigned char B;
static int n, bad, verbose;
static int sc = 1, wrong_check, bad_point;           /* the controller knows Secure Connections */
static B pka[64], pkb[64], dh[32], na[16], nb[16], mackey[16], smpbuf[80]; static int smplen;
static int early;                        /* the keys overtake the event */
static int yes, no; static B yespar[14];   /* answers to a link layer timing request */
static int mute, answered;               /* no answer to the feature request */
static int slow;                         /* one packet per step */
#define C(x) do{n++;if(!(x)){bad++;printf("FAIL %d %s\n",__LINE__,#x);}}while(0)

/* what the driver sends, handled later as real hardware would */
static struct { int acl; u32 len; B d[300]; } q[256]; static unsigned qh, qt;
#ifdef BT_TEST
static void usb_in(int acl, const B *d, u32 l); static void bt_step(void);
#define ble_tick(ms) bt_step()
#endif
static int states[16], nrep, nbat, bonds, chunk; static B lastrep[64]; static ble_bond saved;
/* dongle */
static int patched, no_reply, silent_pad, fail_dl, dl, scanning, connecting, link_up, enc, bufs = 3, inflight, maxfl, refuse_enc, cancel;
static B fw[2000], cfg[6] = { 1, 2, 3, 4, 5, 6 }, got[3000]; static u32 fwlen, gotlen;
/* controller */
static int pairmode = 1, pad_bond, wrong_conf, refuse_pair, out_strong = -1, out_weak, cccd_on, wrote_other, foreign;
static B paddr[6] = { 1, 2, 3, 4, 5, 6 }, me[6] = { 9, 8, 7, 6, 5, 4 }, preq[7], pres[7] = { 2, 3, 0, 1, 16, 0, 3 }, mconf[16], srand_[16], stk[16], ltk[16];

#ifndef BT_TEST
s32 ble_out_command(const u8 *d, u32 l) { q[qt % 256].acl = 0; q[qt % 256].len = l; memcpy(q[qt++ % 256].d, d, l); return 0; }
s32 ble_out_acl(const u8 *d, u32 l) { q[qt % 256].acl = 1; q[qt % 256].len = l; memcpy(q[qt++ % 256].d, d, l); if (++inflight > maxfl) maxfl = inflight; return 0; }
u32 ble_firmware(u32 c, u32 o, u8 *b, u32 l) { u32 t = c ? 6 : fwlen; const B *s = c ? cfg : fw; if (o >= t) return 0; if (l > t - o) l = t - o; memcpy(b, s + o, l); return l; }
void ble_on_state(s32 s) { states[s]++; }
void ble_on_bond(const ble_bond *b) { bonds++; saved = *b; }
void ble_on_report(const u8 *d, u32 l) { nrep++; memcpy(lastrep, d, l < 64 ? l : 64); }
void ble_on_battery(u8 p) { nbat = p; }
void ble_log(const char *f, ...) { va_list a; if (!verbose) return; va_start(a, f); vprintf(f, a); va_end(a); puts(""); }

#endif
static void feed(void (*f)(const u8 *, u32), const B *d, u32 l) { u32 k; 
#ifdef BT_TEST
	usb_in(f == ble_rx_acl, d, l); return;
#endif
	for (; l; d += k, l -= k) { k = l < (u32)chunk ? l : (u32)chunk; B *c = malloc(k); memcpy(c, d, k); f(c, k); free(c); } }
static void ev(int code, const B *d, int l) { B e[260]; e[0] = code; e[1] = l; memcpy(e + 2, d, l); feed(ble_rx_event, e, l + 2); }
static void cc(int op, int st, const B *d, int l) { B e[80] = { 1, op, op >> 8, st }; memcpy(e + 4, d, l); ev(0x0e, e, 4 + l); }
static void cs(int op, int st) { B e[4] = { st, 1, op, op >> 8 }; ev(0x0f, e, 4); }
static void tx(int cid, const B *d, int l)
{	/* in two pieces if longer than 27, as a controller without long packets does */
	B p[200] = { 0x40, 0x20, 0, 0, l, 0, cid, 0 }; int t = l + 4, a = t > 27 ? 27 : t; B c[200];
	memcpy(p + 8, d, l); p[2] = a; memcpy(c, p + 4 + a, t - a); feed(ble_rx_acl, p, 4 + a);
	if (t > a) { p[1] = 0x10; p[2] = t - a; memcpy(p + 4, c, t - a); feed(ble_rx_acl, p, 4 + t - a); }
}
/* handles: 1 service, 2/3 name, 5/6/7 battery, 10 HID, 11/12 info, 13/14/15/16 input 1, 17/18/19 output 3, 20/21 other */
static const struct { int decl, val, props, uuid; } ch[] = { {2,3,2,0x2a00}, {5,6,0x12,0x2a19}, {11,12,2,0x2a4a}, {13,14,0x12,0x2a4d}, {17,18,0x0e,0x2a4d}, {20,21,2,0x2a4b} };
static const struct { int h, uuid; } ds[] = { {6,0x2a19}, {7,0x2902}, {10,0x2800}, {11,0x2803}, {12,0x2a4a}, {13,0x2803}, {14,0x2a4d}, {15,0x2902}, {16,0x2908}, {17,0x2803}, {18,0x2a4d}, {19,0x2908}, {20,0x2803}, {21,0x2a4b} };
static void err(int op, int h, int e) { B r[5] = { 1, op, h, h >> 8, e }; tx(4, r, 5); }
static void pad_att(const B *d, int l)
{
	int h = l >= 3 ? d[1] | d[2] << 8 : 0, i, k = 2; B r[64];
	C(enc || slow);
	if (d[0] == 2) { B a[3] = { 3, 0xf7, 0 }; tx(4, a, 3); }
	else if (d[0] == 8) { r[0] = 9; r[1] = 7; for (i = 0; i < 6 && k + 7 <= 23; i++) if (ch[i].decl >= h) { B e[7] = { ch[i].decl, 0, ch[i].props, ch[i].val, 0, ch[i].uuid, ch[i].uuid >> 8 }; memcpy(r + k, e, 7); k += 7; } if (k > 2) tx(4, r, k); else err(8, h, 0x0a); }
	else if (d[0] == 4) { r[0] = 5; r[1] = 1; for (i = 0; i < 14 && k + 4 <= 63; i++) if (ds[i].h >= h) { B e[4] = { ds[i].h, 0, ds[i].uuid, ds[i].uuid >> 8 }; memcpy(r + k, e, 4); k += 4; } if (k > 2) tx(4, r, k); else err(4, h, 0x0a); }
	else if (d[0] == 0x0a) { C(h == 16 || h == 19); r[0] = 0x0b; r[1] = h == 16 ? 1 : 3; r[2] = h == 16 ? 1 : 2; tx(4, r, 3); }
	else if (d[0] == 0x12) { if (h == 15 || h == 7) cccd_on |= h == 15 ? 1 : 2; else wrote_other++; r[0] = 0x13; tx(4, r, 1); }
	else if (d[0] == 0x52) { C(h == 18 && l == 11 && d[3] == 3); out_strong = d[6]; out_weak = d[7]; }
	else if (d[0] != 3 && d[0] != 1) wrote_other++;
}
static void pad_smp(const B *d, int l)
{
	B p[17], a1[7] = { 0 }, a2[7] = { 0 }; int i; static const B z16[16];
	memcpy(a1, me, 6); memcpy(a2, paddr, 6); pres[3] = sc ? 9 : 1;
	if (sc && d[0] == 0x0c) { B k[65] = { 0x0c }; C(l == 65); memcpy(pka, d + 1, 64); static B priv[32]; if (!priv[0]) { for (i = 0; i < 32; i++) priv[i] = 1 + rand() % 100; p256_public(priv, pkb); } C(p256_shared(priv, pka, dh) == 0); memcpy(k + 1, pkb, 64); if (bad_point) k[40] ^= 1; tx(6, k, 65); if (bad_point) return;
		for (i = 0; i < 16; i++) nb[i] = rand(); p[0] = 3; ble_f4(pkb, pka, nb, 0, p + 1); if (wrong_conf) p[3] ^= 1; tx(6, p, 17); return; }
	if (sc && d[0] == 4) { memcpy(na, d + 1, 16); p[0] = 4; memcpy(p + 1, nb, 16); tx(6, p, 17); return; }
	if (sc && d[0] == 0x0d) { ble_f5(dh, na, nb, a1, a2, mackey, ltk); ble_f6(mackey, na, nb, z16, preq + 1, a1, a2, p); C(l == 17 && !memcmp(p, d + 1, 16));
		p[0] = 0x0d; ble_f6(mackey, nb, na, z16, pres + 1, a2, a1, p + 1); if (wrong_check) p[9] ^= 4; memcpy(stk, ltk, 16); tx(6, p, 17); return; }
	if (d[0] == 1) { C(l == 7 && pairmode); memcpy(preq, d, 7); if (refuse_pair) { B f[2] = { 5, 5 }; tx(6, f, 2); } else tx(6, pres, 7); }
	else if (d[0] == 3) { memcpy(mconf, d + 1, 16); for (i = 0; i < 16; i++) srand_[i] = rand(); p[0] = 3; ble_c1(srand_, preq, pres, 0, me, 0, paddr, p + 1); if (wrong_conf) p[3] ^= 1; tx(6, p, 17); }
	else if (d[0] == 4) { ble_c1(d + 1, preq, pres, 0, me, 0, paddr, p); C(!memcmp(p, mconf, 16)); ble_s1(srand_, d + 1, stk); p[0] = 4; memcpy(p + 1, srand_, 16); tx(6, p, 17); }
	else C(0);
}
static void down(int why) { B e[4] = { 0, 0x40, 0, why }; link_up = enc = 0; ev(5, e, 4); }
static void dongle(const B *d, int l)
{
	int op = d[0] | d[1] << 8; const B *a = d + 3; B r[40] = { 0 };
	C(l == 3 + d[2]);
	if (no_reply) return;
	switch (op) {
	case 0x0c03: if (!patched) dl = gotlen = 0; scanning = connecting = link_up = enc = 0; cc(op, 0, r, 0); break;
	case 0x1001: r[1] = 0x0b; r[4] = foreign ? 0x0a : 0x5d; r[6] = patched ? 0x22 : 0x61; r[7] = patched ? 0xd9 : 0x87; cc(op, 0, r, 8); break;
	case 0xfc6d: r[0] = 1; cc(op, 0, r, 1); break;
	case 0xfc20: C((a[0] & 0x7f) == (dl > 0x7f ? (dl - 1) % 0x7f + 1 : dl)); dl++; memcpy(got + gotlen, a + 1, l - 4); gotlen += l - 4; if (a[0] & 0x80) patched = 1; { int f = fail_dl && dl == 3; if (f) fail_dl = patched = 0; cc(op, f, a, 1); } break;
	case 0x1009: cc(op, 0, me, 6); break;
	case 0x2002: r[0] = 251; r[2] = bufs; cc(op, 0, r, 3); break;
	case 0x200c: scanning = a[0]; cc(op, 0, r, 0); break;
	case 0x200d: C(!scanning && !memcmp(a + 6, paddr, 6)); connecting = 1; cs(op, 0); break;
	case 0x200e: connecting = 0; cancel++; cc(op, 0, r, 0); { B e[19] = { 1, 2 }; ev(0x3e, e, 19); } break;
	case 0x2018: for (int i = 0; i < 8; i++) r[i] = rand(); cc(op, 0, r, 8); break;
	case 0x2019: C(answered || mute); cs(op, 0); { B e[4] = { 0, 0x40, 0, 1 }; static const B z[10];
		if (sc && !pairmode) { if (!pad_bond) { e[0] = 6; e[3] = 0; } else { C(slow || !memcmp(a + 2, z, 10) && !memcmp(a + 12, ltk, 16)); enc = 1; } ev(8, e, 4); }
		else if (sc) { C(slow || !memcmp(a + 2, z, 10) && !memcmp(a + 12, ltk, 16)); enc = 1; if (!early) ev(8, e, 4); B s[17] = { 8 }, t[8] = { 9, 0 }; memcpy(t + 2, paddr, 6); tx(6, s, 17); tx(6, t, 8); if (early) ev(8, e, 4); pad_bond = 1; pairmode = 0; }
		else if (memcmp(a + 2, z, 10) == 0) { C(slow || !memcmp(a + 12, stk, 16)); enc = 1; if (!early) ev(8, e, 4);
			B k[17] = { 6 }, m[11] = { 7, 0x12, 0x34, 1, 2, 3, 4, 5, 6, 7, 8 }, s[17] = { 8 }, t[8] = { 9, 0 };
			for (int i = 0; i < 16; i++) k[i + 1] = ltk[i] = rand(); memcpy(t + 2, paddr, 6);
			tx(6, k, 17); tx(6, m, 11); tx(6, s, 17); tx(6, t, 8); if (early) ev(8, e, 4); pad_bond = 1; pairmode = 0; }
		else if (!pad_bond || refuse_enc) { e[0] = 6; e[3] = 0; ev(8, e, 4); }
		else { C(a[2] == 1 && a[9] == 8 && a[10] == 0x12 && !memcmp(a + 12, ltk, 16)); enc = 1; ev(8, e, 4); } } break;
	case 0x2016: cs(op, 0); answered = !mute; if (!mute) { B e[12] = { 4, 0, 0x40, 0, 1 }; ev(0x3e, e, 12); } break;
	case 0x0406: cs(op, 0); down(0x16); break;
	case 0x2013: cs(op, 0); break;
	case 0x2020: C(l == 17); yes++; memcpy(yespar, a, 14); cc(op, 0, r, 2); break;
	case 0x2021: C(l == 6 && a[2] == 0x3b); no++; cc(op, 0, r, 2); break;
	default: cc(op, 0, r, 0);
	}
}
static void adv(int kind, const B *addr, const B *d, int l) { B e[60] = { 2, 1, kind, 0 }; memcpy(e + 4, addr, 6); e[10] = l; memcpy(e + 11, d, l); e[11 + l] = 0xc0; if (scanning) ev(0x3e, e, 12 + l); }
static const B pairing_adv[] = { 2, 1, 6, 3, 0x19, 0xc4, 3, 3, 3, 0x12, 0x18, 4, 0xff, 6, 0, 3 }, normal_adv[] = { 2, 1, 4, 3, 0x19, 0xc4, 3, 3, 3, 0x12, 0x18, 4, 0xff, 6, 0, 3 };
static void run(int ms)
{
	for (; ms > 0; ms -= 4) {
		while (qh != qt) {
			unsigned i = qh++ % 256; B *d = malloc(q[i].len); int l = q[i].len, acl = q[i].acl; memcpy(d, q[i].d, l);
			if (!acl) dongle(d, l);
			else if (link_up) { B e[5] = { 1, 0x40, 0, 1, 0 }; inflight--; ev(0x13, e, 5); C((d[2] | d[3] << 8) == l - 4 && l <= 31); if (!(d[1] & 0x10)) smplen = 0; if (smplen + l - 4 <= 80) { memcpy(smpbuf + smplen, d + 4, l - 4); smplen += l - 4; } int cid = smpbuf[2], full = smplen >= 4 && smplen == smpbuf[0] + 4;
				if (!silent_pad && full) { B *m = malloc(smplen - 4); memcpy(m, smpbuf + 4, smplen - 4); if (cid == 4) pad_att(m, smplen - 4); else if (cid == 6) pad_smp(m, smplen - 4); free(m); } }
			free(d);
			if (slow) break;
		}
		if (!link_up) inflight = 0;
		static unsigned clk; if (++clk % 10 == 0) { adv(0, paddr, pairmode ? pairing_adv : normal_adv, 16);
			if (connecting && !silent_pad) { B e[19] = { 1, 0, 0x40, 0, 0, 0 }; memcpy(e + 6, paddr, 6); e[12] = 6; connecting = 0; link_up = 1; ev(0x3e, e, 19); } }
		ble_tick(4);
	}
}
static void fresh(void) { qh = qt = 0; patched = no_reply = silent_pad = fail_dl = dl = scanning = connecting = link_up = enc = inflight = maxfl = refuse_enc = cancel = 0; gotlen = 0; pairmode = 1; pad_bond = wrong_conf = refuse_pair = foreign = 0; bufs = 3; cccd_on = nrep = bonds = wrote_other = 0; out_strong = -1; memset(states, 0, sizeof states); memset(&saved, 0, sizeof saved); }
static void hx(const char *s, B *o, int l) { for (int i = 0; i < l; i++) { unsigned v; sscanf(s + 2 * i, "%2x", &v); o[l - 1 - i] = v; } }
#ifndef BT_TEST
static B rep1[16] = { 0, 0x80, 1, 0x80, 2, 0x80, 3, 0x80, 0xff, 3, 0, 0, 0, 1, 0, 0 };
static void input(int l) { B p[40] = { 0x1b, 14, 0 }; memcpy(p + 3, rep1, 16); tx(4, p, 3 + l); }

int main(int c, char **v)
{
	B a[16], k[16], o[16], w[16]; (void)v; verbose = c > 1;
	/* FIPS-197 C.1; Core Vol 3 Part H 2.2.3 and 2.2.4 */
	hx("000102030405060708090a0b0c0d0e0f", k, 16); hx("00112233445566778899aabbccddeeff", a, 16); hx("69c4e0d86a7b0430d8cdb78070b4c55a", w, 16); ble_aes(k, a, o); C(!memcmp(o, w, 16));
	{ B r[16], q1[7], q2[7], ia[6], ra[6]; hx("5783d52156ad6f0e6388274ec6702ee0", r, 16); hx("07071000000101", q1, 7); hx("05000800000302", q2, 7); hx("a1a2a3a4a5a6", ia, 6); hx("b1b2b3b4b5b6", ra, 6); hx("1e1e3fef878988ead2a74dc5bef13b86", w, 16); ble_c1(r, q1, q2, 1, ia, 0, ra, o); C(!memcmp(o, w, 16)); }
	hx("000f0e0d0c0b0a091122334455667788", a, 16); hx("010203040506070899aabbccddeeff00", k, 16); hx("9a1fe1f0e8b0f49b5b4216ae796da062", w, 16); ble_s1(a, k, o); C(!memcmp(o, w, 16));

	/* Core Vol 3 Part H appendix D.2 to D.4 */
	{ B u[32], w32[32], x[16], n1[16], n2[16], a1[7], a2[7], mk[16], lt[16], io[3];
	hx("20b003d2f297be2c5e2c83a7e9f9a5b9eff49111acf4fddbcc0301480e359de6", u, 32); hx("55188b3d32f6bb9a900afcfbeed4e72a59cb9ac2f19d7cfb6b4fdd49f47fc5fd", w32, 32); hx("d5cb8454d177733effffb2ec712baeab", x, 16); hx("f2c916f107a9bd1cf1eda1bea974872d", w, 16); ble_f4(u, w32, x, 0, o); C(!memcmp(o, w, 16));
	hx("ec0234a357c8ad05341010a60a397d9b99796b13b4f866f1868d34f373bfa698", w32, 32); memcpy(n1, x, 16); hx("a6e8e7cc25a75f6e216583f7ff3dc4cf", n2, 16); hx("0056123737bfce", a1, 7); hx("00a713702dcfc1", a2, 7);
	ble_f5(w32, n1, n2, a1, a2, mk, lt); hx("2965f176a1084a02fd3f6a20ce636e20", w, 16); C(!memcmp(mk, w, 16)); hx("6986791169d7cd23980522b594750a38", w, 16); C(!memcmp(lt, w, 16));
	hx("12a3343bb453bb5408da42d20c2d0fc8", x, 16); hx("010102", io, 3); hx("e3c473989cd0e8c5d26c0b09da958f61", w, 16); ble_f6(mk, n1, n2, x, io, a1, a2, o); C(!memcmp(o, w, 16)); }

	/* a firmware file with patches for rom 0 and rom 1 */
	memcpy(fw, "Realtech\x22\xd9\xc6\xdf\x02\x00\x01\x00\x02\x00", 18); { int off0 = 40, len0 = 50, off1 = 100, len1 = 1000; B h[12] = { len0, 0, len1 & 255, len1 >> 8, off0, 0, 0, 0, off1, 0, 0, 0 }; memcpy(fw + 18, h, 12); for (int i = 40; i < 1100; i++) fw[i] = rand(); fwlen = 1100;
	for (int pass = 0; pass < 6; pass++) {
		sc = pass >= 3; early = pass % 3 == 2; chunk = pass % 3 == 0 ? 16 : pass % 3 == 1 ? 1 : 64; fresh(); bufs = pass % 3 == 1 ? 1 : 3;
		ble_start(0); run(4000);
		C(gotlen == 1006 && !memcmp(got, fw + 100, 996) && !memcmp(got + 996, "\x22\xd9\xc6\xdf", 4) && !memcmp(got + 1000, cfg, 6) && dl == 4);
		C(ble_state() == BLE_READY && bonds == 1 && saved.valid && !memcmp(saved.ltk, ltk, 16) && !memcmp(saved.addr, paddr, 6)); C(cccd_on == 3 && !wrote_other && maxfl <= bufs);
		input(16); C(nrep == 1 && !memcmp(lastrep, rep1, 16)); { B p[4] = { 0x1b, 6, 0, 98 }; tx(4, p, 4); C(nbat == 98 && nrep == 1); }
		C(ble_rumble(30, 40) == 0); run(20); C(out_strong == 30 && out_weak == 40);
		/* asks for other timing: accepted and passed to the dongle */
		{ B p[12] = { 0x12, 7, 8, 0, 6, 0, 6, 0, 0, 0, 0x2c, 1 }; tx(5, p, 12); unsigned i = qt; int s = 0; for (unsigned j = qh; j != i; j++) s |= !q[j % 256].acl && q[j % 256].d[0] == 0x13 && q[j % 256].d[1] == 0x20; C(s); } run(20);
		/* the same one layer below: always answered */
		{ B e[11] = { 6, 0x40, 0, 6, 0, 12, 0, 0, 0, 0x2c, 1 }; int y = yes, k = no; ev(0x3e, e, 11); run(20); C(yes == y + 1 && !memcmp(yespar, e + 1, 10)); e[3] = 2; ev(0x3e, e, 11); run(20); C(no == k + 1 && yes == y + 1); e[3] = 6; e[1] = 0x41; ev(0x3e, e, 11); run(20); C(yes == y + 1 && no == k + 1); }
		/* switched off, switched on: back without pairing */
		down(8); C(ble_state() == BLE_SCAN); C(ble_rumble(1, 1) != 0); run(1000); C(ble_state() == BLE_READY && bonds == 1);
	} }
	/* after a restart of the console: known controller, firmware needed or not */
	ble_bond keep = saved; ble_stop(); C(ble_state() == BLE_OFF); fresh(); pad_bond = 1; pairmode = 0; ble_start(&keep); run(3000); C(ble_state() == BLE_READY && dl == 4 && bonds == 0);
	fresh(); patched = 1; pad_bond = 1; pairmode = 0; ble_start(&keep); run(3000); C(ble_state() == BLE_READY && dl == 0);
	fresh(); foreign = 1; ble_start(0); run(3000); C(ble_state() == BLE_READY && dl == 0);
	/* the controller forgot us: the key is dropped, then paired again once it is in pairing mode */
	fresh(); patched = 1; pairmode = 0; ble_start(&keep); run(1000); C(ble_state() == BLE_SCAN && bonds == 1 && !saved.valid); run(2000); C(bonds == 1); pairmode = 1; run(2000); C(ble_state() == BLE_READY && saved.valid);
	/* no answer to the feature request: goes on after a second */
	fresh(); patched = 1; mute = 1; ble_start(0); run(900); C(ble_state() == BLE_SECURE); run(1500); C(ble_state() == BLE_READY); mute = 0;
	/* somebody else's controller, only switched on: left alone */
	fresh(); patched = 1; pairmode = 0; ble_start(0); run(5000); C(ble_state() == BLE_SCAN && !states[BLE_CONNECT]);
	/* wrong check value, refusal: never ready, keeps looking */
	fresh(); patched = 1; wrong_conf = 1; ble_start(0); run(3000); C(!states[BLE_READY] && !bonds && !enc); fresh(); patched = 1; refuse_pair = 1; ble_start(0); run(3000); C(!states[BLE_READY] && !bonds); refuse_pair = 0; run(2000); C(ble_state() == BLE_READY);
	fresh(); patched = 1; wrong_check = 1; ble_start(0); run(3000); C(!states[BLE_READY] && !bonds && !enc); wrong_check = 0;
	fresh(); patched = 1; bad_point = 1; ble_start(0); run(3000); C(!states[BLE_READY] && !bonds && !enc); bad_point = 0;
	/* it vanishes while connecting: cancelled, then found again */
	fresh(); patched = 1; silent_pad = 1; ble_start(0); run(14000); C(cancel == 1); silent_pad = 0; run(14000); C(ble_state() == BLE_READY);
	/* the dongle is dead, or refuses the firmware: it gives up in the end */
	fresh(); no_reply = 1; ble_start(0); run(60000); C(ble_state() == BLE_FAILED); fresh(); fwlen = 0; ble_start(0); run(1000); C(ble_state() == BLE_FAILED); fwlen = 1100; fresh(); fail_dl = 1; ble_start(0); run(5000); C(ble_state() == BLE_READY);
	/* garbage in every state */
	chunk = 64;
	int hit[16] = { 0 }; slow = 1;
	for (int i = 0; i < 300000; i++) {
		hit[ble_state()]++;
		if (i % 40 == 0) { sc = (i / 40) & 1; fresh(); patched = 1; ble_start(i & 64 ? &keep : 0); for (int j = rand() % 90; j--;) run(4); }
		B g[80]; int l = 1 + rand() % 70; for (int j = 0; j < l; j++) g[j] = rand();
		switch (rand() % 5) {
		case 0: { static const B codes[] = { 5, 8, 0x0e, 0x0f, 0x13, 0x30, 0x3e, 0x3e }; if (rand() & 1) { g[0] = rand() % 4; g[1] = 0x40; g[2] = 0; } ev(codes[rand() % 8], g, l); break; }
		case 1: feed(ble_rx_event, g, l); { B z[260] = { 0 }; feed(ble_rx_event, z, 258); } break;
		case 2: { static const B ops[] = { 1, 3, 5, 9, 0x0b, 0x13, 0x1b, 0x1d, 2, 8 }; g[0] = ops[rand() % 10]; if (rand() & 1) g[1] = 1 + rand() % 7; tx(4, g, l > 60 ? 60 : l); break; }
		case 3: g[0] = rand() % 12; tx(6, g, l > 20 ? 17 : l); break;
		default: g[0] = 0x40; g[1] = rand() & 0x30; g[2] = l - 1; g[3] = 0; feed(ble_rx_acl, g, l);
		}
		if (rand() % 4 == 0) run(4); else ble_tick(4);
	}
	for (int i = BLE_BOOT; i <= BLE_READY; i++) C(hit[i] > 500);
	if (verbose) for (int i = 0; i < 9; i++) printf("garbage in state %d: %d\n", i, hit[i]);
	printf("%d checks, %d failed\n", n, bad); return bad != 0;
}
#endif
