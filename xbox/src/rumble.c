/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * rumble.c - a game's rumble requests, for the controller.
 *
 * The kernel refuses rumble for a virtual pad.  The optional kernel part
 * (src/kernel/xk.c in this repository) keeps the request instead; this reads it
 * from there.  Without it nothing happens.  Only reads kernel memory.
 *
 * Optional settings, read whenever a controller is plugged in: a text file with
 * up to three numbers, "large small push": strength of the two motors in percent
 * and the length of the push in milliseconds.
 */
#include <ppu-lv2.h>
#include <sys/file.h>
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
#define REST_MS       60              /* off for so long: the motor stands still */

/* The Xbox motors are stronger than a DualShock 3's, and the heavy one starts
   slowly.  From rest it gets full power for a moment, then the real level. */
static const u8 defaults[3] = { 55, 35, 40 };
static const u8 limits[3] = { 100, 100, 200 };
static u8 set[3] = { 55, 35, 40 };
static volatile s32 want_settings;

static u64 area;
static u32 look_ms, since;
static u8 sent_strong, sent_weak;
static u32 push_ms, rest_ms;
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

/* Called by the worker, without a lock: this waits for the hard disk. */
void rumble_settings(void)
{
	char buf[64];
	u64 n = 0, i;
	u32 k = 0, v = 0, digits = 0;
	u8 now[3] = { defaults[0], defaults[1], defaults[2] };
	s32 fd;

	if (!want_settings)
		return;
	want_settings = 0;
	if (sysLv2FsOpen(GIPPAD_SETTINGS_PATH, SYS_O_RDONLY, &fd, 0, NULL, 0) == 0) {
		if (sysLv2FsRead(fd, buf, sizeof(buf), &n) != 0 || n > sizeof(buf))
			n = 0;
		sysLv2FsClose(fd);
	}
	for (i = 0; i <= n && k < 3; i++) {
		if (i < n && buf[i] >= '0' && buf[i] <= '9') {
			v = v > 999 ? v : v * 10 + (u32)(buf[i] - '0');
			digits++;
		} else if (digits) {
			now[k] = (u8)(v > limits[k] ? limits[k] : v);
			k++;
			v = digits = 0;
		}
	}
	for (i = 0; i < 3; i++)
		set[i] = now[i];
	log_printf("rumble: large %u %%, small %u %%, push %u ms", set[0], set[1], set[2]);
}

/* A controller was plugged in: its motors are off. */
void rumble_reset(void)
{
	sent_strong = sent_weak = 0;
	look_ms = 0;
	since = REFRESH_MS;
	area = 0;
	push_ms = 0;
	rest_ms = REST_MS;
	want_settings = 1;
}

/* Called about every `ms' milliseconds while a controller is attached. */
void rumble_poll(u32 ms)
{
	u64 m;
	u8 strong, weak, large;
	u32 push;

	if (since < REFRESH_MS)
		since += ms;
	push_ms = push_ms > ms ? push_ms - ms : 0;
	if (sent_strong)
		rest_ms = 0;
	else if (rest_ms < REST_MS)
		rest_ms += ms;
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
	strong = (u8)((large * set[0] + 254) / 255);
	weak = (u8)(m >> 56) ? set[1] : 0;
	push = 0;
	if (strong && !sent_strong && rest_ms >= REST_MS)
		push = set[2];
	if (strong && (push || push_ms))
		strong = 100;
	if (strong == sent_strong && weak == sent_weak && (!(strong | weak) || since < REFRESH_MS))
		return;
	if (gip_rumble(strong, weak) != 0)
		return;                       /* busy: the newest value next time */
	sent_strong = strong;
	sent_weak = weak;
	if (push)
		push_ms = push;
	since = 0;
}
