/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * bt.c - the controller over a Bluetooth LE USB dongle: cellUsbd on one side,
 * ble.c (which knows Bluetooth) on the other.
 *
 * Threads as in usb.c, with the same lock: cellUsbd's callbacks bring data, the
 * plugin's worker calls bt_work() every few milliseconds.  Files are only touched
 * by the worker.
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/systime.h>
#include <vsh/vsh.h>
#include "gippad.h"
#include "ble.h"

#define DONGLE_VID 0x2c4e            /* Mercusys MA530, RTL8761BU */
#define DONGLE_PID 0x0115

#define CMD_DEPTH  4
#define CMD_LEN    258
#define ACL_DEPTH  16
#define ACL_LEN    32
#define FW_MAX     65536
#define ERR_LIMIT  8

typedef struct {
	u8 buf[64] __attribute__((aligned(16)));
	s32 pipe, len, bulk;
	u32 errors;
} in_pipe;

static struct {
	s32 dev_id;
	s32 ctrl, out;
	in_pipe ev, acl;
	volatile s32 closing, pending;

	usbDeviceRequest setcfg, req;
	u8 cmd[CMD_DEPTH][CMD_LEN] __attribute__((aligned(16)));
	u32 cmd_len[CMD_DEPTH], cmd_head, cmd_count;
	s32 cmd_busy;
	u8 pkt[ACL_DEPTH][ACL_LEN] __attribute__((aligned(16)));
	u32 pkt_len[ACL_DEPTH], pkt_head, pkt_count;
	s32 pkt_busy;

	s32 start, came, went;       /* for the worker */
	u32 quiet_ms;                /* gone, but not reported yet */
	u32 logged;
} bt;

static u32 generation;
#define CB_ARG        ((void *)(uintptr_t)generation)
#define CB_STALE(arg) ((u32)(uintptr_t)(arg) != generation || bt.dev_id < 0)

static CellUsbdLddOps ops;
static s32 registered;
static u8 fw_data[FW_MAX], cfg_data[64];
static u32 fw_len, cfg_len;
static ble_bond bond;
static s32 bond_changed;

static u16 le16(const void *p)
{
	const u8 *b = (const u8 *)p;

	return (u16)(b[0] | (b[1] << 8));
}

/* ---- out ------------------------------------------------------------------- */

static void on_command_done(s32 result, s32 count, void *arg);
static void on_packet_done(s32 result, s32 count, void *arg);

static void trouble(const char *what, s32 r)
{
	if (bt.logged++ < 10)
		log_printf("bt: %s (0x%08x)", what, (u32)r);
}

/* Both with the lock held. */
static void next_command(void)
{
	s32 r;

	if (bt.cmd_busy || !bt.cmd_count || bt.closing)
		return;
	/* the class request that carries an HCI command */
	bt.req.bmRequestType = 0x20;
	bt.req.bRequest = 0;
	bt.req.wValue = 0;
	bt.req.wIndex = 0;
	bt.req.wLength = (u16)bt.cmd_len[bt.cmd_head];
	bt.cmd_busy = 1;
	bt.pending++;
	r = cellUsbdControlTransfer(bt.ctrl, &bt.req, bt.cmd[bt.cmd_head], OPD32(on_command_done), CB_ARG);
	if (r != 0) {                    /* ble.c notices the missing answer */
		trouble("command not sent", r);
		bt.pending--;
		bt.cmd_busy = 0;
		bt.cmd_head = (bt.cmd_head + 1) % CMD_DEPTH;
		bt.cmd_count--;
	}
}

static void next_packet(void)
{
	s32 r;

	if (bt.pkt_busy || !bt.pkt_count || bt.closing)
		return;
	bt.pkt_busy = 1;
	bt.pending++;
	r = cellUsbdBulkTransfer(bt.out, bt.pkt[bt.pkt_head], (s32)bt.pkt_len[bt.pkt_head], OPD32(on_packet_done), CB_ARG);
	if (r != 0) {
		trouble("packet not sent", r);
		bt.pending--;
		bt.pkt_busy = 0;
		bt.pkt_head = (bt.pkt_head + 1) % ACL_DEPTH;
		bt.pkt_count--;
	}
}

static void on_command_done(s32 result, s32 count, void *arg)
{
	(void)count;
	pad_lock();
	if (!CB_STALE(arg)) {
		if (result != 0)
			trouble("command failed", result);
		bt.cmd_busy = 0;
		if (bt.cmd_count) {
			bt.cmd_head = (bt.cmd_head + 1) % CMD_DEPTH;
			bt.cmd_count--;
		}
		next_command();
		bt.pending--;
	}
	pad_unlock();
}

