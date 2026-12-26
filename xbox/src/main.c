/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * main.c - module entry points and the worker thread.
 *
 * module_start and module_stop run on the plugin loader's thread: 4 KiB of
 * stack, no TLS, a poisoned return address (PRX.md, "The loader's thread").
 * They therefore only start and stop the worker.  The worker lets the XMB
 * settle, registers the USB driver and then idles: everything else happens in
 * cellUsbd's callbacks (usb.c).  On a stop request the worker tears the device
 * down itself before returning, so module_stop's stack use is just the join.
 *
 * Shape: PSL1GHT templates/vsh-plugin/source/main.c.
 */
#include <sys/moduleexport.h>
#include <sys/systime.h>
#include <vsh/vsh.h>
#include <vsh/plugin.h>
#include <ppu-lv2.h>
#include "gippad.h"
#include "ble.h"

SYS_MODULE_INFO(padharbor, 0, 0, 1);
SYS_MODULE_START(gippad_start);
SYS_MODULE_STOP(gippad_stop);

static vsh_plugin_thread worker;

/* Sleep in short steps so a stop request is seen within 100 ms (template). */
static int pause_ms(vsh_plugin_thread *t, u32 ms)
{
	while (ms > 0 && !vshPluginShouldStop(t)) {
		u32 step = ms < 100 ? ms : 100;

		sysUsleep(step * 1000);
		ms -= step;
	}
	return !vshPluginShouldStop(t);
}

/* degrees; the call webMAN uses for its display.  0 = CPU, 1 = RSX */
static u32 temperature(u32 which)
{
	static u32 raw;

	raw = 0;
	{
		lv2syscall2(383, which, (u64)(uintptr_t)&raw);
		(void)p1;
	}
	return raw >> 24;
}

/* One line a minute: after a hang or a freeze it shows how far things went,
   without anybody asking the console while a game runs. */
static void minute(void)
{
	static const char *const who[] = { "none", "cable", "Bluetooth" };
	u32 changes, small, large;

	rumble_stats(&changes, &small, &large);
	log_printf("alive: CPU %u, RSX %u degrees, pad %s, ble %d, %u reports",
	           temperature(0), temperature(1), who[pad_owner()], ble_state(), ble_reports());
	if (changes)
		log_printf("alive: rumble %u changes, small motor %u times, large up to %u", changes, small, large);
}

static void run(vsh_plugin_thread *t)
{
	s32 r = 0, attempt, seconds = 0, minutes = 0;

	if (!start_allowed())
		goto quiet;
	log_printf("PadHarbor loaded; waiting 5 s");

	/* ps3xpad's lesson: loaded from boot_plugins.txt, cellUsbd may still be
	   coming up (0x80110001) and the notification service may not show
	   messages yet; 10 s is the margin the webMAN-era plugins use.  Loaded
	   by hand through webMAN the wait is unnecessary but harmless. */
	if (!pause_ms(t, 5000))
		goto out;
	start_kernel_parts();

	/* A bounded retry on "not initialized" only (ps3xpad does the same); any
	   other code is final.  Nothing here can spin. */
	for (attempt = 0;; attempt++) {
		r = usb_register();
		if (r != CELL_USBD_ERROR_NOT_INITIALIZED || attempt >= 3)
			break;
		log_printf("usb: cellUsbd not initialized yet, retrying in 3 s (%d/3)", attempt + 1);
		if (!pause_ms(t, 3000))
			goto out;
	}
	if (r != 0) {
		vshNotify("PadHarbor: USB registration failed, see " GIPPAD_LOG_PATH "");
		goto out;   /* the module stays loaded but inert; unload it with webMAN */
	}
	vshNotify("PadHarbor is on");

	/* Input arrives through cellUsbd's callbacks; this only repeats it. */
	for (attempt = 0; !vshPluginShouldStop(t); attempt++) {
		sysUsleep(4000);
		usb_repeat(4);
		bt_work(4);
		rumble_settings();
		if (attempt >= 250) {
			attempt = 0;
			usb_tick();
			if (++seconds >= 60) {
				seconds = 0;
				minute();
				if (++minutes == 3)
					start_went_well();
			}
		}
	}

out:
	usb_unregister();   /* detaches the pad, closes the pipes, unregisters the LDD */
	start_went_well();
	log_printf("PadHarbor stopped");
quiet:
	log_shutdown();
}

int gippad_start(size_t args, void *argp)
{
	(void)args;
	(void)argp;
	/* On the loader's thread: start the worker and return at once. */
	vshPluginThreadStart(&worker, run, 1000, 0x4000, "padharbor");
	return SYS_PRX_RESIDENT;
}

int gippad_stop(size_t args, void *argp)
{
	(void)args;
	(void)argp;
	/* Asks run() to finish and joins it; the device teardown happens there. */
	vshPluginThreadStop(&worker);
	return SYS_PRX_STOP_OK;
}
