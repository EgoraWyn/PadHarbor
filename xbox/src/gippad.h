/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * gippad.h - everything the source files share.
 *
 * From https://github.com/YouSsefDjOGeek/ps3-gippad-gamesir-ge7-se (284ee87, GPL-2.0),
 * changed for the Xbox Series X|S controller (USB 045e:0b12).
 *
 * gippad makes a wired Xbox One protocol ("GIP") pad a PS3 controller from
 * inside the XMB.  Design and the facts measured on the
 * console: the design document in the repository above.
 *
 *   bt.c    the same controller over a Bluetooth LE dongle (ble.c, p256.c)
 *   usb.c   claims the device through cellUsbd, runs the read loop and out queue
 *   gip.c   speaks the Xbox One protocol: init packets, input, guide button
 *   vpad.c  registers a virtual PS3 pad and inserts data into it
 *   padtype.c  makes games accept the virtual pad (kernel memory, 4.93 only)
 *   rumble.c  passes a game's rumble on, if the kernel part is loaded
 *   log.c   appends lines to GIPPAD_LOG_PATH
 *   start.c  safety switch for automatic starts, loads the kernel parts
 *   main.c  module entry points and the worker thread
 */
#ifndef GIPPAD_H
#define GIPPAD_H

#include <ppu-types.h>
#include <ppu-asm.h>     /* __get_opd32, opd32 */
#include <usb/usb.h>     /* descriptor structs, usbDeviceRequest, USB_* constants */
#include <io/pad.h>      /* padData (= CellPadData), PAD_BUTTON_OFFSET_*, PAD_CTRL_*, PAD_SETTINGS_* */

/* ---- the device ---------------------------------------------------------- */

#define GIPPAD_VID 0x045e
#define GIPPAD_PID 0x0b12   /* Xbox Series X|S controller, model 1914 */

/* Measured on the PS3 (spec, "Facts established on the hardware"): the GIP
   interface is interface 0 alt 0, interrupt endpoints 0x82 in / 0x02 out,
   64-byte packets.  usb.c finds the endpoints by walking the descriptors and
   logs them; these are the values the log is expected to show. */
#define GIPPAD_EP_IN_EXPECTED  0x82
#define GIPPAD_EP_OUT_EXPECTED 0x02
#define GIPPAD_PACKET_MAX      64

/* Everything PadHarbor keeps on the hard disk. */
#define PH_FOLDER            "/dev_hdd0/padharbor"
#define PH_GUARD_PATH        PH_FOLDER "/guard.txt"         /* start.c */
#define GIPPAD_LOG_PATH      PH_FOLDER "/log.txt"
#define GIPPAD_OLD_LOG_PATH  PH_FOLDER "/log_previous.txt"
#define GIPPAD_SETTINGS_PATH PH_FOLDER "/rumble.txt"
/* the dongle's firmware (linux-firmware, rtl_bt/) and the pairing: its key is
   private to this console */
#define BT_FIRMWARE_PATH     PH_FOLDER "/rtl8761bu_fw.bin"
#define BT_CONFIG_PATH       PH_FOLDER "/rtl8761bu_config.bin"
#define BT_KEY_PATH          PH_FOLDER "/key.bin"

/* ---- decoded controller state ------------------------------------------- */

/* Xbox names; the Xbox -> PS3 mapping is vpad.c's job. */
#define PAD_BTN_A      (1u << 0)
#define PAD_BTN_B      (1u << 1)
#define PAD_BTN_X      (1u << 2)
#define PAD_BTN_Y      (1u << 3)
#define PAD_BTN_LB     (1u << 4)
#define PAD_BTN_RB     (1u << 5)
#define PAD_BTN_LS     (1u << 6)   /* left stick click */
#define PAD_BTN_RS     (1u << 7)   /* right stick click */
#define PAD_BTN_VIEW   (1u << 8)   /* the two-windows button */
#define PAD_BTN_MENU   (1u << 9)   /* the three-lines button */
#define PAD_BTN_UP     (1u << 10)
#define PAD_BTN_DOWN   (1u << 11)
#define PAD_BTN_LEFT   (1u << 12)
#define PAD_BTN_RIGHT  (1u << 13)
#define PAD_BTN_GUIDE  (1u << 14)  /* the Xbox button; arrives in its own packet */

