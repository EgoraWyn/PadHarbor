/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * rumble.c - a game's rumble requests, for the controller.
 *
 * The kernel refuses rumble for a virtual pad.  The optional kernel part
 * (src/kernel/xk.c in this repository) keeps the request instead; this reads it
 * from there.  Without it nothing happens.  Only reads kernel memory.
 */
#include <ppu-lv2.h>
#include "gippad.h"

/* src/kernel/xk.h: the table entry points to the kernel part's data */
#define XK_VT_IOCTL   0x8000000000366658ULL
#define XK_HEAP       0x8000000000352230ULL
#define XK_HEAP_END   0x8000000010000000ULL
#define XK_MAGIC_OFF  0x30
#define XK_MOTOR_OFF  0x40            /* u8 small (0 or not), u8 large (0..255) */
#define XK_MAGIC      0x58424F584B303031ULL

#define LOOK_MS       1000            /* kernel part not there: look again */
#define GAP_MS        12              /* between two packets */
#define REFRESH_MS    1000            /* the pad stops by itself, see gip_rumble() */
#define MOTOR_MAX     100
#define SMALL_LEVEL   60              /* a DualShock 3's small motor is on or off */

static u64 area;
static u32 look_ms, since;
static u8 sent_strong, sent_weak;
static u32 logged;

static inline u64 lv2_peek(u64 a)
{
	lv2syscall1(6, a);
	return_to_user_prog(u64);
}

static void look(void)
{
	u64 p = lv2_peek(XK_VT_IOCTL);

	area = 0;
	if (p >= XK_HEAP && p < XK_HEAP_END && (p & 7) == 0 && lv2_peek(p + XK_MAGIC_OFF) == XK_MAGIC)
		area = p;
	if (area && !logged) {
		logged = 1;
		log_printf("rumble: kernel part found");
	}
}

/* A controller was plugged in: its motors are off. */
void rumble_reset(void)
{
	sent_strong = sent_weak = 0;
	look_ms = 0;
	since = REFRESH_MS;
	area = 0;
}

/* Called about every `ms' milliseconds while a controller is attached. */
void rumble_poll(u32 ms)
{
	u64 m;
	u8 strong, weak, large;

	if (since < REFRESH_MS)
		since += ms;
	if (!area) {
		if (look_ms > ms) {
			look_ms -= ms;
			return;
		}
		look_ms = LOOK_MS;
		look();
		if (!area)
			return;
	}
	if (since < GAP_MS)
		return;
	m = lv2_peek(area + XK_MOTOR_OFF);
	large = (u8)(m >> 48);
	strong = (u8)((large * MOTOR_MAX + 254) / 255);
	weak = (u8)(m >> 56) ? SMALL_LEVEL : 0;
	if (strong == sent_strong && weak == sent_weak && (!(strong | weak) || since < REFRESH_MS))
		return;
	if (gip_rumble(strong, weak) != 0)
		return;                       /* busy: the newest value next time */
	sent_strong = strong;
	sent_weak = weak;
	since = 0;
}
