/*
 * Runs xbox/src/ble.c on a PC with the real dongle, through libusb.
 * usage: ble_pc <firmware> <config> <bond file> [seconds [drop]]
 * drop: the dongle forgets the firmware Linux gave it, so that ours is loaded.
 * The bond file holds the controller's key: keep it private.
 * Needs write access to the dongle's /dev/bus/usb node.  Prints no addresses.
 */
#include <libusb-1.0/libusb.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>
#include <time.h>
#include "ble.h"
static libusb_device_handle *h;
static const char *file[3];
static volatile sig_atomic_t quit;
static int dead, pending, nrep, lat[4], rumbling;
static double t_last, t0; static int conns, drops;
static u8 prev[16];

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + t.tv_nsec / 1e9; }
void ble_log(const char *f, ...) { va_list a; printf("[%7.3f] ", now() - t0); va_start(a, f); vprintf(f, a); va_end(a); puts(""); fflush(stdout); }
/* BLE_TRACE=1: message types and results only, no addresses, no keys.  BLE_NOENC=1: skip encryption on every second link, end after six. */
static void trace(const char *w, const u8 *d, u32 l, u32 max) { char s[200] = ""; u32 i; if (!getenv("BLE_TRACE")) return; for (i = 0; i < l && i < max; i++) sprintf(s + 3 * i, "%02x ", d[i]); ble_log("   %s %s(%u)", w, s, l); }
static void on_sent(struct libusb_transfer *t)
{
	if (t->status != LIBUSB_TRANSFER_COMPLETED) ble_log("pc: sending failed, %d", t->status);
	pending--; free(t->buffer); libusb_free_transfer(t);
}
s32 ble_out_command(const u8 *d, u32 l)
{
	struct libusb_transfer *t; u8 *p;
	if (d[1] != 0xfc) trace("command", d, l, 3);
	if (d[0] == 0x19 && d[1] == 0x20 && getenv("BLE_NOENC") && conns % 2 == 0) { ble_log("   not encrypting this time"); return 0; }
	t = libusb_alloc_transfer(0); p = malloc(LIBUSB_CONTROL_SETUP_SIZE + l);
	libusb_fill_control_setup(p, 0x20, 0, 0, 0, l); memcpy(p + LIBUSB_CONTROL_SETUP_SIZE, d, l);
	libusb_fill_control_transfer(t, h, p, on_sent, 0, 2000); pending++;
	return libusb_submit_transfer(t);
}
s32 ble_out_acl(const u8 *d, u32 l)
{
	struct libusb_transfer *t = libusb_alloc_transfer(0); u8 *p = malloc(l); memcpy(p, d, l);
	libusb_fill_bulk_transfer(t, h, 0x02, p, l, on_sent, 0, 2000); pending++;
	return libusb_submit_transfer(t);
}
u32 ble_firmware(u32 c, u32 o, u8 *b, u32 l) { FILE *f = fopen(file[c], "rb"); u32 r = 0; if (f) { if (!fseek(f, o, SEEK_SET)) r = fread(b, 1, l, f); fclose(f); } return r; }
void ble_on_state(s32 s) { static const char *n[] = { "off", "starting", "looking", "connecting", "pairing", "asking what it can do", "READY", "closing", "FAILED" }; ble_log("== %s", n[s]); }
void ble_on_bond(const ble_bond *b) { FILE *f = fopen(file[2], "wb"); if (f) { fwrite(b, sizeof *b, 1, f); fclose(f); } ble_log(b->valid ? "pc: key saved" : "pc: key dropped"); }
void ble_on_battery(u8 p) { ble_log("battery %u %%", p); }
void ble_on_report(const u8 *d, u32 l)
{
	double t = now(), g = (t - t_last) * 1000; u32 i;
	if (nrep++) lat[g < 10 ? 0 : g < 20 ? 1 : g < 100 ? 2 : 3]++;
	t_last = t;
	if (l >= 15 && (memcmp(d + 12, prev + 12, l < 16 ? l - 12 : 4) || nrep == 1)) {
		char s[64] = ""; for (i = 0; i < l && i < 20; i++) sprintf(s + 3 * i, "%02x ", d[i]);
		ble_log("report %d (%u bytes): %s", nrep, l, s);
		if ((d[13] & 1) != (prev[13] & 1)) { rumbling = d[13] & 1; ble_log("rumble %s: %d", rumbling ? "on (A held)" : "off", (int)ble_rumble(rumbling ? 40 : 0, 0)); }
		if ((d[13] & 2) != (prev[13] & 2)) ble_log("light motor (B): %d", (int)ble_rumble(0, d[13] & 2 ? 40 : 0));
	}
	memcpy(prev, d, l < 16 ? l : 16);
}
static void on_event(struct libusb_transfer *t)
{
	if (t->actual_length > 4 && t->buffer[0] == 0x3e && t->buffer[2] == 1 && !t->buffer[3]) conns++;
	if (t->actual_length > 4 && t->buffer[0] == 5 && ++drops >= 6 && getenv("BLE_NOENC")) quit = 1;
	if (t->actual_length > 2 && strchr("\x05\x08\x0e\x0f\x30\x3e", t->buffer[0]) && t->buffer[0] && (t->actual_length == 16 || t->actual_length == t->buffer[1] + 2) && !(t->buffer[0] == 0x3e && t->buffer[2] == 2)) trace("event", t->buffer, t->actual_length, t->buffer[0] == 0x3e ? 6 : 7);
	if (t->status == LIBUSB_TRANSFER_COMPLETED) ble_rx_event(t->buffer, t->actual_length);
	else if (t->status != LIBUSB_TRANSFER_TIMED_OUT) { if (!quit) ble_log("pc: event endpoint, status %d", t->status); dead = 1; return; }
	if (libusb_submit_transfer(t)) dead = 1;
}
static void on_acl(struct libusb_transfer *t)
{
	if (t->actual_length > 8) trace("data", t->buffer, t->actual_length, t->buffer[6] == 6 ? 9 : 14);
	if (t->status == LIBUSB_TRANSFER_COMPLETED) ble_rx_acl(t->buffer, t->actual_length);
	else if (t->status != LIBUSB_TRANSFER_TIMED_OUT) { dead = 1; return; }
	if (libusb_submit_transfer(t)) dead = 1;
}
static void stop(int s) { (void)s; quit = 1; }
int main(int c, char **v)
{
	static u8 eb[16], ab[1024]; ble_bond bond; FILE *f; int have = 0, i, r; double t, last; struct libusb_transfer *te, *ta;
	if (c < 4) return 2;
	for (i = 0; i < 3; i++) file[i] = v[i + 1];
	if ((f = fopen(v[3], "rb"))) { have = fread(&bond, sizeof bond, 1, f) == 1; fclose(f); }
	libusb_init(0); t0 = now(); signal(SIGINT, stop); signal(SIGTERM, stop);
	h = libusb_open_device_with_vid_pid(0, 0x2c4e, 0x0115);
	if (!h) { puts("cannot open the dongle (not there, or no permission)"); return 1; }
	libusb_set_auto_detach_kernel_driver(h, 1);
	if ((r = libusb_claim_interface(h, 0)) || (r = libusb_claim_interface(h, 1))) { printf("claim: %s\n", libusb_error_name(r)); return 1; }
	te = libusb_alloc_transfer(0); libusb_fill_interrupt_transfer(te, h, 0x81, eb, sizeof eb, on_event, 0, 0); libusb_submit_transfer(te);
	ta = libusb_alloc_transfer(0); libusb_fill_bulk_transfer(ta, h, 0x82, ab, sizeof ab, on_acl, 0, 0); libusb_submit_transfer(ta);
	if (c > 5) {                                     /* btrtl.c "drop fw": no answer comes */
		static const u8 forget[] = { 0x66, 0xfc, 0 };
		ble_out_command(forget, 3);
		for (t = now(); now() - t < .4; ) { struct timeval tv = { 0, 10000 }; libusb_handle_events_timeout(0, &tv); }
	}
	ble_start(have ? &bond : 0);
	for (last = now(); !quit && !dead && ble_state() != BLE_FAILED && now() - t0 < (c > 4 ? atof(v[4]) : 60); ) {
		struct timeval tv = { 0, 4000 }; libusb_handle_events_timeout(0, &tv);
		t = now(); if (t - last >= .004) { ble_tick((u32)((t - last) * 1000)); last += (u32)((t - last) * 1000) / 1000.0; }
	}
	quit = 1; printf("reports %d; gaps <10 ms: %d, <20: %d, <100: %d, longer: %d\n", nrep, lat[0], lat[1], lat[2], lat[3]);
	ble_rumble(0, 0); for (i = 0; i < 20 && pending; i++) { struct timeval tv = { 0, 10000 }; libusb_handle_events_timeout(0, &tv); }
	libusb_cancel_transfer(te); libusb_cancel_transfer(ta); for (i = 0; i < 20; i++) { struct timeval tv = { 0, 5000 }; libusb_handle_events_timeout(0, &tv); }
	libusb_free_transfer(te); libusb_free_transfer(ta);
	libusb_reset_device(h); libusb_release_interface(h, 1); libusb_release_interface(h, 0); libusb_close(h); libusb_exit(0); return 0;
}
