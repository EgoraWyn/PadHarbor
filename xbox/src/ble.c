/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * ble.c - Bluetooth LE host, only what one Xbox controller needs: see ble.h.
 *
 * Numbers in comments are sections of the Bluetooth Core Specification 5.x.
 * Firmware download as Linux drivers/bluetooth/btrtl.c does it.
 * Pairing (Vol 3 Part H) is "Just Works" with LE Secure Connections.  The
 * elliptic curve part is p256.c: an RTL8761BU offers to do it, but the controller
 * refused the result and the dongle then stopped answering.  An Xbox controller also accepts the older LE
 * legacy pairing, but then does not come back: it goes silent as soon as the
 * stored key is used.  Legacy stays for controllers without the newer one.
 */
#include <string.h>
#include "ble.h"
#include "p256.h"

/* ---- small helpers ------------------------------------------------------- */

static u16 g16(const u8 *p) { return (u16)(p[0] | (p[1] << 8)); }
static u32 g32(const u8 *p) { return g16(p) | ((u32)g16(p + 2) << 16); }
static void p16(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }

/* ---- AES-128, encryption only --------------------------------------------- */

static u8 xt(u8 x) { return (u8)((x << 1) ^ ((x & 0x80) ? 0x1b : 0)); }

static u8 sbox[256];

static void make_sbox(void)
{
	u8 p = 1, q = 1;

	do {                             /* p runs through all values, q = 1 / p */
		p = (u8)(p ^ xt(p));
		q ^= (u8)(q << 1);
		q ^= (u8)(q << 2);
		q ^= (u8)(q << 4);
		if (q & 0x80)
			q ^= 0x09;
		sbox[p] = (u8)(0x63 ^ q ^ (u8)(q << 1 | q >> 7) ^ (u8)(q << 2 | q >> 6) ^
		               (u8)(q << 3 | q >> 5) ^ (u8)(q << 4 | q >> 4));
	} while (p != 1);
	sbox[0] = 0x63;
}

/* most significant byte first, as FIPS-197 writes it */
static void aes(const u8 key[16], const u8 in[16], u8 out[16])
{
	u8 k[16], s[16], t[16], rc = 1, a;
	u32 i, r;

	if (!sbox[0])
		make_sbox();
	for (i = 0; i < 16; i++) {
		k[i] = key[i];
		s[i] = (u8)(in[i] ^ k[i]);
	}
	for (r = 1; r <= 10; r++) {
		for (i = 0; i < 16; i++)         /* SubBytes and ShiftRows */
			t[i] = sbox[s[(i + 4 * (i & 3)) & 15]];
		for (i = 0; i < 16; i += 4) {
			a = (u8)(t[i] ^ t[i + 1] ^ t[i + 2] ^ t[i + 3]);
			if (r == 10)
				memcpy(s + i, t + i, 4);
			else {
				s[i]     = (u8)(t[i]     ^ a ^ xt((u8)(t[i] ^ t[i + 1])));
				s[i + 1] = (u8)(t[i + 1] ^ a ^ xt((u8)(t[i + 1] ^ t[i + 2])));
				s[i + 2] = (u8)(t[i + 2] ^ a ^ xt((u8)(t[i + 2] ^ t[i + 3])));
				s[i + 3] = (u8)(t[i + 3] ^ a ^ xt((u8)(t[i + 3] ^ t[i])));
			}
		}
		k[0] ^= (u8)(sbox[k[13]] ^ rc);
		k[1] ^= sbox[k[14]];
		k[2] ^= sbox[k[15]];
		k[3] ^= sbox[k[12]];
		for (i = 4; i < 16; i++)
			k[i] ^= k[i - 4];
		rc = xt(rc);
		for (i = 0; i < 16; i++)
			s[i] ^= k[i];
	}
	memcpy(out, s, 16);
}

static void turn(u8 *out, const u8 *in, u32 n)
{
	u32 i;

	for (i = 0; i < n; i++)
		out[i] = in[n - 1 - i];
}

void ble_aes(const u8 key[16], const u8 in[16], u8 out[16])
{
	u8 k[16], d[16], o[16];

	turn(k, key, 16);
	turn(d, in, 16);
	aes(k, d, o);
	turn(out, o, 16);
}

/* RFC 4493, most significant byte first */
static void cmac(const u8 key[16], const u8 *m, u32 len, u8 out[16])
{
	u8 sub[16] = { 0 }, x[16] = { 0 };
	u32 i, k, carry, full;

	aes(key, sub, sub);
	full = len && len % 16 == 0;
	for (k = 0; k < (full ? 1u : 2u); k++) {
		carry = sub[0] >> 7;
		for (i = 0; i < 15; i++)
			sub[i] = (u8)(sub[i] << 1 | sub[i + 1] >> 7);
		sub[15] = (u8)(sub[15] << 1 ^ (carry ? 0x87 : 0));
	}
	for (; len > 16; len -= 16, m += 16) {
		for (i = 0; i < 16; i++)
			x[i] ^= m[i];
		aes(key, x, x);
	}
	for (i = 0; i < 16; i++)
		x[i] ^= (u8)((i < len ? m[i] : i == len ? 0x80 : 0) ^ sub[i]);
	aes(key, x, out);
}

/* 2.2.6 to 2.2.8.  Arguments and results least significant byte first; an
   address is 7 bytes, the type last. */
void ble_f4(const u8 u[32], const u8 v[32], const u8 x[16], u8 z, u8 out[16])
{
	u8 m[65], k[16], o[16];

	turn(m, u, 32);
	turn(m + 32, v, 32);
	m[64] = z;
	turn(k, x, 16);
	cmac(k, m, 65, o);
	turn(out, o, 16);
}

void ble_f5(const u8 w[32], const u8 n1[16], const u8 n2[16], const u8 a1[7], const u8 a2[7],
            u8 mackey[16], u8 ltk[16])
{
	static const u8 salt[16] = { 0x6c, 0x88, 0x83, 0x91, 0xaa, 0xf5, 0xa5, 0x38,
	                             0x60, 0x37, 0x0b, 0xdb, 0x5a, 0x60, 0x83, 0xbe };
	u8 m[53] = { 0, 0x62, 0x74, 0x6c, 0x65 }, d[32], t[16], o[16];

	turn(d, w, 32);
	cmac(salt, d, 32, t);
	turn(m + 5, n1, 16);
	turn(m + 21, n2, 16);
	turn(m + 37, a1, 7);
	turn(m + 44, a2, 7);
	m[51] = 1;
	cmac(t, m, 53, o);
	turn(mackey, o, 16);
	m[0] = 1;
	cmac(t, m, 53, o);
	turn(ltk, o, 16);
}

