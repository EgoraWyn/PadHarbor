/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * start.c - starting safely, and the two kernel parts.
 *
 * PadHarbor may start with HEN each time.  A console that freezes then must not
 * freeze at every start, so a marker file goes "1" on the disk before anything is
 * touched and "0" once the start has gone well for three minutes, or when the plugin
 * is stopped properly.  A start that finds "1" does nothing.
 *
 * The kernel parts (src/kernel: DualSense, Xbox) are inside this module.  They check
 * the kernel themselves, refuse anything but 4.93 CEX and refuse a second load.
 */
#include <string.h>
#include <ppu-lv2.h>
#include <sys/file.h>
#include <vsh/vsh.h>
#include "gippad.h"

#define ENOENT_LV2     ((s32)0x80010006)
#define FILE_MODE      0666

/* kernel_parts.S */
extern const u8 part_dualsense[], part_dualsense_end[], part_xbox[], part_xbox_end[];

#define LV2(x)         (0x8000000000000000ULL + (x))
/* table entry -> what is there while the part is not loaded */
#define DUALSENSE_SLOT LV2(0x356F10)
#define DUALSENSE_ORIG LV2(0x319A50)
#define XBOX_SLOT      LV2(0x366658)
#define XBOX_ORIG      LV2(0x342100)

static s32 marked;             /* we wrote "1" */

static inline u64 lv2_peek(u64 a)
{
	lv2syscall1(6, a);
	return_to_user_prog(u64);
}

/* Cobra: copies the image into kernel memory and calls it */
static inline s32 run_payload(const void *image, u32 size, u64 *where)
{
	lv2syscall4(8, 0x6CE1, (u64)(uintptr_t)image, size, (u64)(uintptr_t)where);
	return_to_user_prog(s32);
}

/* first character of a file; 'n' = no such file, '?' = anything unclear */
static int first_char(const char *path)
{
	static u8 c;
	s32 fd, r = sysLv2FsOpen(path, SYS_O_RDONLY, &fd, 0, NULL, 0);
	u64 n = 0;

	if (r == ENOENT_LV2)
		return 'n';
	if (r != 0)
		return '?';
	c = 0;
	r = sysLv2FsRead(fd, &c, 1, &n);
	sysLv2FsClose(fd);
	return r != 0 || n != 1 ? '?' : c;
}

static s32 exists(const char *path)
{
	s32 fd;

	if (sysLv2FsOpen(path, SYS_O_RDONLY, &fd, 0, NULL, 0) != 0)
		return 0;
	sysLv2FsClose(fd);
	return 1;
}

/* 0 = it is on the disk */
static s32 mark(const char *text)
{
	s32 fd, bad;
	u64 n = 0, len = strlen(text);

	if (sysLv2FsOpen(PH_GUARD_PATH, SYS_O_WRONLY | SYS_O_CREAT | SYS_O_TRUNC, &fd, FILE_MODE, NULL, 0) != 0)
		return -1;
	bad = sysLv2FsWrite(fd, text, len, &n) != 0 || n != len;
	bad |= sysLv2FsFsync(fd) != 0;
	bad |= sysLv2FsClose(fd) != 0;
	return bad ? -1 : 0;
}

/* 1 = go on.  Before the log exists: the folder is made here. */
s32 start_allowed(void)
{
	int c;

	sysLv2FsMkdir(PH_FOLDER, 0777);          /* usually there already */
	log_init();
	if (exists("/dev_usb000/PADHARBOR_OFF.txt") || exists("/dev_usb001/PADHARBOR_OFF.txt")) {
		log_printf("start: switched off by the USB stick");
		vshNotify("PadHarbor is switched off by the USB stick");
		return 0;
	}
	c = first_char(PH_GUARD_PATH);
	if (c != 'n' && c != '0') {
		log_printf("start: the last start did not finish (%c), nothing is loaded", c >= ' ' && c < 127 ? c : '?');
		vshNotify("PadHarbor is off: the last start froze or was cut short. Delete " PH_GUARD_PATH " to switch it on");
		return 0;
	}
	if (mark("1 starting. If this stays, the last start froze or was cut short and PadHarbor is off. "
	         "Delete this file to switch it on again.\n") != 0) {
		log_printf("start: cannot write the marker, nothing is loaded");
		vshNotify("PadHarbor cannot write to the hard disk and stays off");
		return 0;
	}
	marked = 1;
	return 1;
}

/* Three minutes without a freeze, or a proper stop. */
void start_went_well(void)
{
	if (!marked)
		return;
	marked = 0;
	if (mark("0 ok: the last start went well\n") != 0)
		log_printf("start: the marker could not be cleared");
	else
		log_printf("start: went well");
}

static void part(const char *name, const u8 *image, const u8 *end, u64 slot, u64 orig)
{
	static u64 where;
	u64 now = lv2_peek(slot);
	s32 r;

	if (now != orig) {
		log_printf("start: %s: %s", name, now >= LV2(0x352230) && now < LV2(0x10000000) ?
		           "loaded already" : "other firmware, left out");
		return;
	}
	where = 0;
	r = run_payload(image, (u32)(end - image), &where);
	now = lv2_peek(slot);
	log_printf("start: %s: %s (%d)", name, now != orig ? "loaded" : "refused", r);
}

void start_kernel_parts(void)
{
	part("DualSense part", part_dualsense, part_dualsense_end, DUALSENSE_SLOT, DUALSENSE_ORIG);
	part("Xbox part", part_xbox, part_xbox_end, XBOX_SLOT, XBOX_ORIG);
}