static void on_packet_done(s32 result, s32 count, void *arg)
{
	(void)count;
	pad_lock();
	if (!CB_STALE(arg)) {
		if (result != 0)
			trouble("packet failed", result);
		bt.pkt_busy = 0;
		if (bt.pkt_count) {
			bt.pkt_head = (bt.pkt_head + 1) % ACL_DEPTH;
			bt.pkt_count--;
		}
		next_packet();
		bt.pending--;
	}
	pad_unlock();
}

s32 ble_out_command(const u8 *data, u32 len)
{
	u32 i;

	if (bt.dev_id < 0 || bt.closing || len > CMD_LEN || bt.cmd_count >= CMD_DEPTH)
		return -1;
	i = (bt.cmd_head + bt.cmd_count) % CMD_DEPTH;
	memcpy(bt.cmd[i], data, len);
	bt.cmd_len[i] = len;
	bt.cmd_count++;
	next_command();
	return 0;
}

s32 ble_out_acl(const u8 *data, u32 len)
{
	u32 i;

	if (bt.dev_id < 0 || bt.closing || len > ACL_LEN || bt.pkt_count >= ACL_DEPTH)
		return -1;
	i = (bt.pkt_head + bt.pkt_count) % ACL_DEPTH;
	memcpy(bt.pkt[i], data, len);
	bt.pkt_len[i] = len;
	bt.pkt_count++;
	next_packet();
	return 0;
}

/* ---- in -------------------------------------------------------------------- */

static void on_event_done(s32 result, s32 count, void *arg);
static void on_acl_done(s32 result, s32 count, void *arg);

/* One packet of the endpoint per transfer: a transfer that ends exactly with a
   full packet would otherwise wait for more.  ble.c puts them together. */
static void submit(in_pipe *p)
{
	s32 r;

	if (bt.closing)
		return;
	bt.pending++;
	if (p->bulk)
		r = cellUsbdBulkTransfer(p->pipe, p->buf, p->len, OPD32(on_acl_done), CB_ARG);
	else
		r = cellUsbdInterruptTransfer(p->pipe, p->buf, p->len, OPD32(on_event_done), CB_ARG);
	if (r != 0) {
		bt.pending--;
		trouble("read not started", r);
	}
}

static void in_done(in_pipe *p, s32 result, s32 count, void *arg)
{
	pad_lock();
	if (!CB_STALE(arg)) {
		if (!bt.closing) {
			if (result == 0) {
				p->errors = 0;
				if (count > 0 && count <= (s32)sizeof(p->buf)) {
					if (p->bulk)
						ble_rx_acl(p->buf, (u32)count);
					else
						ble_rx_event(p->buf, (u32)count);
				}
			} else {
				p->errors++;
				trouble("read failed", result);
			}
			if (p->errors < ERR_LIMIT)
				submit(p);
		}
		bt.pending--;
	}
	pad_unlock();
}

static void on_event_done(s32 result, s32 count, void *arg) { in_done(&bt.ev, result, count, arg); }
static void on_acl_done(s32 result, s32 count, void *arg)   { in_done(&bt.acl, result, count, arg); }

/* ---- what ble.c reports ------------------------------------------------------ */

void ble_log(const char *fmt, ...)
{
	char s[160];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(s, sizeof(s), fmt, ap);
	va_end(ap);
	log_printf("%s", s);
}

u32 ble_firmware(u32 config, u32 offset, u8 *buf, u32 len)
{
	const u8 *src = config ? cfg_data : fw_data;
	u32 have = config ? cfg_len : fw_len;

	if (offset >= have)
		return 0;
	if (len > have - offset)
		len = have - offset;
	memcpy(buf, src + offset, len);
	return len;
}

void ble_on_bond(const ble_bond *b)
{
	bond = *b;
	bond_changed = 1;
}

void ble_on_battery(u8 percent)
{
	log_printf("bt: battery %u %%", percent);
	if (pad_owner() == PAD_BLUETOOTH)
		rumble_battery(percent);
}

void ble_on_state(s32 state)
{
	if (state == BLE_READY)
		bt.came = 1;
	else if (ble_state() == BLE_READY) {
		bt.came = 0;
		bt.went = 1;
	}
	if (state == BLE_SCAN)
		log_printf("bt: looking for the controller");
	if (state == BLE_FAILED)
		log_printf("bt: given up; plug the dongle in again");
}

/* The 16 bytes of input report 1, as the controller sends them over Bluetooth
   (firmware 5.23): sticks 0..65535 with down positive, triggers 0..1023, d-pad
   1..8 clockwise from up. */