void ble_f6(const u8 w[16], const u8 n1[16], const u8 n2[16], const u8 rr[16], const u8 io[3],
            const u8 a1[7], const u8 a2[7], u8 out[16])
{
	u8 m[65], k[16], o[16];

	turn(m, n1, 16);
	turn(m + 16, n2, 16);
	turn(m + 32, rr, 16);
	turn(m + 48, io, 3);
	turn(m + 51, a1, 7);
	turn(m + 58, a2, 7);
	turn(k, w, 16);
	cmac(k, m, 65, o);
	turn(out, o, 16);
}

static const u8 zero_key[16];                    /* Just Works: the temporary key is 0 */

/* Vol 3 Part H 2.2.3, 2.2.4; all values least significant byte first */
void ble_c1(const u8 r[16], const u8 preq[7], const u8 pres[7], u8 iat, const u8 ia[6],
            u8 rat, const u8 ra[6], u8 out[16])
{
	u8 p[16];
	u32 i;

	p[0] = iat;
	p[1] = rat;
	memcpy(p + 2, preq, 7);
	memcpy(p + 9, pres, 7);
	for (i = 0; i < 16; i++)
		p[i] ^= r[i];
	ble_aes(zero_key, p, out);
	memcpy(p, ra, 6);
	memcpy(p + 6, ia, 6);
	memset(p + 12, 0, 4);
	for (i = 0; i < 16; i++)
		p[i] ^= out[i];
	ble_aes(zero_key, p, out);
}

void ble_s1(const u8 srand[16], const u8 mrand[16], u8 out[16])
{
	u8 r[16];

	memcpy(r, mrand, 8);
	memcpy(r + 8, srand, 8);
	ble_aes(zero_key, r, out);
}

/* ---- state ----------------------------------------------------------------- */

#define OP_DISCONNECT     0x0406
#define OP_EVENT_MASK     0x0c01
#define OP_RESET          0x0c03
#define OP_LE_HOST        0x0c6d
#define OP_VERSION        0x1001
#define OP_ADDRESS        0x1009
#define OP_LE_EVENT_MASK  0x2001
#define OP_LE_BUFFERS     0x2002
#define OP_LE_SCAN_PARAM  0x200b
#define OP_LE_SCAN        0x200c
#define OP_LE_CONNECT     0x200d
#define OP_LE_CANCEL      0x200e
#define OP_LE_UPDATE      0x2013
#define OP_LE_FEATURES    0x2016
#define OP_LE_RAND        0x2018
#define OP_LE_ENCRYPT     0x2019
#define OP_LE_PARAM_YES   0x2020
#define OP_LE_PARAM_NO    0x2021
#define OP_LE_PHY         0x2031
#define OP_RTL_DOWNLOAD   0xfc20
#define OP_RTL_ROM        0xfc6d

#define CID_ATT 4
#define CID_SIGNAL 5
#define CID_SMP 6

#define RTL_SUBVER   0x8761           /* before the firmware is loaded */
#define RTL_CHUNK    252
#define CMDQ         8
#define RANDOMS      6                /* 8 bytes each: 16 for the check, 32 for the key */
#define ACLQ         12
#define FRAGMENT     27               /* every LE controller takes this much */
#define RX_MTU       64
#define MAX_REPORTS  8
#define MAX_SEEN     6
#define CMD_TIMEOUT  4000
#define STEP_TIMEOUT 12000            /* connecting, pairing, discovery */
#define MAX_RESTARTS 5
#define FEATURE_WAIT 1000

typedef struct { u8 len, d[68]; } packet;
typedef struct { u16 decl, value, end, cccd, ref; u8 props, id, type; } report;
typedef struct { u8 type, addr[6], used, flags, xbox, hid, conn; } seen;

static struct {
	s32 state;
	u32 state_ms, restarts;

	/* commands: one at a time */
	packet cq[CMDQ];
	u32 chead, ccount;
	u16 busy_op;                     /* 0 = none */
	u32 busy_ms;
	u8 big[4 + RTL_CHUNK];           /* the firmware chunk being sent */

	/* firmware */
	u32 fw_off, fw_len, cfg_len, fw_ver, fw_pos, fw_index;
	u8 patched, version_seen;

	/* data */
	packet aq[ACLQ];
	u32 ahead, acount, credits, max_credits;
	u8 ev[260], rx[RX_MTU + 40];
	u32 ev_len, rx_len;
	u8 usb[4 + 1024];
	u32 usb_len;
	u16 handle;                      /* 0xffff = no link */

	/* security */
	u8 me[6], peer_type, peer[6];
	ble_bond bond, fresh;
	u8 preq[7], pres[7], mrand[16], srand[16], sconf[16], have_rand, have_pres, have_conf, pairing, encrypted;
	u8 want_keys, got_keys, wait_features;
	/* Secure Connections */
	u8 sc, have_peer_pk, have_dh, sent_pk, check_ok, sent_check;
	u8 key[32], pk[64], peer_pk[64], dh[32], mackey[16];

	/* ATT */
	report rep[MAX_REPORTS];
	u32 nrep, idx;
	u16 pos, battery, battery_cccd;
	u8 step, last_is_battery;
	u16 last_end_open;
	report *input, *output;
	u32 reports;

	seen dev[MAX_SEEN];
	u32 seen_next, logged, told;
} b;

static void set_state(s32 s)
{
	if (b.state != s)
		ble_on_state(s);
	b.state = s;
	b.state_ms = 0;
}

s32 ble_state(void) { return b.state; }
u32 ble_reports(void) { return b.reports; }

/* ---- commands --------------------------------------------------------------- */

static void pump_commands(void)
{
	packet *p;

	if (b.busy_op || !b.ccount || b.state == BLE_OFF)
		return;
	p = &b.cq[b.chead];
	if (ble_out_command(p->d, p->len) != 0)
		return;                          /* tried again on the next tick */
	b.busy_op = g16(p->d);
	b.busy_ms = 0;
	b.chead = (b.chead + 1) % CMDQ;
	b.ccount--;
}

static void command(u16 op, const u8 *par, u32 len)
{
	packet *p;

	if (b.ccount >= CMDQ || len > sizeof(p->d) - 3) {
		ble_log("ble: command 0x%04x dropped", op);
		return;
	}
	p = &b.cq[(b.chead + b.ccount) % CMDQ];
	p16(p->d, op);
	p->d[2] = (u8)len;
	if (len)
		memcpy(p->d + 3, par, len);
	p->len = (u8)(len + 3);
	b.ccount++;
	pump_commands();
}

