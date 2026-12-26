/*
 * xk - LV2 kernel payload for the Xbox plugin (xbox/), PS3HEN 4.93 CEX only.
 *
 * The plugin's pad is a virtual ("LDD") pad. Two entries of that class's function
 * table are replaced; both lie above the area HEN restores:
 *   +0x38 info  : body of the "new pad" event. It says type 5 (virtual), and a
 *                 running game then ignores the pad. Ours says DualShock 3.
 *   +0x68 ioctl : refuses 0xB, a game's rumble request. Ours keeps the values
 *                 where the plugin can read them.  It also refuses 4, the battery;
 *                 ours answers with what the plugin has left here.
 *
 * The first change applies to every virtual pad with the plain type 5 identity, not
 * only to the plugin's: the kernel does not say who registered one.
 */
#ifndef XK_H
#define XK_H
#include "ds5k.h"

#define XK_SIZE       0x1000
#define XK_CTX_OFF    0x800              /* code must stay below this */
#define XK_MAGIC      0x58424F584B303031ULL   /* "XBOXK001" */

#define XK_VT         0x3665F0           /* LDD pad class */
#define XK_VT_INFO    (XK_VT + 0x38)
#define XK_VT_IOCTL   (XK_VT + 0x68)
#define XK_OPD_INFO   0x3421A8           /* what the two entries hold */
#define XK_OPD_IOCTL  0x342100
#define XK_FN_INFO    0x291FF8
#define XK_FN_IOCTL   0x29176C
#define XK_FN_ALLOC   0x64824

#define XK_OBJ_INFO   104                /* pad object: vendor, product, type */
#define XK_VIRTUAL    0x0000000005000000ULL
#define XK_DS3        0x054C026802000000ULL

#ifndef __ASSEMBLER__
/* At XK_CTX_OFF. The plugin finds it through the table entry XK_VT_IOCTL. */
struct xk_ctx {
	u64 opd_ioctl[3];                /* first: the table entry points here */
	u64 opd_info[3];
	u64 magic;                       /* +0x30 */
	volatile u32 rumble_seq;         /* +0x38 counts requests */
	volatile u32 rumble_len;         /* +0x3C length of the last one */
	volatile u8 motor[8];            /* +0x40 small (0/1), large (0..255) */
	volatile u32 n_info, n_changed;  /* +0x48 events, of these changed */
	volatile u32 n_ioctl, last_cmd;  /* +0x50 other requests */
	/* +0x58, written by the plugin: 1 = known, then the level as a DualShock 3
	   gives it, 0..5 */
	volatile u8 battery[8];
};
#endif
#endif
