/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * rumble.c - a game's rumble requests, for the controller.
 *
 * The kernel refuses rumble for a virtual pad.  The optional kernel part
 * (src/kernel/xk.c in this repository) keeps the request instead; this reads it
 * from there.  Without it nothing happens.  The battery level goes the other way:
 * 8 bytes in the kernel part's own data are the only thing written.
 *
 * Optional settings, read whenever a controller is plugged in: a text file with
 * up to four numbers, "large small push mix": strength of the two motors in
 * percent, the length of the push in milliseconds, and how much of the heavy
 * motor's work the light one takes over (0 = none, 50 = normal).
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
#define XK_BATTERY_OFF 0x58           /* u8 known, u8 level 0..5 */
#define XK_MAGIC      0x58424F584B303031ULL

#define LOOK_MS       1000            /* kernel part not there: look again */
#define GAP_MS        12              /* between two packets */
#define REFRESH_MS    1000            /* the pad stops by itself, see gip_rumble() */
#define REST_MS       60              /* off for so long: the motor stands still */

/* The Xbox motors are stronger than a DualShock 3's, and the heavy one starts
   slowly.  From rest it gets full power for a moment, then the real level.
   Alone it is a dull hum, and games such as GTA V mostly use only the large
   motor.  So weak effects (a dirt road) go mainly to the light motor, and the
   heavy one comes in towards SPLIT and hits hard above it (a crash). */
#define SETTINGS      4
#define FLOOR         10             /* below this the heavy motor hardly turns */
#define SPLIT         128
#define LIGHT_LOW     20             /* the light motor with a mix of 50: from ... */
#define LIGHT_HIGH    45             /* ... to, reached at SPLIT */
#define PUSH_WEAK     60             /* the light motor during the push */
static const u8 defaults[SETTINGS] = { 55, 35, 40, 50 };
static const u8 limits[SETTINGS] = { 100, 100, 200, 100 };
static u8 set[SETTINGS] = { 55, 35, 40, 50 };
static volatile s32 want_settings;

static u64 area;
static u32 look_ms, since;
static u8 sent_strong, sent_weak;
static u32 push_ms, rest_ms;
static u32 logged;
static u32 n_change, n_small, max_large; /* for the log */
static u8 last_small, last_large;

static inline u64 lv2_peek(u64 a)
{
	lv2syscall1(6, a);
	return_to_user_prog(u64);
}

static inline void lv2_poke(u64 a, u64 v)
{
	lv2syscall2(7, a, v);
}

static u64 battery, battery_told;

/* Percent, or more than 100 for "not known". */
void rumble_battery(u32 percent)
{
	u32 level = percent < 10 ? 1 : percent < 30 ? 2 : percent < 50 ? 3 : percent < 80 ? 4 : 5;

	battery = percent > 100 ? 0 : (1ULL << 56) | ((u64)level << 48);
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
	u8 now[SETTINGS];
	s32 fd;

	if (!want_settings)
		return;
	want_settings = 0;
	for (i = 0; i < SETTINGS; i++)
		now[i] = defaults[i];
	if (sysLv2FsOpen(GIPPAD_SETTINGS_PATH, SYS_O_RDONLY, &fd, 0, NULL, 0) == 0) {
		if (sysLv2FsRead(fd, buf, sizeof(buf), &n) != 0 || n > sizeof(buf))
			n = 0;
		sysLv2FsClose(fd);
	}
	for (i = 0; i <= n && k < SETTINGS; i++) {
		if (i < n && buf[i] >= '0' && buf[i] <= '9') {
			v = v > 999 ? v : v * 10 + (u32)(buf[i] - '0');
			digits++;
		} else if (digits) {
			now[k] = (u8)(v > limits[k] ? limits[k] : v);
			k++;
			v = digits = 0;
		}
	}
	for (i = 0; i < SETTINGS; i++)
		set[i] = now[i];
	log_printf("rumble: large %u %%, small %u %%, push %u ms, mix %u %%", set[0], set[1], set[2], set[3]);
}

/* What games asked for since the last call; for the log. */
void rumble_stats(u32 *changes, u32 *small, u32 *large)
{
	*changes = n_change;
	*small = n_small;
	*large = max_large;
	n_change = n_small = max_large = 0;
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
	battery = 0;
	battery_told = ~0ULL;
}

/* Called about every `ms' milliseconds while a controller is attached. */
void rumble_poll(u32 ms)
{
	u64 m;
	u8 strong, weak, large, small, mixed;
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
	if (battery != battery_told) {
		battery_told = battery;
		lv2_poke(area + XK_BATTERY_OFF, battery);
	}
	if (since < GAP_MS)
		return;
	m = lv2_peek(area + XK_MOTOR_OFF);
	large = (u8)(m >> 48);
	small = (u8)(m >> 56) != 0;
	if (small != last_small || large != last_large) {
		n_change++;
		n_small += small && !last_small;
		if (large > max_large)
			max_large = large;
		last_small = small;
		last_large = large;
	}
	if (!large || !set[0])
		strong = 0;
	else if (set[0] <= FLOOR)
		strong = set[0];
	else
		strong = (u8)(FLOOR + large * (set[0] - FLOOR) / 255);
	weak = small ? set[1] : 0;
	mixed = 0;
	if (large && set[0] && set[3]) {
		u32 v = large < SPLIT ? large : SPLIT;

		v = (LIGHT_LOW + v * (LIGHT_HIGH - LIGHT_LOW) / SPLIT) * set[3] / 50;
		mixed = (u8)(v > 100 ? 100 : v);
		if (large < SPLIT)
			strong = (u8)(strong * large / SPLIT);
	}
	if (mixed > weak)
		weak = mixed;
	push = 0;
	if (strong && !sent_strong && rest_ms >= REST_MS)
		push = set[2] * (64u + large) / (64 + 255);      /* shorter for weak effects */
	if (strong && (push || push_ms)) {
		if (large >= SPLIT || !set[3])
			strong = 100;
		if (set[3] && weak < PUSH_WEAK)
			weak = PUSH_WEAK;
	}
	if (strong == sent_strong && weak == sent_weak && (!(strong | weak) || since < REFRESH_MS))
		return;
	if (pad_rumble(strong, weak) != 0)
		return;                       /* busy: the newest value next time */
	sent_strong = strong;
	sent_weak = weak;
	if (push)
		push_ms = push;
	since = 0;
}