static void restart(const char *why)
{
	ble_log("ble: %s, starting over", why);
	if (++b.restarts > MAX_RESTARTS) {
		b.ccount = 0;
		b.busy_op = 0;
		set_state(BLE_FAILED);
		return;
	}
	b.ccount = b.acount = 0;
	b.busy_op = 0;
	b.ev_len = b.usb_len = b.rx_len = 0;
	b.handle = 0xffff;
	b.version_seen = 0;
	set_state(BLE_BOOT);
	command(OP_RESET, 0, 0);
}

static void link_clear(void)
{
	b.handle = 0xffff;
	b.rx_len = 0;
	b.acount = 0;
	b.credits = b.max_credits;
	b.pairing = b.encrypted = 0;
	b.have_rand = b.have_pres = b.have_conf = 0;
	b.want_keys = b.got_keys = b.wait_features = 0;
	b.sc = b.have_peer_pk = b.have_dh = b.sent_pk = b.check_ok = b.sent_check = 0;
	b.input = b.output = 0;
	b.nrep = 0;
	b.battery = b.battery_cccd = 0;
	b.step = 0;
	memset(b.dev, 0, sizeof(b.dev));
}

static void scan(void)
{
	static const u8 par[] = { 1, 0x30, 0, 0x30, 0, 0, 0 };    /* active, all the time */
	static const u8 on[] = { 1, 0 };

	link_clear();
	set_state(BLE_SCAN);
	command(OP_LE_SCAN_PARAM, par, sizeof(par));
	command(OP_LE_SCAN, on, sizeof(on));
}

static void drop(const char *why)
{
	u8 par[3];

	ble_log("ble: %s, closing the link", why);
	if (b.handle == 0xffff) {
		scan();
		return;
	}
	p16(par, b.handle);
	par[2] = 0x13;
	set_state(BLE_CLOSING);
	command(OP_DISCONNECT, par, 3);
}

/* ---- firmware (btrtl.c: rtlbt_parse_firmware, rtl_download_firmware) --------- */

static s32 fw_open(u8 rom)
{
	u8 h[14], t[8];
	u32 n, i;

	if (ble_firmware(0, 0, h, 14) != 14 || memcmp(h, "Realtech", 8) != 0) {
		ble_log("ble: no usable firmware file");
		return -1;
	}
	b.fw_ver = g32(h + 8);
	n = g16(h + 12);
	b.fw_len = 0;
	for (i = 0; i < n && i < 64; i++) {
		if (ble_firmware(0, 14 + 2 * i, t, 2) != 2)
			return -1;
		if (g16(t) != rom + 1)
			continue;
		if (ble_firmware(0, 14 + 2 * n + 2 * i, t, 2) != 2 ||
		    ble_firmware(0, 14 + 4 * n + 4 * i, t + 2, 4) != 4)
			return -1;
		b.fw_len = g16(t);
		b.fw_off = g32(t + 2);
		break;
	}
	if (b.fw_len < 8 || ble_firmware(0, b.fw_off + b.fw_len - 1, t, 1) != 1) {
		ble_log("ble: the firmware file does not fit this dongle (rom %u)", rom);
		return -1;
	}
	for (b.cfg_len = 0; b.cfg_len < 1024 && ble_firmware(1, b.cfg_len, t, 1) == 1; b.cfg_len++)
		;
	b.fw_pos = b.fw_index = 0;
	ble_log("ble: loading firmware %08x, %u + %u bytes", b.fw_ver, b.fw_len, b.cfg_len);
	return 0;
}

static s32 fw_send(void)
{
	u32 total = b.fw_len + b.cfg_len, n = total - b.fw_pos, i, got, k;
	u8 *d = b.big + 4;

	if (n > RTL_CHUNK)
		n = RTL_CHUNK;
	for (i = 0; i < n; ) {
		u32 at = b.fw_pos + i;

		if (at < b.fw_len) {
			k = b.fw_len - at < n - i ? b.fw_len - at : n - i;
			got = ble_firmware(0, b.fw_off + at, d + i, k);
		} else {
			k = n - i;
			got = ble_firmware(1, at - b.fw_len, d + i, k);
		}
		if (got != k)
			return -1;
		i += k;
	}
	for (i = 0; i < 4; i++) {                /* the patch ends with its version */
		u32 at = b.fw_len - 4 + i;

		if (at >= b.fw_pos && at < b.fw_pos + n)
			d[at - b.fw_pos] = (u8)(b.fw_ver >> (8 * i));
	}
	p16(b.big, OP_RTL_DOWNLOAD);
	b.big[2] = (u8)(n + 1);
	b.big[3] = (u8)b.fw_index;
	/* Linux always ends with a chunk of len % 252 bytes, even an empty one */
	if (n < RTL_CHUNK)
		b.big[3] |= 0x80;
	if (ble_out_command(b.big, 4 + n) != 0)
		return -1;
	b.busy_op = OP_RTL_DOWNLOAD;
	b.busy_ms = 0;
	return 0;
}

static void setup(void)
{
	static const u8 mask[] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0x9f, 0x00, 0x20 };
	/* with bit 5 the controller's own request for other timing (Vol 6 Part B
	   5.1.7) comes to us.  Without it links broke with reason 22, "no answer
	   for 40 s".  Bits 6 and 11 are only for the log. */
	static const u8 lemask[] = { 0x7f, 0x08, 0, 0, 0, 0, 0, 0 };
	static const u8 phy[] = { 0, 1, 1 };             /* stay with 1 Mbit/s */
	static const u8 host[] = { 1, 0 };

	command(OP_EVENT_MASK, mask, 8);
	command(OP_LE_HOST, host, 2);
	command(OP_LE_EVENT_MASK, lemask, 8);
	command(OP_LE_PHY, phy, 3);
	command(OP_ADDRESS, 0, 0);
	command(OP_LE_BUFFERS, 0, 0);
}

/* ---- data out ----------------------------------------------------------------- */

static void pump_acl(void)
{
	while (b.acount && b.credits) {
		if (ble_out_acl(b.aq[b.ahead].d, b.aq[b.ahead].len) != 0)
			return;
		b.ahead = (b.ahead + 1) % ACLQ;
		b.acount--;
		b.credits--;
	}
}