s32 bt_parse(const u8 *d, u32 len, pad_state *s)
{
	static const u32 hat[9] = {
		0, PAD_BTN_UP, PAD_BTN_UP | PAD_BTN_RIGHT, PAD_BTN_RIGHT, PAD_BTN_RIGHT | PAD_BTN_DOWN,
		PAD_BTN_DOWN, PAD_BTN_DOWN | PAD_BTN_LEFT, PAD_BTN_LEFT, PAD_BTN_LEFT | PAD_BTN_UP
	};
	u32 b = 0;
	s32 y;

	if (len < 15)
		return -1;
	s->lx = (s16)(le16(d) - 32768);
	y = 32768 - le16(d + 2);
	s->ly = (s16)(y > 32767 ? 32767 : y);
	s->rx = (s16)(le16(d + 4) - 32768);
	y = 32768 - le16(d + 6);
	s->ry = (s16)(y > 32767 ? 32767 : y);
	s->lt = le16(d + 8) & 0x3ff;
	s->rt = le16(d + 10) & 0x3ff;
	if (d[12] <= 8)
		b |= hat[d[12]];
	if (d[13] & 0x01) b |= PAD_BTN_A;
	if (d[13] & 0x02) b |= PAD_BTN_B;
	if (d[13] & 0x08) b |= PAD_BTN_X;
	if (d[13] & 0x10) b |= PAD_BTN_Y;
	if (d[13] & 0x40) b |= PAD_BTN_LB;
	if (d[13] & 0x80) b |= PAD_BTN_RB;
	if (d[14] & 0x04) b |= PAD_BTN_VIEW;
	if (d[14] & 0x08) b |= PAD_BTN_MENU;
	if (d[14] & 0x10) b |= PAD_BTN_GUIDE;
	if (d[14] & 0x20) b |= PAD_BTN_LS;
	if (d[14] & 0x40) b |= PAD_BTN_RS;
	if (len >= 16 && (d[15] & 1)) b |= PAD_BTN_VIEW;     /* Share, as with the cable */
	s->buttons = b;
	return 0;
}

void ble_on_report(const u8 *data, u32 len)
{
	pad_state s;

	if (pad_owner() == PAD_BLUETOOTH && bt_parse(data, len, &s) == 0)
		vpad_update(&s);
}

/* ---- files, on the worker ------------------------------------------------------ */

static u32 read_file(const char *path, u8 *buf, u32 max)
{
	s32 fd;
	u64 n = 0;

	if (sysLv2FsOpen(path, SYS_O_RDONLY, &fd, 0, NULL, 0) != 0)
		return 0;
	if (sysLv2FsRead(fd, buf, max, &n) != 0 || n > max)
		n = 0;
	sysLv2FsClose(fd);
	return (u32)n;
}

static void write_bond(const ble_bond *b)
{
	s32 fd;
	u64 n = 0;

	if (sysLv2FsOpen(BT_KEY_PATH, SYS_O_WRONLY | SYS_O_CREAT | SYS_O_TRUNC, &fd, 0600, NULL, 0) != 0) {
		log_printf("bt: cannot save the pairing");
		return;
	}
	sysLv2FsWrite(fd, b, sizeof(*b), &n);
	sysLv2FsClose(fd);
	log_printf("bt: pairing %s", b->valid ? "saved" : "forgotten");
}