typedef struct {
	u32 buttons;            /* PAD_BTN_* */
	u16 lt, rt;             /* triggers, 0..1023 */
	s16 lx, ly, rx, ry;     /* sticks, signed; GIP: right and UP are positive */
} pad_state;

/* ---- cellUsbd (libusbd.sprx, export library "cellUsbd") ----------------- */

/* CellUsbdLddOps as libusbd reads it: four 32-bit words (Sony's compiler has
   32-bit pointers; ATTRIBUTE_PRXPTR gives the same layout here).  The three
   callbacks are addresses of Sony's 8-byte {code32, toc32} function
   descriptors, not PSL1GHT's 24-byte ones: the XMB's libraries call through
   the 8-byte form, and a plain PSL1GHT function pointer makes them jump to
   address 0 (PRX.md, "Callbacks").  Same layout as usbLddOpsEx in PSL1GHT's
   ppu/sprx/libusb/usb_wrapper.c. */
typedef struct {
	const char *name   ATTRIBUTE_PRXPTR;
	opd32      *probe  ATTRIBUTE_PRXPTR;
	opd32      *attach ATTRIBUTE_PRXPTR;
	opd32      *detach ATTRIBUTE_PRXPTR;
} CellUsbdLddOps;

/* The 8-byte descriptor of a function, for every callback handed to cellUsbd.
   prxgen fills the {code32, toc32} word at offset 16 of each descriptor when
   it builds the module (PRX.md, "prxgen build"); __get_opd32 is its address. */
#define OPD32(fn) ((opd32 *)__get_opd32(fn))

/* Completion callback of a transfer: result (0 = ok), bytes moved, our arg. */
typedef void (*usb_done_fn)(s32 result, s32 count, void *arg);

/* Return values of the LDD callbacks (cell/usbd.h).  PSL1GHT does not ship
   the header; these are the SDK's values, used by name in ps3xpad and webMAN. */
#define CELL_USBD_PROBE_SUCCEEDED    0
#define CELL_USBD_PROBE_FAILED      -1
#define CELL_USBD_ATTACH_SUCCEEDED   0
#define CELL_USBD_ATTACH_FAILED     -1
#define CELL_USBD_DETACH_SUCCEEDED   0
#define CELL_USBD_DETACH_FAILED     -1

/* Error codes ps3xpad met (cell/usbd_error.h): not initialized yet (early at
   boot), and an LDD with the same name or VID/PID is already registered. */
#define CELL_USBD_ERROR_NOT_INITIALIZED        ((s32)0x80110001)
#define CELL_USBD_ERROR_LDD_ALREADY_REGISTERED ((s32)0x80110006)

/* Imported by Sony's names through stub/cellUsbd/cellUsbd.nids.  The transfer
   calls take the callback as a 32-bit descriptor pointer (what PSL1GHT's
   libusb calls the Ex form): always pass OPD32(callback). */
s32   cellUsbdRegisterExtraLdd(CellUsbdLddOps *ops, u16 vid, u16 pid);
s32   cellUsbdUnregisterExtraLdd(CellUsbdLddOps *ops);
void *cellUsbdScanStaticDescriptor(s32 dev_id, void *start, u8 type);
s32   cellUsbdOpenPipe(s32 dev_id, usbEndpointDescriptor *ep);   /* NULL: the control pipe */
s32   cellUsbdClosePipe(s32 pipe_id);
s32   cellUsbdInterruptTransfer(s32 pipe_id, void *buf, s32 len, opd32 *cb, void *arg);
s32   cellUsbdBulkTransfer(s32 pipe_id, void *buf, s32 len, opd32 *cb, void *arg);
s32   cellUsbdControlTransfer(s32 pipe_id, usbDeviceRequest *req, void *buf, opd32 *cb, void *arg);