static s32 l2cap(u16 cid, const u8 *d, u32 len)
{
	u8 h[4];
	u32 total = len + 4, at, n, i;

	if (b.handle == 0xffff || b.acount + (total + FRAGMENT - 1) / FRAGMENT > ACLQ)
		return -1;
	p16(h, len);
	p16(h + 2, cid);
	for (at = 0; at < total; at += n) {
		packet *p = &b.aq[(b.ahead + b.acount) % ACLQ];

		n = total - at < FRAGMENT ? total - at : FRAGMENT;
		p16(p->d, b.handle | (at ? 0x1000 : 0));
		p16(p->d + 2, n);
		for (i = 0; i < n; i++)
			p->d[4 + i] = at + i < 4 ? h[at + i] : d[at + i - 4];
		p->len = (u8)(n + 4);
		b.acount++;
	}
	pump_acl();
	return 0;
}

/* ---- pairing (Vol 3 Part H) ------------------------------------------------------ */

static void encrypt(const u8 rnd[8], const u8 ediv[2], const u8 key[16])
{
	u8 par[28];

	p16(par, b.handle);
	memcpy(par + 2, rnd, 8);
	memcpy(par + 10, ediv, 2);
	memcpy(par + 12, key, 16);
	command(OP_LE_ENCRYPT, par, 28);
}

static void pair(void)
{
	/* no input or output, bonding and Secure Connections, 16 byte key; the
	   other side sends its key (legacy) and its address */
	static const u8 req[7] = { 1, 3, 0, 9, 16, 0, 3 };
	u32 i;

	b.pairing = 1;
	memcpy(b.preq, req, 7);
	memset(&b.fresh, 0, sizeof(b.fresh));
	b.fresh.addr_type = b.peer_type;
	memcpy(b.fresh.addr, b.peer, 6);
	for (i = 0; i < RANDOMS; i++)
		command(OP_LE_RAND, 0, 0);
	l2cap(CID_SMP, req, 7);
}

static void addresses(u8 a[7], u8 z[7])
{
	memcpy(a, b.me, 6);
	a[6] = 0;
	memcpy(z, b.peer, 6);
	z[6] = b.peer_type;
}

/* 2.3.5.6: does whatever can be done by now.  Only from ble_tick(): the curve
   takes some milliseconds and stack, too much for the owner's data callbacks. */
static void sc_step(void)
{
	static const u8 none[16];
	u8 p[65], a[7], z[7];

	if (!b.sc || b.have_rand != RANDOMS || !b.have_pres || b.state != BLE_SECURE)
		return;
	if (!b.sent_pk) {
		b.sent_pk = 1;
		b.key[31] &= 0x7f;               /* below the order of the curve */
		if (p256_public(b.key, b.pk) != 0) {
			drop("no key");
			return;
		}
		p[0] = 0x0c;
		memcpy(p + 1, b.pk, 64);
		l2cap(CID_SMP, p, 65);
	}
	if (b.have_peer_pk && !b.have_dh) {
		b.have_dh = 1;
		if (p256_shared(b.key, b.peer_pk, b.dh) != 0) {
			drop("bad key from the controller");
			return;
		}
	}
	if (b.have_dh && b.check_ok && !b.sent_check) {
		b.sent_check = 1;
		addresses(a, z);
		ble_f5(b.dh, b.mrand, b.srand, a, z, b.mackey, b.fresh.ltk);
		p[0] = 0x0d;
		ble_f6(b.mackey, b.mrand, b.srand, none, b.preq + 1, a, z, p + 1);
		l2cap(CID_SMP, p, 17);
	}
}

static void send_confirm(void)
{
	u8 p[17];

	if (b.have_rand != RANDOMS || !b.have_pres)
		return;
	if (b.sc)
		return;
	p[0] = 3;
	ble_c1(b.mrand, b.preq, b.pres, 0, b.me, b.peer_type, b.peer, p + 1);
	l2cap(CID_SMP, p, 17);
}

static void discover(void);

static void keys_done(void)
{
	if (!b.encrypted || (b.got_keys & b.want_keys) != b.want_keys)
		return;
	b.pairing = 0;
	if (b.sc || (b.got_keys & 1)) {
		b.fresh.valid = 1;
		b.bond = b.fresh;
		ble_on_bond(&b.bond);
	} else
		ble_log("ble: the controller keeps no key; it must be paired each time");
	discover();
}

/* The controller has answered on the new link.  Asking for encryption before
   that made a paired Xbox controller go silent. */
static void secure(void)
{
	b.wait_features = 0;
	if (b.bond.valid && b.bond.addr_type == b.peer_type && !memcmp(b.bond.addr, b.peer, 6))
		encrypt(b.bond.rand, b.bond.ediv, b.bond.ltk);
	else
		pair();
}

static void smp(const u8 *d, u32 len)
{
	static const u8 none[16];
	static const u8 size[15] = { 0, 7, 7, 17, 17, 2, 17, 11, 17, 8, 17, 2, 65, 17, 2 };
	u8 p[17], a[7], z[7];

	if (len < 1 || d[0] > 14 || len != size[d[0]] || !d[0])
		return;
	if (d[0] == 0x0b)                        /* "please encrypt": under way already */
		return;
	if (!b.pairing) {
		ble_log("ble: unexpected pairing message %u", d[0]);
		return;
	}
	switch (d[0]) {
	case 2:
		if (b.have_pres)
			break;
		memcpy(b.pres, d, 7);
		b.have_pres = 1;
		b.sc = (d[3] & 8) != 0;
		b.want_keys = (u8)(d[6] & (b.sc ? 2 : 3));
		ble_log("ble: pairing%s, features %02x, keys %02x", b.sc ? " (secure connections)" : "", d[3], d[6]);
		if (d[4] != 16) {
			drop("short key offered");
			break;
		}
		send_confirm();
		break;
	case 3:
		if (!b.have_pres || b.have_rand != RANDOMS || b.have_conf || (b.sc && !b.have_peer_pk))
			break;
		memcpy(b.sconf, d + 1, 16);
		b.have_conf = 1;
		p[0] = 4;
		memcpy(p + 1, b.mrand, 16);
		l2cap(CID_SMP, p, 17);
		break;
	case 4:
		if (b.have_conf != 1)
			break;
		b.have_conf = 2;
		memcpy(b.srand, d + 1, 16);
		if (b.sc) {
			ble_f4(b.peer_pk, b.pk, b.srand, 0, p);
			if (memcmp(p, b.sconf, 16) != 0) {
				drop("pairing check failed");
				break;
			}
			b.check_ok = 1;
			break;
		}
		ble_c1(b.srand, b.preq, b.pres, 0, b.me, b.peer_type, b.peer, p);
		if (memcmp(p, b.sconf, 16) != 0) {
			drop("pairing check failed");
			break;
		}
		ble_s1(b.srand, b.mrand, p);
		/* the keys come over another endpoint than the "encrypted" event and may
		   be here first */
		b.have_conf = 3;
		encrypt(none, none, p);
		break;
	case 0x0c:
		if (!b.sc || !b.sent_pk || b.have_peer_pk)
			break;
		if (!memcmp(d + 1, b.pk, 32)) {
			drop("our own key came back");
			break;
		}
		memcpy(b.peer_pk, d + 1, 64);
		b.have_peer_pk = 1;
		break;
	case 0x0d:
		if (!b.sent_check || b.have_conf != 2)
			break;
		addresses(a, z);
		ble_f6(b.mackey, b.srand, b.mrand, none, b.pres + 1, z, a, p);
		if (memcmp(p, d + 1, 16) != 0) {
			drop("pairing check failed");
			break;
		}
		b.have_conf = 3;
		encrypt(none, none, b.fresh.ltk);
		break;
	case 5:
		ble_log("ble: the controller refused pairing, reason %u", d[1]);
		drop("not paired");
		break;
	case 6:
		if (b.have_conf == 3 && !b.sc)
			memcpy(b.fresh.ltk, d + 1, 16);
		break;
	case 7:
		if (b.have_conf != 3 || b.sc)
			break;
		memcpy(b.fresh.ediv, d + 1, 2);
		memcpy(b.fresh.rand, d + 3, 8);
		b.got_keys |= 1;
		keys_done();
		break;
	case 9:
		if (b.have_conf != 3)
			break;
		b.fresh.addr_type = d[1];
		memcpy(b.fresh.addr, d + 2, 6);
		b.got_keys |= 2;
		keys_done();
		break;
	}
}