/* Every few milliseconds, without the lock. */
void bt_work(u32 ms)
{
	ble_bond copy;
	s32 start, save, came, went, tell = 0;

	pad_lock();
	start = bt.dev_id >= 0 && !bt.closing && bt.start;
	save = bond_changed;
	copy = bond;
	bond_changed = 0;
	pad_unlock();
	if (save)
		write_bond(&copy);
	if (start) {
		if (!fw_len) {
			static const char *const from[][2] = {
				{ BT_FIRMWARE_PATH, BT_CONFIG_PATH },
				{ "/dev_usb000/padharbor/rtl8761bu_fw.bin", "/dev_usb000/padharbor/rtl8761bu_config.bin" },
				{ "/dev_usb001/padharbor/rtl8761bu_fw.bin", "/dev_usb001/padharbor/rtl8761bu_config.bin" }
			};
			u32 i;

			for (i = 0; i < 3 && !fw_len; i++) {
				fw_len = read_file(from[i][0], fw_data, sizeof(fw_data));
				cfg_len = read_file(from[i][1], cfg_data, sizeof(cfg_data));
			}
		}
		if (!save && read_file(BT_KEY_PATH, (u8 *)&copy, sizeof(copy)) != sizeof(copy))
			memset(&copy, 0, sizeof(copy));
		log_printf("bt: firmware file %u bytes, known controller: %s", fw_len, copy.valid ? "yes" : "no");
		if (!fw_len)
			vshNotify("Bluetooth dongle: firmware file missing, see the README");
	}

	pad_lock();
	if (start && bt.start && bt.dev_id >= 0 && !bt.closing) {
		bt.start = 0;
		ble_start(&copy);
	}
	if (bt.dev_id >= 0 && !bt.closing)
		ble_tick(ms);
	went = bt.went;
	came = bt.came && ble_state() == BLE_READY;
	bt.went = bt.came = 0;
	if (went && pad_owner() == PAD_BLUETOOTH)
		pad_give_up(PAD_BLUETOOTH);
	/* also after the cable has let go of the pad */
	if (ble_state() == BLE_READY && pad_owner() == PAD_NOBODY)
		pad_take(PAD_BLUETOOTH);
	/* a drop that is over within the time games do not notice either
	   (vpad.c) is not worth a message */
	if (went && !came)
		bt.quiet_ms = 15000;
	else if (came) {
		tell = bt.quiet_ms ? 0 : 1;
		bt.quiet_ms = 0;
	} else if (bt.quiet_ms) {
		bt.quiet_ms = bt.quiet_ms > ms ? bt.quiet_ms - ms : 0;
		tell = bt.quiet_ms ? 0 : 2;
	}
	pad_unlock();
	/* a message box is slow: never with the lock */
	if (tell == 1)
		vshNotify("Xbox controller connected (Bluetooth)");
	else if (tell == 2)
		vshNotify("Xbox controller disconnected");
}

/* ---- cellUsbd --------------------------------------------------------------------- */

static void close_pipes(void)
{
	if (bt.ev.pipe >= 0)
		cellUsbdClosePipe(bt.ev.pipe);
	if (bt.acl.pipe >= 0)
		cellUsbdClosePipe(bt.acl.pipe);
	if (bt.out >= 0)
		cellUsbdClosePipe(bt.out);
	if (bt.ctrl >= 0)
		cellUsbdClosePipe(bt.ctrl);
	bt.ev.pipe = bt.acl.pipe = bt.out = bt.ctrl = -1;
}

static s32 on_probe(s32 dev_id)
{
	usbDeviceDescriptor *dd = (usbDeviceDescriptor *)cellUsbdScanStaticDescriptor(dev_id, NULL, USB_DESCRIPTOR_TYPE_DEVICE);

	if (dd == NULL || le16(&dd->idVendor) != DONGLE_VID || le16(&dd->idProduct) != DONGLE_PID || bt.dev_id >= 0)
		return CELL_USBD_PROBE_FAILED;
	return CELL_USBD_PROBE_SUCCEEDED;
}

static void on_set_config_done(s32 result, s32 count, void *arg)
{
	(void)count;
	pad_lock();
	if (!CB_STALE(arg)) {
		log_printf("bt: set_configuration done (0x%08x)", (u32)result);
		if (!bt.closing && result == 0) {
			submit(&bt.ev);
			submit(&bt.acl);
			bt.start = 1;
		}
		bt.pending--;
	}
	pad_unlock();
}

static s32 attach_failed(const char *why)
{
	log_printf("bt: attach failed: %s", why);
	pad_lock();
	bt.closing = 1;
	close_pipes();
	bt.dev_id = -1;
	pad_unlock();
	return CELL_USBD_ATTACH_FAILED;
}

