/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef P256_H
#define P256_H
#include <ppu-types.h>

/* Lowest byte first everywhere, as Bluetooth sends it; a point is x, then y.
   0 = done, -1 = not a usable key or not a point of the curve. */
s32 p256_public(const u8 key[32], u8 pub[64]);
s32 p256_shared(const u8 key[32], const u8 pub[64], u8 secret[32]);

#endif
