/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * p256.c - the elliptic curve P-256, for pairing (see ble.c).
 *
 * Not hardened against timing measurements: a key is used for one pairing only.
 * Numbers are eight 32 bit words, lowest first; field elements are kept in
 * Montgomery form (times 2^256).
 */
#include <string.h>
#include "p256.h"

typedef u32 fe[8];
typedef struct { fe x, y, z; } point;            /* Jacobian; z = 0: infinity */

static const fe P = { 0xffffffff, 0xffffffff, 0xffffffff, 0, 0, 0, 1, 0xffffffff };
static const fe B = { 0x27d2604b, 0x3bce3c3e, 0xcc53b0f6, 0x651d06b0, 0x769886bc, 0xb3ebbd55, 0xaa3a93e7, 0x5ac635d8 };
static const u8 G[64] = {                        /* as on the wire: x, y, lowest byte first */
	0x96, 0xc2, 0x98, 0xd8, 0x45, 0x39, 0xa1, 0xf4, 0xa0, 0x33, 0xeb, 0x2d, 0x81, 0x7d, 0x03, 0x77,
	0xf2, 0x40, 0xa4, 0x63, 0xe5, 0xe6, 0xbc, 0xf8, 0x47, 0x42, 0x2c, 0xe1, 0xf2, 0xd1, 0x17, 0x6b,
	0xf5, 0x51, 0xbf, 0x37, 0x68, 0x40, 0xb6, 0xcb, 0xce, 0x5e, 0x31, 0x6b, 0x57, 0x33, 0xce, 0x2b,
	0x16, 0x9e, 0x0f, 0x7c, 0x4a, 0xeb, 0xe7, 0x8e, 0x9b, 0x7f, 0x1a, 0xfe, 0xe2, 0x42, 0xe3, 0x4f
};

static u32 sub_raw(fe r, const fe a, const fe b)  /* returns the borrow */
{
	u64 c = 0;
	u32 i;

	for (i = 0; i < 8; i++) {
		c = (u64)a[i] - b[i] - c;
		r[i] = (u32)c;
		c = (c >> 32) & 1;
	}
	return (u32)c;
}

static u32 add_raw(fe r, const fe a, const fe b)
{
	u64 c = 0;
	u32 i;

	for (i = 0; i < 8; i++) {
		c += (u64)a[i] + b[i];
		r[i] = (u32)c;
		c >>= 32;
	}
	return (u32)c;
}

static void add(fe r, const fe a, const fe b)
{
	fe t;
	u32 carry = add_raw(r, a, b), borrow = sub_raw(t, r, P);

	if (carry || !borrow)
		memcpy(r, t, sizeof(fe));
}

static void sub(fe r, const fe a, const fe b)
{
	if (sub_raw(r, a, b))
		add_raw(r, r, P);
}

/* a * b / 2^256; the lowest word of P is -1, so the factor is just t[0] */
static void mul(fe r, const fe a, const fe b)
{
	u32 t[10] = { 0 }, m, i, j;
	u64 c;
	fe u;

	for (i = 0; i < 8; i++) {
		for (c = 0, j = 0; j < 8; j++) {
			c += (u64)a[j] * b[i] + t[j];
			t[j] = (u32)c;
			c >>= 32;
		}
		c += t[8];
		t[8] = (u32)c;
		t[9] = (u32)(c >> 32);
		m = t[0];
		c = ((u64)m * P[0] + t[0]) >> 32;
		for (j = 1; j < 8; j++) {
			c += (u64)m * P[j] + t[j];
			t[j - 1] = (u32)c;
			c >>= 32;
		}
		c += t[8];
		t[7] = (u32)c;
		t[8] = t[9] + (u32)(c >> 32);
	}
	if (!sub_raw(u, t, P) || t[8])
		memcpy(r, u, sizeof(fe));
	else
		memcpy(r, t, sizeof(fe));
}

static int is_zero(const fe a)
{
	u32 i, v = 0;

	for (i = 0; i < 8; i++)
		v |= a[i];
	return v == 0;
}

static void to_mont(fe r, const fe a)            /* a * 2^256, by doubling */
{
	u32 i;

	memmove(r, a, sizeof(fe));
	for (i = 0; i < 256; i++)
		add(r, r, r);
}

static void from_mont(fe r, const fe a)
{
	static const fe one = { 1 };

	mul(r, a, one);
}