static s32 on_attach(s32 dev_id)
{
	usbConfigDescriptor *cd;
	usbEndpointDescriptor *ev = NULL, *in = NULL, *out = NULL;
	s32 first = -1, use = 0, r;
	u8 *d = NULL;

	pad_lock();
	if (bt.dev_id >= 0) {
		pad_unlock();
		return CELL_USBD_ATTACH_FAILED;
	}
	memset(&bt, 0, sizeof(bt));
	generation++;
	bt.dev_id = dev_id;
	bt.ctrl = bt.out = bt.ev.pipe = bt.acl.pipe = -1;
	pad_unlock();
	log_printf("bt: attach dev %d", dev_id);

	cd = (usbConfigDescriptor *)cellUsbdScanStaticDescriptor(dev_id, NULL, USB_DESCRIPTOR_TYPE_CONFIG);
	if (cd == NULL)
		return attach_failed("no configuration descriptor");
	/* interface 0 carries commands, events and data; 1 is for voice */
	while ((d = (u8 *)cellUsbdScanStaticDescriptor(dev_id, d, 0)) != NULL) {
		if (d[1] == USB_DESCRIPTOR_TYPE_INTERFACE) {
			s32 n = ((usbInterfaceDescriptor *)d)->bInterfaceNumber;

			if (first < 0)
				first = n;
			use = n == first && ((usbInterfaceDescriptor *)d)->bAlternateSetting == 0;
		} else if (d[1] == USB_DESCRIPTOR_TYPE_ENDPOINT && use) {
			usbEndpointDescriptor *e = (usbEndpointDescriptor *)d;
			u32 type = e->bmAttributes & USB_ENDPOINT_TRANSFER_TYPE_BITS;
			u32 dir = e->bEndpointAddress & USB_ENDPOINT_DIRECTION_BITS;

			if (type == USB_ENDPOINT_TRANSFER_TYPE_INTERRUPT && dir == USB_ENDPOINT_DIRECTION_IN && !ev)
				ev = e;
			else if (type == USB_ENDPOINT_TRANSFER_TYPE_BULK && dir == USB_ENDPOINT_DIRECTION_IN && !in)
				in = e;
			else if (type == USB_ENDPOINT_TRANSFER_TYPE_BULK && dir != USB_ENDPOINT_DIRECTION_IN && !out)
				out = e;
		}
	}
	if (!ev || !in || !out)
		return attach_failed("endpoints missing");
	bt.ev.len = le16(&ev->wMaxPacketSize);
	bt.acl.len = le16(&in->wMaxPacketSize);
	bt.acl.bulk = 1;
	if (bt.ev.len <= 0 || bt.ev.len > (s32)sizeof(bt.ev.buf) || bt.acl.len <= 0 || bt.acl.len > (s32)sizeof(bt.acl.buf))
		return attach_failed("packet size");
	bt.ctrl = cellUsbdOpenPipe(dev_id, NULL);
	bt.ev.pipe = cellUsbdOpenPipe(dev_id, ev);
	bt.acl.pipe = cellUsbdOpenPipe(dev_id, in);
	bt.out = cellUsbdOpenPipe(dev_id, out);
	log_printf("bt: pipes %d %d %d %d, packets %d and %d bytes", bt.ctrl, bt.ev.pipe, bt.acl.pipe, bt.out, bt.ev.len, bt.acl.len);
	if (bt.ctrl < 0 || bt.ev.pipe < 0 || bt.acl.pipe < 0 || bt.out < 0)
		return attach_failed("pipes");

	bt.setcfg.bmRequestType = 0x00;
	bt.setcfg.bRequest = USB_REQUEST_SET_CONFIGURATION;
	bt.setcfg.wValue = cd->bConfigurationValue;
	bt.setcfg.wIndex = 0;
	bt.setcfg.wLength = 0;
	bt.pending++;
	r = cellUsbdControlTransfer(bt.ctrl, &bt.setcfg, NULL, OPD32(on_set_config_done), CB_ARG);
	if (r != 0) {
		bt.pending--;
		return attach_failed("set_configuration");
	}
	vshNotify("Bluetooth dongle found");
	return CELL_USBD_ATTACH_SUCCEEDED;
}

static void teardown(s32 wait)
{
	s32 i;

	pad_lock();
	if (bt.dev_id < 0) {
		pad_unlock();
		return;
	}
	bt.closing = 1;
	pad_unlock();
	close_pipes();                   /* ends the transfers still under way */
	for (i = 0; wait && i < 500 && bt.pending > 0; i++)
		sysUsleep(1000);
	pad_lock();
	ble_stop();
	if (pad_owner() == PAD_BLUETOOTH)
		pad_give_up(PAD_BLUETOOTH);
	bt.dev_id = -1;
	pad_unlock();
	log_printf("bt: dongle released");
}

static s32 on_detach(s32 dev_id)
{
	if (bt.dev_id != dev_id)
		return CELL_USBD_DETACH_FAILED;
	teardown(0);
	vshNotify("Bluetooth dongle removed");
	return CELL_USBD_DETACH_SUCCEEDED;
}

void bt_register(void)
{
	s32 r;

	bt.dev_id = bt.ctrl = bt.out = bt.ev.pipe = bt.acl.pipe = -1;
	ops.name = "gippadbt";
	ops.probe = OPD32(on_probe);
	ops.attach = OPD32(on_attach);
	ops.detach = OPD32(on_detach);
	r = cellUsbdRegisterExtraLdd(&ops, DONGLE_VID, DONGLE_PID);
	log_printf("bt: cellUsbdRegisterExtraLdd(%04x:%04x) -> 0x%08x", DONGLE_VID, DONGLE_PID, (u32)r);
	registered = r == 0;
}

void bt_unregister(void)
{
	teardown(1);
	if (registered)
		cellUsbdUnregisterExtraLdd(&ops);
	registered = 0;
}
