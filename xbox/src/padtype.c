/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * padtype.c - lets games accept the virtual pad.
 *
 * The kernel reports a virtual ("LDD") pad as device type 5 and some games
 * ignore such a pad (seen with GTA V).  The block they ask for (HID ioctl 2)
 * is copied from the pad's kernel object, offset 104: vendor, product, type.
 * This writes what a DualShock 3 has there, 8 bytes in memory, for our own pad
 * only.  The object lives until the pad is unregistered, so it is done after
 * every attach.
 *
 * Offsets are for firmware 4.93 CEX.  Kernel code is compared first; on any
 * other kernel nothing is read further and nothing is written.
 */
#include <ppu-lv2.h>
#include "gippad.h"

#define LV2(x)          (0x8000000000000000ULL + (x))
#define PADMGR_TOC      LV2(0x351EA8)   /* TOC entry -> variable -> pad manager */
#define PADMGR_OBJECTS  96              /* pad objects, one pointer per slot */
#define PADMGR_SLOTS    7
#define LDD_VTABLE      LV2(0x3665F0)
#define LDD_IOCTL       LV2(0x291768)
#define LDD_IOCTL_COPY  LV2(0x291868)
#define LDD_READ        LV2(0x292168)
#define HEAP_START      LV2(0x352230)   /* below: code and data HEN watches */
#define HEAP_END        LV2(0x10000000)
#define OBJ_STATE       8               /* u32, 1 = connected */
#define OBJ_HANDLE      32              /* u8, the LDD handle */
#define OBJ_INFO        104

/* the 8 bytes at those three places */
#define CODE_IOCTL      0x4BFFFF7C2F840002ULL
#define CODE_IOCTL_COPY 0x3923006889030068ULL
#define CODE_READ       0x7C0802A6FBA100A8ULL

#define INFO_VIRTUAL    0x0000000005000000ULL
#define INFO_DS3        0x054C026802000000ULL

static inline u64 lv2_peek(u64 a)
{
	lv2syscall1(6, a);
	return_to_user_prog(u64);
}

static inline void lv2_poke(u64 a, u64 v)
{
	lv2syscall2(7, a, v);
}

static int is_heap(u64 a)
{
	return a >= HEAP_START && a < HEAP_END && (a & 7) == 0;
}

/* 1 = done, 0 = our pad's object is not there yet, -1 = not possible here. */
s32 padtype_apply(s32 handle)
{
	u64 mgr, obj;
	u32 i;

	if (handle < 0)
		return -1;
	if (lv2_peek(LDD_IOCTL) != CODE_IOCTL || lv2_peek(LDD_IOCTL_COPY) != CODE_IOCTL_COPY ||
	    lv2_peek(LDD_READ) != CODE_READ)
		return -1;
	mgr = lv2_peek(PADMGR_TOC);
	if (!is_heap(mgr))
		return -1;
	mgr = lv2_peek(mgr);
	if (!is_heap(mgr))
		return -1;
	for (i = 0; i < PADMGR_SLOTS; i++) {
		obj = lv2_peek(mgr + PADMGR_OBJECTS + 8 * i);
		if (!is_heap(obj) || lv2_peek(obj) != LDD_VTABLE)
			continue;
		if ((u32)(lv2_peek(obj + OBJ_STATE) >> 32) != 1 ||
		    (s32)(lv2_peek(obj + OBJ_HANDLE) >> 56) != handle)
			continue;
		if (lv2_peek(obj + OBJ_INFO) == INFO_DS3)
			return 1;
		if (lv2_peek(obj + OBJ_INFO) != INFO_VIRTUAL)
			return -1;
		lv2_poke(obj + OBJ_INFO, INFO_DS3);
		return lv2_peek(obj + OBJ_INFO) == INFO_DS3 ? 1 : -1;
	}
	return 0;
}