static void encryption_result(u8 status, u8 on)
{
	if (b.state != BLE_SECURE)
		return;
	if (status || !on) {
		ble_log("ble: encryption failed, status %02x", status);
		if (!b.pairing && status == 0x06) {
			b.bond.valid = 0;        /* the controller forgot us: pair again */
			ble_on_bond(&b.bond);
		}
		drop("no encryption");
		return;
	}
	b.encrypted = 1;
	if (b.pairing)
		keys_done();
	else
		discover();
}

/* ---- ATT / HID over GATT ------------------------------------------------------------ */

enum { S_MTU = 1, S_CHARS, S_DESCS, S_REFS, S_CCCD, S_DONE };

static void att(const u8 *d, u32 len) { l2cap(CID_ATT, d, len); }

static void ask_range(u8 op, u16 from, u16 uuid)
{
	u8 p[7];

	p[0] = op;
	p16(p + 1, from);
	p16(p + 3, 0xffff);
	p16(p + 5, uuid);
	att(p, op == 8 ? 7 : 5);
}

static void discover(void)
{
	u8 p[3] = { 2, RX_MTU, 0 };

	set_state(BLE_DISCOVER);
	b.step = S_MTU;
	att(p, 3);
}

static void next_ref(void)
{
	u8 p[3];

	for (; b.idx < b.nrep; b.idx++)
		if (b.rep[b.idx].ref) {
			p[0] = 0x0a;
			p16(p + 1, b.rep[b.idx].ref);
			att(p, 3);
			return;
		}
	b.step = S_CCCD;
	b.idx = 0;
}

static void next_cccd(void)
{
	u8 p[5] = { 0x12, 0, 0, 1, 0 };

	for (; b.idx <= b.nrep; b.idx++) {
		u16 h = 0;

		if (b.idx == b.nrep)
			h = b.battery_cccd;
		else if (b.rep[b.idx].type == 1)
			h = b.rep[b.idx].cccd;
		if (h) {
			p16(p + 1, h);
			att(p, 5);
			return;
		}
	}
	b.step = S_DONE;
	if (!b.input) {
		drop("no input report found");
		return;
	}
	ble_log("ble: ready, input %04x, output %04x", b.input->value, b.output ? b.output->value : 0);
	b.restarts = 0;
	set_state(BLE_READY);
}

static void after_descs(void)
{
	b.step = S_REFS;
	b.idx = 0;
	next_ref();
	if (b.step == S_CCCD)
		next_cccd();
}

static void got_chars(const u8 *d, u32 len)
{
	u32 n = d[1], i;

	if (n < 7) {
		drop("bad characteristic list");
		return;
	}
	for (i = 2; i + n <= len; i += n) {
		u16 decl = g16(d + i), value = g16(d + i + 3), uuid = n == 7 ? g16(d + i + 5) : 0;

		if (decl < b.pos) {
			drop("characteristic list goes backwards");
			return;
		}
		if (b.nrep && !b.rep[b.nrep - 1].end)
			b.rep[b.nrep - 1].end = (u16)(decl - 1);
		if (b.last_is_battery == 1) {
			b.last_end_open = (u16)(decl - 1);
			b.last_is_battery = 2;
		}
		if (uuid == 0x2a4d && b.nrep < MAX_REPORTS) {
			report *r = &b.rep[b.nrep++];

			memset(r, 0, sizeof(*r));
			r->decl = decl;
			r->value = value;
			r->props = d[i + 2];
		} else if (uuid == 0x2a19) {
			b.battery = value;
			b.battery_cccd = 0;
			b.last_is_battery = 1;
			b.last_end_open = 0xffff;
		}
		if (decl == 0xffff)
			b.pos = 0xffff;
		else
			b.pos = (u16)(decl + 1);
	}
	ask_range(8, b.pos, 0x2803);
}

static void got_descs(const u8 *d, u32 len)
{
	u32 n = d[1] == 1 ? 4 : 18, i, k;

	for (i = 2; i + n <= len; i += n) {
		u16 h = g16(d + i), uuid = d[1] == 1 ? g16(d + i + 2) : 0;

		if (h < b.pos) {
			drop("descriptor list goes backwards");
			return;
		}
		for (k = 0; k < b.nrep; k++) {
			report *r = &b.rep[k];

			if (h > r->value && (!r->end || h <= r->end)) {
				if (uuid == 0x2902)
					r->cccd = h;
				if (uuid == 0x2908)
					r->ref = h;
			}
		}
		if (b.battery && h > b.battery && h <= b.last_end_open && uuid == 0x2902)
			b.battery_cccd = h;
		if (h == 0xffff) {
			after_descs();
			return;
		}
		b.pos = (u16)(h + 1);
	}
	ask_range(4, b.pos, 0);
}