static void invert(fe r, const fe a)             /* a^(p - 2) */
{
	fe e, two = { 2 }, t;
	int i;

	sub_raw(e, P, two);
	memcpy(t, a, sizeof(fe));
	for (i = 254; i >= 0; i--) {
		mul(t, t, t);
		if (e[i / 32] >> (i % 32) & 1)
			mul(t, t, a);
	}
	memcpy(r, t, sizeof(fe));
}

static void twice(point *p)
{
	fe d, g, b, a, t, u;

	mul(d, p->z, p->z);
	mul(g, p->y, p->y);
	mul(b, p->x, g);
	sub(t, p->x, d);
	add(u, p->x, d);
	mul(t, t, u);
	add(a, t, t);
	add(a, a, t);                            /* a = 3 (x - z^2)(x + z^2) */
	add(t, p->y, p->z);
	mul(t, t, t);
	sub(t, t, g);
	sub(p->z, t, d);
	add(b, b, b);
	add(b, b, b);                            /* 4 b */
	mul(t, a, a);
	sub(t, t, b);
	sub(p->x, t, b);
	sub(t, b, p->x);
	mul(t, a, t);
	mul(g, g, g);
	add(g, g, g);
	add(g, g, g);
	add(g, g, g);                            /* 8 g^2 */
	sub(p->y, t, g);
}

static void plus(point *p, const fe x, const fe y)
{
	fe zz, h, r, hh, v, t;

	if (is_zero(p->z)) {
		fe one = { 1 };

		memcpy(p->x, x, sizeof(fe));
		memcpy(p->y, y, sizeof(fe));
		to_mont(p->z, one);
		return;
	}
	mul(zz, p->z, p->z);
	mul(h, x, zz);
	sub(h, h, p->x);
	mul(t, zz, p->z);
	mul(r, y, t);
	sub(r, r, p->y);
	if (is_zero(h)) {
		if (is_zero(r))
			twice(p);
		else
			memset(p->z, 0, sizeof(fe));
		return;
	}
	mul(p->z, p->z, h);
	mul(hh, h, h);
	mul(v, p->x, hh);
	mul(hh, hh, h);
	mul(t, r, r);
	sub(t, t, hh);
	sub(t, t, v);
	sub(p->x, t, v);
	sub(v, v, p->x);
	mul(v, v, r);
	mul(t, p->y, hh);
	sub(p->y, v, t);
}

static void load(fe r, const u8 *b)
{
	u32 i;

	for (i = 0; i < 8; i++, b += 4)
		r[i] = b[0] | (u32)b[1] << 8 | (u32)b[2] << 16 | (u32)b[3] << 24;
}

static void store(u8 *b, const fe a)
{
	u32 i;

	for (i = 0; i < 32; i++)
		b[i] = (u8)(a[i / 4] >> (8 * (i % 4)));
}

static s32 scale(const u8 key[32], const u8 pt[64], u8 out[64])
{
	point p;
	fe k, x, y, t, u, b;
	int i;

	load(k, key);
	load(x, pt);
	load(y, pt + 32);
	if (!sub_raw(t, x, P) || !sub_raw(t, y, P))
		return -1;
	to_mont(x, x);
	to_mont(y, y);
	/* on the curve: y^2 = x^3 - 3x + b */
	mul(t, x, x);
	mul(t, t, x);
	sub(t, t, x);
	sub(t, t, x);
	sub(t, t, x);
	to_mont(b, B);
	add(t, t, b);
	mul(u, y, y);
	if (memcmp(t, u, sizeof(fe)) != 0)
		return -1;
	memset(&p, 0, sizeof(p));
	for (i = 255; i >= 0; i--) {
		if (!is_zero(p.z))
			twice(&p);
		if (k[i / 32] >> (i % 32) & 1)
			plus(&p, x, y);
	}
	if (is_zero(p.z))
		return -1;
	invert(t, p.z);
	mul(u, t, t);
	mul(x, p.x, u);
	mul(u, u, t);
	mul(y, p.y, u);
	from_mont(x, x);
	from_mont(y, y);
	store(out, x);
	store(out + 32, y);
	return 0;
}

s32 p256_public(const u8 key[32], u8 pub[64])
{
	return scale(key, G, pub);
}

s32 p256_shared(const u8 key[32], const u8 pub[64], u8 secret[32])
{
	u8 out[64];

	if (scale(key, pub, out) != 0)
		return -1;
	memcpy(secret, out, 32);
	return 0;
}