/* ---- cellPad (export library "sys_io") ---------------------------------- */

/* padData from <io/pad.h> is Sony's CellPadData: s32 len, then 64 u16s. */
#define PAD_CTRL_LDD_PS  (1 << 0)   /* button[0]: the PS button of an LDD pad (libpad_dbg.h; webMAN vpad.h) */
#define PAD_DATA_LEN     24         /* u16 entries filled, offsets 0..23 (ps3xpad xpad_read_report) */

/* Imported by Sony's names through stub/sys_io/sys_io.nids. */
s32 cellPadLddRegisterController(void);
s32 cellPadLddUnregisterController(s32 handle);
s32 cellPadLddGetPortNo(s32 handle);
s32 cellPadLddDataInsert(s32 handle, padData *data);
s32 cellPadSetPortSetting(u32 port, u32 setting);

/* ---- log.c -------------------------------------------------------------- */

void log_init(void);
void log_shutdown(void);
void log_printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void log_hex(const char *tag, const u8 *data, u32 len);

/* ---- start.c ------------------------------------------------------------ */

s32  start_allowed(void);                    /* starts the log as well */
void start_kernel_parts(void);
void start_went_well(void);

/* ---- usb.c -------------------------------------------------------------- */

s32  usb_register(void);                     /* claim VID/PID with cellUsbd */
void usb_unregister(void);                   /* detach, close, unregister */
s32  usb_send(const u8 *data, u32 len);      /* queue a packet on the OUT endpoint */
s32  usb_out_idle(void);                     /* nothing queued or in flight */

/* There is one virtual pad.  The cable has priority over Bluetooth; the lock is
   the one for all device state and is recursive. */
enum { PAD_NOBODY, PAD_CABLE, PAD_BLUETOOTH };
void pad_lock(void);
void pad_unlock(void);
s32  pad_owner(void);
void pad_take(s32 who);                      /* registers it if needed */
void pad_give_up(s32 who);                   /* with the lock held */
s32  pad_rumble(u8 strong, u8 weak);         /* 0..100; 0 = sent */

/* ---- bt.c --------------------------------------------------------------- */

void bt_register(void);
void bt_unregister(void);
void bt_work(u32 ms);

/* ---- gip.c -------------------------------------------------------------- */

void gip_reset(void);                        /* forget the previous pad's state */
void gip_on_attach(void);                    /* send the init sequence */
s32 gip_tick(void);     /* once a second, see gip.c */
s32 gip_rumble(u8 strong, u8 weak);          /* 0..100; 0 = sent */
void rumble_reset(void);                     /* see rumble.c */
void rumble_poll(u32 ms);
void rumble_settings(void);
void rumble_battery(u32 percent);            /* shown by the PS3 */
void rumble_stats(u32 *changes, u32 *small, u32 *large);
void usb_repeat(u32 ms);
void vpad_repeat(u32 ms);
s32 padtype_apply(s32 handle);   /* see padtype.c */
void usb_tick(void);    /* once a second, see usb.c */
void gip_handle_packet(const u8 *data, u32 len);

/* ---- vpad.c ------------------------------------------------------------- */

s32  vpad_connect(void);                     /* register the virtual pad */
void vpad_disconnect(void);                  /* unregister it */
/* The next three with usb.c's lock held. */
void vpad_release(void);                     /* unplugged: keep it for a while */
s32  vpad_resume(void);                      /* plugged in again: 1 = still there */
void vpad_hold(u32 ms);
void vpad_update(const pad_state *s);        /* insert one report */

#endif /* GIPPAD_H */