static void att_rx(const u8 *d, u32 len)
{
	report *r;
	u8 p[5];

	if (len < 1)
		return;
	if (d[0] == 0x1b || d[0] == 0x1d) {              /* notification, indication */
		if (len < 3)
			return;
		if (b.input && g16(d + 1) == b.input->value) {
			b.reports++;
			ble_on_report(d + 3, len - 3);
		} else if (b.battery && g16(d + 1) == b.battery && len >= 4)
			ble_on_battery(d[3]);
		if (d[0] == 0x1d) {
			p[0] = 0x1e;
			att(p, 1);
		}
		return;
	}
	if (d[0] == 2 && len == 3) {                     /* the controller asks for the MTU too */
		p[0] = 3;
		p16(p + 1, RX_MTU);
		att(p, 3);
		return;
	}
	if (d[0] != 1 && !(d[0] & 1) && !(d[0] & 0x40)) { /* any other request: we have nothing */
		p[0] = 1;
		p[1] = d[0];
		p16(p + 2, len >= 3 ? g16(d + 1) : 0);
		p[4] = 0x0a;
		att(p, 5);
		return;
	}
	if (b.state != BLE_DISCOVER)
		return;
	if (d[0] == 1 && len < 5)
		return;
	switch (b.step) {
	case S_MTU:
		if (d[0] != 3 && !(d[0] == 1 && d[1] == 2))
			break;
		b.step = S_CHARS;
		b.pos = 1;
		ask_range(8, 1, 0x2803);
		break;
	case S_CHARS:
		if (d[0] == 9 && len > 2)
			got_chars(d, len);
		else if (d[0] == 1 && d[1] == 8) {
			if (d[4] != 0x0a && !b.nrep) {
				drop("characteristics refused");
				break;
			}
			if (!b.nrep) {
				drop("not a game controller");
				break;
			}
			b.step = S_DESCS;
			b.pos = b.battery && b.battery < b.rep[0].value ? b.battery : b.rep[0].value;
			ask_range(4, b.pos, 0);
		}
		break;
	case S_DESCS:
		if (d[0] == 5 && len > 2)
			got_descs(d, len);
		else if (d[0] == 1 && d[1] == 4)
			after_descs();
		break;
	case S_REFS:
		if (d[0] != 0x0b && !(d[0] == 1 && d[1] == 0x0a))
			break;
		r = &b.rep[b.idx];
		if (d[0] == 0x0b && len >= 3) {
			r->id = d[1];
			r->type = d[2];
			if (r->type == 1 && (!b.input || r->id == 1))
				b.input = r;
			if (r->type == 2 && (!b.output || r->id == 3))
				b.output = r;
			ble_log("ble: report %u, type %u, handle %04x", r->id, r->type, r->value);
		}
		b.idx++;
		next_ref();
		if (b.step == S_CCCD)
			next_cccd();
		break;
	case S_CCCD:
		if (d[0] != 0x13 && !(d[0] == 1 && d[1] == 0x12))
			break;
		if (d[0] == 1)
			ble_log("ble: notification %u refused, error %02x", b.idx, d[4]);
		b.idx++;
		next_cccd();
		break;
	}
}

static s32 bad_timing(u32 lo, u32 hi, u32 lat, u32 to)
{
	return lo < 6 || lo > hi || hi > 3200 || lat > 499 || to < 10 || to > 3200 || to * 4 <= (lat + 1) * hi;
}

/* The same question one layer below.  It must be answered. */
static void timing_request(const u8 *d)
{
	u32 lo = g16(d + 2), hi = g16(d + 4), lat = g16(d + 6), to = g16(d + 8);
	u8 p[14];

	ble_log("ble: timing asked (link): %u..%u x 1.25 ms, latency %u, timeout %u0 ms", lo, hi, lat, to);
	memcpy(p, d, 2);
	if (bad_timing(lo, hi, lat, to)) {
		p[2] = 0x3b;
		command(OP_LE_PARAM_NO, p, 3);
		return;
	}
	memcpy(p + 2, d + 2, 8);
	memset(p + 10, 0, 4);
	command(OP_LE_PARAM_YES, p, 14);
}

/* Vol 3 Part A 4.20: the controller asks for other connection timing */
static void signal_rx(const u8 *d, u32 len)
{
	u8 p[6], u[14];

	if (len < 4)
		return;
	if (d[0] == 0x12 && len >= 12) {
		u32 lo = g16(d + 4), hi = g16(d + 6), lat = g16(d + 8), to = g16(d + 10);
		s32 bad = bad_timing(lo, hi, lat, to);

		ble_log("ble: timing asked: %u..%u x 1.25 ms, latency %u, timeout %u0 ms", lo, hi, lat, to);
		p[0] = 0x13;
		p[1] = d[1];
		p16(p + 2, 2);
		p16(p + 4, bad ? 1 : 0);
		l2cap(CID_SIGNAL, p, 6);
		if (bad)
			return;
		p16(u, b.handle);
		p16(u + 2, lo);
		p16(u + 4, hi);
		p16(u + 6, lat);
		p16(u + 8, to);
		memset(u + 10, 0, 4);
		command(OP_LE_UPDATE, u, 14);
	} else if (d[0] != 1 && !(d[0] & 1)) {           /* another request: not understood */
		p[0] = 1;
		p[1] = d[1];
		p16(p + 2, 2);
		p16(p + 4, 0);
		l2cap(CID_SIGNAL, p, 6);
	}
}

/* ---- data in ------------------------------------------------------------------------- */

static void acl_packet(const u8 *d, u32 len)
{
	u32 h = g16(d), n;

	d += 4;
	len -= 4;
	if ((h & 0xfff) != b.handle)
		return;
	if (((h >> 12) & 3) == 1) {                      /* continues the last one */
		if (!b.rx_len)
			return;
	} else
		b.rx_len = 0;
	if (b.rx_len + len > sizeof(b.rx)) {
		b.rx_len = 0;
		return;
	}
	memcpy(b.rx + b.rx_len, d, len);
	b.rx_len += len;
	if (b.rx_len < 4)
		return;
	n = g16(b.rx);
	if (n + 4 > sizeof(b.rx)) {
		b.rx_len = 0;
		return;
	}
	if (b.rx_len < n + 4)
		return;
	b.rx_len = 0;
	switch (g16(b.rx + 2)) {
	case CID_ATT:    att_rx(b.rx + 4, n); break;
	case CID_SIGNAL: signal_rx(b.rx + 4, n); break;
	case CID_SMP:    smp(b.rx + 4, n); break;
	}
}

void ble_rx_acl(const u8 *d, u32 len)
{
	while (len && b.state != BLE_OFF) {
		u32 want = b.usb_len < 4 ? 4 : 4 + g16(b.usb + 2), k;

		if (want > sizeof(b.usb)) {              /* lost the packet boundaries */
			b.usb_len = 0;
			return;
		}
		k = want - b.usb_len < len ? want - b.usb_len : len;
		memcpy(b.usb + b.usb_len, d, k);
		b.usb_len += k;
		d += k;
		len -= k;
		if (b.usb_len >= 4 && b.usb_len == 4u + g16(b.usb + 2)) {
			u32 n = b.usb_len;

			b.usb_len = 0;
			acl_packet(b.usb, n);
		}
	}
}

/* ---- scanning ------------------------------------------------------------------------- */

static void connect_to(u8 type, const u8 *addr)
{
	static const u8 off[] = { 0, 0 };
	u8 p[25];

	b.peer_type = type;
	memcpy(b.peer, addr, 6);
	command(OP_LE_SCAN, off, 2);
	memset(p, 0, sizeof(p));
	p16(p, 0x60);
	p16(p + 2, 0x60);
	p[5] = type;
	memcpy(p + 6, addr, 6);
	p16(p + 13, 6);                                  /* 7.5 ms .. 15 ms */
	p16(p + 15, 12);
	p16(p + 19, 300);                                /* 3 s without a sign: gone */
	command(OP_LE_CONNECT, p, 25);
	set_state(BLE_CONNECT);
}

static void advert(u8 kind, u8 type, const u8 *addr, const u8 *d, u32 len)
{
	seen *s = 0;
	u32 i, n;

	if (b.state != BLE_SCAN)
		return;
	if (b.bond.valid && type == b.bond.addr_type && !memcmp(addr, b.bond.addr, 6) && kind <= 1) {
		ble_log("ble: known controller found");
		connect_to(type, addr);
		return;
	}
	for (i = 0; i < MAX_SEEN; i++)
		if (b.dev[i].used && b.dev[i].type == type && !memcmp(b.dev[i].addr, addr, 6))
			s = &b.dev[i];
	if (!s) {
		s = &b.dev[b.seen_next++ % MAX_SEEN];
		memset(s, 0, sizeof(*s));
		s->used = 1;
		s->type = type;
		memcpy(s->addr, addr, 6);
	}
	if (kind == 0)
		s->conn = 1;
	for (i = 0; i + 1 < len; i += n + 1) {
		const u8 *v = d + i + 2;
		u32 k;

		n = d[i];
		if (!n || i + 1 + n > len)
			break;
		if (d[i + 1] == 0x01 && n >= 2)
			s->flags = v[0];
		if (d[i + 1] == 0x19 && n >= 3 && g16(v) == 0x03c4)
			s->hid = 1;
		if (d[i + 1] == 0x02 || d[i + 1] == 0x03)
			for (k = 0; k + 2 < n; k += 2)
				if (g16(v + k) == 0x1812)
					s->hid = 1;
		if (d[i + 1] == 0xff && n >= 3 && g16(v) == 0x0006)
			s->xbox = 1;
		if ((d[i + 1] == 0x08 || d[i + 1] == 0x09) && n >= 5 && !memcmp(v, "Xbox", 4))
			s->xbox = 1;
	}
	n = 0x80 | s->flags << 3 | s->conn << 2 | s->hid << 1 | s->xbox;
	if (s->xbox && (s->hid || s->conn) && b.told != n && b.logged < 40) {
		b.told = n;
		b.logged++;
		ble_log("ble: seen: kind %u, flags %02x, connectable %u, input device %u", kind, s->flags, s->conn, s->hid);
	}
	/* bits 0 and 1 of the flags: it is in pairing mode, not looking for the
	   console or PC it belongs to */
	if (s->conn && s->xbox && s->hid && (s->flags & 3)) {
		ble_log("ble: new controller found");
		connect_to(type, addr);
	}
}

/* ---- events ------------------------------------------------------------------------------ */

static void command_done(u16 op, u8 status, const u8 *r, u32 len)
{
	switch (op) {
	case OP_RESET:
		if (status) {
			restart("reset failed");
			break;
		}
		b.handle = 0xffff;
		if (b.patched)
			setup();
		else
			command(OP_VERSION, 0, 0);
		break;
	case OP_VERSION:
		if (status || len < 8) {
			restart("no version");
			break;
		}
		ble_log("ble: dongle: maker %04x, version %04x/%04x", g16(r + 4), g16(r + 6), g16(r + 1));
		if (g16(r + 4) != 0x005d) {
			ble_log("ble: not a Realtek dongle");
			setup();
		} else if (g16(r + 6) != RTL_SUBVER) {
			ble_log("ble: the firmware is already loaded");
			b.patched = 1;
			setup();
		} else
			command(OP_RTL_ROM, 0, 0);
		break;
	case OP_RTL_ROM:
		if (status || len < 1 || fw_open(r[0]) != 0 || fw_send() != 0) {
			b.ccount = 0;
			set_state(BLE_FAILED);
		}
		break;
	case OP_RTL_DOWNLOAD:
		if (status) {
			restart("firmware refused");
			break;
		}
		if (b.big[3] & 0x80) {
			b.patched = 1;
			ble_log("ble: firmware loaded");
			command(OP_RESET, 0, 0);
			break;
		}
		b.fw_pos += RTL_CHUNK;
		b.fw_index = b.fw_index == 0x7f ? 1 : b.fw_index + 1;
		if (fw_send() != 0)
			restart("firmware not sent");
		break;
	case OP_ADDRESS:
		if (!status && len >= 6)
			memcpy(b.me, r, 6);
		break;
	case OP_LE_BUFFERS:
		if (status || len < 3 || (g16(r) && g16(r) < 27)) {
			restart("no LE support");
			break;
		}
		b.max_credits = b.credits = r[2] ? r[2] : 1;
		scan();
		break;
	case OP_LE_RAND:
		if (b.pairing && b.have_rand < RANDOMS && len >= 8 && !status) {
			memcpy(b.have_rand < 2 ? b.mrand + 8 * b.have_rand : b.key + 8 * (b.have_rand - 2), r, 8);
			b.have_rand++;
			send_confirm();
		}
		break;
	case OP_LE_CONNECT:
		if (status && b.state == BLE_CONNECT) {
			ble_log("ble: connecting refused, status %02x", status);
			scan();
		}
		break;
	case OP_LE_ENCRYPT:
		if (status)
			encryption_result(status, 0);
		break;
	case OP_DISCONNECT:
		if (status && b.state == BLE_CLOSING)
			scan();
		break;
	default:
		if (status && op != OP_LE_CANCEL && op != OP_LE_SCAN)
			ble_log("ble: command %04x, status %02x", op, status);
		break;
	}
}

static void event(const u8 *e, u32 len)
{
	const u8 *d = e + 2;
	u32 i, n;

	len -= 2;
	switch (e[0]) {
	case 0x0e:                                       /* command complete */
	case 0x0f: {                                     /* command status */
		u16 op;

		if (len < (e[0] == 0x0e ? 3u : 4u))
			break;
		op = e[0] == 0x0e ? g16(d + 1) : g16(d + 2);
		if (op && op == b.busy_op)
			b.busy_op = 0;
		else if (!op)
			break;
		else
			break;                           /* not one of ours */
		if (e[0] == 0x0e)
			command_done(op, len > 3 ? d[3] : 0, d + 4, len > 4 ? len - 4 : 0);
		else
			command_done(op, d[0], d, 0);
		pump_commands();
		break;
	}
	case 0x05:                                       /* disconnected */
		if (len < 4 || g16(d + 1) != b.handle || b.handle == 0xffff)
			break;
		ble_log("ble: disconnected, reason %02x, after %u reports", d[3], b.reports);
		if (b.state == BLE_SECURE && !b.pairing && (d[3] == 0x06 || d[3] == 0x3d)) {
			b.bond.valid = 0;
			ble_on_bond(&b.bond);
		}
		scan();
		break;
	case 0x08:                                       /* encryption change */
		if (len >= 4 && g16(d + 1) == b.handle)
			encryption_result(d[0], d[3]);
		break;
	case 0x30:                                       /* encryption key refreshed */
		if (len >= 3 && g16(d + 1) == b.handle)
			encryption_result(d[0], 1);
		break;
	case 0x13:                                       /* packets sent */
		if (len < 1)
			break;
		for (i = 0; i < d[0] && 1 + 4 * (i + 1) <= len; i++)
			if (g16(d + 1 + 4 * i) == b.handle) {
				b.credits += g16(d + 3 + 4 * i);
				if (b.credits > b.max_credits)
					b.credits = b.max_credits;
			}
		pump_acl();
		break;
	case 0x3e:
		if (len < 1)
			break;
		if (d[0] == 0x02 && len >= 2) {
			const u8 *p = d + 2, *end = d + len;

			for (n = d[1]; n && end - p >= 10 && end - p >= 10 + p[8]; n--) {
				advert(p[0], p[1], p + 2, p + 9, p[8]);
				p += 10 + p[8];
			}
		} else if (d[0] == 0x01 && len >= 19) {
			if (b.state == BLE_CLOSING && d[1]) {
				scan();                  /* cancelled as asked */
				break;
			}
			if (d[1]) {
				ble_log("ble: connecting failed, status %02x", d[1]);
				if (b.state == BLE_CONNECT)
					scan();
				break;
			}
			if (b.handle != 0xffff)
				break;
			b.handle = (u16)(g16(d + 2) & 0xfff);
			b.credits = b.max_credits;
			b.reports = 0;
			if (b.state != BLE_CONNECT) {
				drop("late connection");
				break;
			}
			ble_log("ble: connected, interval %u x 1.25 ms", g16(d + 12));
			set_state(BLE_SECURE);
			b.wait_features = 1;
			command(OP_LE_FEATURES, d + 2, 2);
		} else if (d[0] == 0x04 && len >= 4 && g16(d + 2) == b.handle) {
			if (b.state == BLE_SECURE && b.wait_features)
				secure();
		} else if (d[0] == 0x06 && len >= 11 && g16(d + 1) == b.handle) {
			timing_request(d + 1);
		} else if (d[0] == 0x07 && len >= 11) {
			ble_log("ble: packet length now %u/%u", g16(d + 3), g16(d + 7));
		} else if (d[0] == 0x0c && len >= 6) {
			ble_log("ble: radio mode now %u/%u, status %02x", d[4], d[5], d[1]);
		} else if (d[0] == 0x03 && len >= 10 && !d[1])
			ble_log("ble: interval now %u x 1.25 ms, latency %u", g16(d + 4), g16(d + 6));
		break;
	}
}

void ble_rx_event(const u8 *d, u32 len)
{
	while (len && b.state != BLE_OFF) {
		u32 want = b.ev_len < 2 ? 2 : 2u + b.ev[1], k;

		k = want - b.ev_len < len ? want - b.ev_len : len;
		memcpy(b.ev + b.ev_len, d, k);
		b.ev_len += k;
		d += k;
		len -= k;
		if (b.ev_len >= 2 && b.ev_len == 2u + b.ev[1]) {
			u32 n = b.ev_len;

			b.ev_len = 0;
			event(b.ev, n);
		}
	}
}

/* ---- owner's calls ------------------------------------------------------------------------- */

void ble_start(const ble_bond *known)
{
	memset(&b, 0, sizeof(b));
	b.handle = 0xffff;
	b.max_credits = 1;
	if (known && known->valid)
		b.bond = *known;
	set_state(BLE_BOOT);
	command(OP_RESET, 0, 0);
}

void ble_stop(void)
{
	if (b.state == BLE_OFF)
		return;
	b.ccount = b.acount = 0;
	set_state(BLE_OFF);
}

void ble_tick(u32 ms)
{
	if (b.state == BLE_OFF || b.state == BLE_FAILED)
		return;
	b.state_ms += ms;
	if (b.busy_op) {
		b.busy_ms += ms;
		if (b.busy_ms > CMD_TIMEOUT) {
			restart("the dongle does not answer");
			return;
		}
	}
	pump_commands();
	pump_acl();
	sc_step();
	if (b.state == BLE_SECURE && b.wait_features && b.state_ms > FEATURE_WAIT)
		secure();
	if (b.state_ms <= STEP_TIMEOUT)
		return;
	if (b.state == BLE_CONNECT) {
		ble_log("ble: the controller did not answer");
		set_state(BLE_CLOSING);
		command(OP_LE_CANCEL, 0, 0);
	} else if (b.state == BLE_SECURE || b.state == BLE_DISCOVER)
		drop("took too long");
	else if (b.state == BLE_CLOSING)
		restart("the link does not close");
}

s32 ble_rumble(u8 strong, u8 weak)
{
	/* xpadneo: motors enabled, trigger motors, strong, weak, then on and off
	   time in 10 ms and repeats; as in gip.c it ends by itself after 5 s */
	u8 p[11] = { 0x52, 0, 0, 0x03, 0, 0, strong, weak, 0xff, 0, 1 };

	if (b.state != BLE_READY || !b.output || b.acount)
		return -1;
	if (!(b.output->props & 4))
		p[0] = 0x12;
	p16(p + 1, b.output->value);
	return l2cap(CID_ATT, p, 11);
}
