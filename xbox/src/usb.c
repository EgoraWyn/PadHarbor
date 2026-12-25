/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * usb.c - claim the G7 SE through cellUsbd, open its pipes, run the interrupt
 * read loop and the out queue.
 *
 * The shape follows reference/ps3xpad-alpha/src/main.c, the plugin that already
 * drives pads on this PS3: an LDD with probe/attach/detach callbacks registered
 * for one VID/PID, a descriptor walk to find the interrupt endpoints, control +
 * IN + OUT pipes, SET_CONFIGURATION, a read that resubmits itself from its
 * completion callback, and close-the-pipes-then-wait on detach.
 *
 * Threads: probe/attach/detach and the completion callbacks run on cellUsbd's
 * threads, usb_register/usb_unregister on the plugin's worker.  One recursive
 * mutex guards the device state; it is never held across a wait.
 *
 * Every callback pointer that reaches cellUsbd goes through OPD32(): the XMB
 * calls a function pointer through Sony's 8-byte {code32, toc32} descriptor,
 * and a plain PSL1GHT pointer makes it jump to address 0 (PRX.md, "Callbacks").
 */
#include <string.h>
#include <sys/mutex.h>
#include <sys/systime.h>
#include <vsh/vsh.h>
#include "gippad.h"
#include "ble.h"

#define OUTQ_DEPTH      8     /* init sequence is 3 packets; a guide ack may join them */
#define OUT_MAX         32    /* longest packet gip.c sends is 13 bytes */
#define READ_ERR_LIMIT  8     /* consecutive read errors before the loop stops */
#define LOG_ERR_CAP     5     /* error lines per kind, so a dying device cannot flood the log */
#define TEARDOWN_WAIT_MS 500  /* bound on waiting for in-flight callbacks (ps3xpad unit_free) */

typedef struct {
	u8  data[OUT_MAX];
	u32 len;
} out_pkt;

typedef struct {
	s32 dev_id;                        /* -1: nothing attached */
	s32 pipe_ctrl, pipe_in, pipe_out;  /* -1: not open */
	s32 in_len;                        /* ep_in wMaxPacketSize, bytes per read */
	volatile s32 closing;              /* set first on detach: callbacks bail out */
	volatile s32 pending;              /* async requests whose callbacks have not returned */
	u32 read_errors;                   /* consecutive */
	u32 read_err_logged, write_err_logged, submit_err_logged;

	/* Transfer buffers live here, never on a stack: cellUsbd reads and writes
	   them after the submitting function has returned (ps3xpad learned this
	   with its out buffer).  The SET_CONFIGURATION setup packet too, since
	   cellUsbdControlTransfer is as asynchronous as the others. */
	u8 in_buf[GIPPAD_PACKET_MAX] __attribute__((aligned(16)));
	usbDeviceRequest setcfg;
	usbDeviceRequest setif;            /* SET_INTERFACE, asynchronous too */
	s32 has_audio;                     /* interface 1 exists */
	u32 reads_ok, reads_empty, writes_ok;

	out_pkt outq[OUTQ_DEPTH];
	u32 out_head, out_count;
	s32 out_busy;                      /* one OUT transfer in flight at a time (xpad.c does the same) */
} gip_device;

static gip_device dev;
/* Counts attachments and is the callbacks' argument.  After an unplug the last
   read completes only once on_detach has returned (same cellUsbd thread), so a
   callback may belong to a device that is already gone; it must not touch the
   next one's state. */
static u32 generation;
#define CB_ARG        ((void *)(uintptr_t)generation)
#define CB_STALE(arg) ((u32)(uintptr_t)(arg) != generation || dev.dev_id < 0)
static sys_mutex_t lock;
static s32 lock_ok;
static s32 registered;
static CellUsbdLddOps ops;             /* must outlive the registration: cellUsbd keeps the pointer */

/* USB descriptors are little-endian; the PPU is big-endian (ps3xpad's SWAP16). */
static u16 le16(const void *p)
{
	const u8 *b = (const u8 *)p;

	return (u16)(b[0] | (b[1] << 8));
}

void pad_lock(void)
{
	if (lock_ok)
		sysMutexLock(lock, 0);
}

void pad_unlock(void)
{
	if (lock_ok)
		sysMutexUnlock(lock);
}

/* ---- who feeds the virtual pad --------------------------------------------- */

static s32 owner;

s32 pad_owner(void) { return owner; }

void pad_take(s32 who)
{
	pad_lock();
	if (who == PAD_CABLE || owner != PAD_CABLE) {
		s32 r = vpad_resume() ? 0 : vpad_connect();

		if (r != 0)
			log_printf("vpad: no virtual pad (0x%08x)", (u32)r);
		owner = who;
		rumble_reset();
	}
	pad_unlock();
}

void pad_give_up(s32 who)
{
	if (owner != who)
		return;
	owner = PAD_NOBODY;
	vpad_release();
}

s32 pad_rumble(u8 strong, u8 weak)
{
	return owner == PAD_BLUETOOTH ? ble_rumble(strong, weak) : gip_rumble(strong, weak);
}

/* One in-flight async request more / less.  Returns 0 if the device is closing
   (then nothing may be submitted and the caller must not count it). */
static s32 pending_take(void)
{
	s32 ok = 0;

	pad_lock();
	if (!dev.closing) {
		dev.pending++;
		ok = 1;
	}
	pad_unlock();
	return ok;
}

static void pending_drop(void)
{
	pad_lock();
	dev.pending--;
	pad_unlock();
}

/* ---- OUT queue ----------------------------------------------------------- */

static void on_write_done(s32 result, s32 count, void *arg);

/* Submit the packet at the head of the queue.  Called with the lock held. */
static s32 start_next_out(void)
{
	out_pkt *p;
	s32 r;

	if (dev.out_count == 0 || dev.closing || dev.pipe_out < 0) {
		dev.out_busy = 0;
		return 0;
	}
	p = &dev.outq[dev.out_head];
	dev.out_busy = 1;
	dev.pending++;
	r = cellUsbdInterruptTransfer(dev.pipe_out, p->data, (s32)p->len, OPD32(on_write_done), CB_ARG);
	if (r != 0) {
		/* No callback will come: drop this packet and stop here; the next
		   usb_send() kicks the queue again.  No retry loop. */
		dev.pending--;
		dev.out_busy = 0;
		dev.out_head = (dev.out_head + 1) % OUTQ_DEPTH;
		dev.out_count--;
		if (dev.submit_err_logged < LOG_ERR_CAP) {
			dev.submit_err_logged++;
			log_printf("usb: OUT submit failed (0x%08x), packet type 0x%02x dropped", (u32)r, p->data[0]);
		}
	}
	return r;
}

static void on_write_done(s32 result, s32 count, void *arg)
{
	if (CB_STALE(arg))
		return;
	pad_lock();
	if (result != 0 && dev.write_err_logged < LOG_ERR_CAP) {
		dev.write_err_logged++;
		log_printf("usb: OUT transfer failed (0x%08x), packet type 0x%02x", (u32)result,
			   dev.out_count ? dev.outq[dev.out_head].data[0] : 0);
	}
	if (result == 0 && dev.writes_ok++ < 12)
		log_printf("usb: OUT done, type 0x%02x, %d bytes", dev.out_count ? dev.outq[dev.out_head].data[0] : 0, count);
	if (dev.out_count) {
		dev.out_head = (dev.out_head + 1) % OUTQ_DEPTH;
		dev.out_count--;
	}
	dev.out_busy = 0;
	if (!dev.closing)
		start_next_out();
	dev.pending--;
	pad_unlock();
}

s32 usb_send(const u8 *data, u32 len)
{
	out_pkt *p;
	s32 r = 0;

	if (len == 0 || len > OUT_MAX)
		return -1;
	pad_lock();
	if (dev.dev_id < 0 || dev.closing || dev.pipe_out < 0) {
		pad_unlock();
		return -1;
	}
	if (dev.out_count >= OUTQ_DEPTH) {
		pad_unlock();
		log_printf("usb: OUT queue full, packet type 0x%02x dropped", data[0]);
		return -1;
	}
	p = &dev.outq[(dev.out_head + dev.out_count) % OUTQ_DEPTH];
	memcpy(p->data, data, len);
	p->len = len;
	dev.out_count++;
	if (!dev.out_busy)
		r = start_next_out();
	pad_unlock();
	return r;
}

s32 usb_out_idle(void)
{
	s32 r;

	pad_lock();
	r = dev.dev_id >= 0 && !dev.closing && !dev.out_busy && dev.out_count == 0;
	pad_unlock();
	return r;
}

/* ---- IN read loop -------------------------------------------------------- */

static void on_read_done(s32 result, s32 count, void *arg);

static void submit_read(void)
{
	s32 r;

	if (!pending_take())
		return;
	r = cellUsbdInterruptTransfer(dev.pipe_in, dev.in_buf, dev.in_len, OPD32(on_read_done), CB_ARG);
	if (r != 0) {
		pending_drop();
		if (dev.submit_err_logged < LOG_ERR_CAP) {
			dev.submit_err_logged++;
			log_printf("usb: IN submit failed (0x%08x); read loop stopped", (u32)r);
		}
	}
}

/* Completion of one interrupt IN transfer.  Hands the packet to gip.c, then
   resubmits (ps3xpad data_transfer_done).  The GIP handler may call usb_send
   and vpad_update from here; ps3xpad submits transfers from its callbacks too. */
static void on_read_done(s32 result, s32 count, void *arg)
{
	if (CB_STALE(arg))
		return;
	if (dev.closing) {
		pending_drop();
		return;
	}
	if (result == 0) {
		dev.read_errors = 0;
		if (count > 0)
			dev.reads_ok++;
		else
			dev.reads_empty++;
		if (count > 0)
		{
			/* the worker repeats the same state, see usb_repeat() */
			pad_lock();
			if (!dev.closing)
				gip_handle_packet(dev.in_buf, (u32)count);
			pad_unlock();
		}
	} else {
		dev.read_errors++;
		if (dev.read_err_logged < LOG_ERR_CAP) {
			dev.read_err_logged++;
			log_printf("usb: IN transfer failed (0x%08x), %u in a row", (u32)result, dev.read_errors);
		}
		if (dev.read_errors >= READ_ERR_LIMIT) {
			/* A device that is gone gets a detach callback; one that keeps
			   failing must not keep us spinning on resubmits. */
			log_printf("usb: %u consecutive read errors; read loop stopped", dev.read_errors);
			pending_drop();
			return;
		}
	}
	submit_read();      /* takes its own pending reference */
	pending_drop();     /* this callback's */
}

/* ---- configuration ------------------------------------------------------- */

/* The audio interface is off (or refused, which is not fatal): start the pad. */
static void on_set_interface_done(s32 result, s32 count, void *arg)
{
	if (CB_STALE(arg))
		return;
	log_printf("usb: audio interface off (0x%08x, %d bytes)", (u32)result, count);
	if (!dev.closing)
		gip_on_attach();
	pending_drop();
}

static void on_set_config_done(s32 result, s32 count, void *arg)
{
	if (CB_STALE(arg))
		return;
	log_printf("usb: set_configuration done (0x%08x, %d bytes)", (u32)result, count);
	if (dev.closing || result != 0) {
		if (result != 0)
			log_printf("usb: set_configuration failed; the pad will not be read");
		pending_drop();
		return;
	}
	/* Read first, then send the init packets, so the pad's answers are not
	   missed (xpad.c xpad_start_input submits the IN URB before the init). */
	submit_read();
	/* xpad.c xpad_start_xbox_one: select alt 0 of the audio interface before
	   the init packets.  Bytes as PSL1GHT's usbSetInterface builds them. */
	if (dev.has_audio && pending_take()) {
		s32 r;

		dev.setif.bmRequestType = 0x01;
		dev.setif.bRequest = USB_REQUEST_SET_INTERFACE;
		dev.setif.wValue = 0;
		dev.setif.wIndex = 1;
		dev.setif.wLength = 0;
		r = cellUsbdControlTransfer(dev.pipe_ctrl, &dev.setif, NULL, OPD32(on_set_interface_done), CB_ARG);
		if (r == 0) {
			pending_drop();
			return;             /* continues in on_set_interface_done */
		}
		log_printf("usb: set_interface submit failed (0x%08x)", (u32)r);
		pending_drop();
	}
	gip_on_attach();
	pending_drop();
}

/* ---- pipes --------------------------------------------------------------- */

static void close_pipes(void)
{
	s32 r;

	if (dev.pipe_in >= 0) {
		r = cellUsbdClosePipe(dev.pipe_in);
		log_printf("usb: close IN pipe %d -> 0x%08x", dev.pipe_in, (u32)r);
		dev.pipe_in = -1;
	}
	if (dev.pipe_out >= 0) {
		r = cellUsbdClosePipe(dev.pipe_out);
		log_printf("usb: close OUT pipe %d -> 0x%08x", dev.pipe_out, (u32)r);
		dev.pipe_out = -1;
	}
	if (dev.pipe_ctrl >= 0) {
		r = cellUsbdClosePipe(dev.pipe_ctrl);
		log_printf("usb: close control pipe %d -> 0x%08x", dev.pipe_ctrl, (u32)r);
		dev.pipe_ctrl = -1;
	}
}

/* Stop reading, close the pipes, wait for the callbacks still in flight,
   release the virtual pad.  Shared by detach and module stop. */
static void teardown(s32 wait)
{
	s32 i;

	pad_lock();
	if (dev.dev_id < 0) {
		pad_unlock();
		return;
	}
	dev.closing = 1;
	pad_unlock();

	/* Closing the pipes cancels the transfers in flight so their completion
	   callbacks run (and see `closing') instead of touching a dead device
	   (ps3xpad unit_free). */
	close_pipes();
	for (i = 0; wait && i < TEARDOWN_WAIT_MS && dev.pending > 0; i++)
		sysUsleep(1000);
	if (wait && dev.pending > 0)
		log_printf("usb: %d completion callback(s) still pending after %d ms", dev.pending, TEARDOWN_WAIT_MS);


	pad_lock();
	pad_give_up(PAD_CABLE);
	dev.dev_id = -1;
	dev.pending = 0;
	dev.out_head = dev.out_count = 0;
	dev.out_busy = 0;
	pad_unlock();
	log_printf("usb: device released");
}

/* ---- LDD callbacks ------------------------------------------------------- */

/* cellUsbd already filtered on VID/PID for an "extra" LDD; this confirms it
   from the device descriptor and refuses a second pad (one virtual pad). */
static s32 on_probe(s32 dev_id)
{
	usbDeviceDescriptor *dd;
	u16 vid, pid;

	dd = (usbDeviceDescriptor *)cellUsbdScanStaticDescriptor(dev_id, NULL, USB_DESCRIPTOR_TYPE_DEVICE);
	if (dd == NULL) {
		log_printf("usb: probe dev %d: no device descriptor", dev_id);
		return CELL_USBD_PROBE_FAILED;
	}
	vid = le16(&dd->idVendor);
	pid = le16(&dd->idProduct);
	log_printf("usb: probe dev %d: %04x:%04x", dev_id, vid, pid);
	if (vid != GIPPAD_VID || pid != GIPPAD_PID)
		return CELL_USBD_PROBE_FAILED;
	if (dev.dev_id >= 0) {
		log_printf("usb: probe refused: a pad is already attached (dev %d)", dev.dev_id);
		return CELL_USBD_PROBE_FAILED;
	}
	return CELL_USBD_PROBE_SUCCEEDED;
}

static s32 attach_failed(const char *why)
{
	log_printf("usb: attach failed: %s", why);
	close_pipes();
	pad_lock();
	dev.dev_id = -1;
	pad_unlock();
	return CELL_USBD_ATTACH_FAILED;
}

static s32 on_attach(s32 dev_id)
{
	usbConfigDescriptor *cd;
	usbInterfaceDescriptor *cur_if = NULL, *target_if = NULL;
	usbEndpointDescriptor *ep_in = NULL, *ep_out = NULL;
	u8 *d = NULL;
	s32 r;

	log_printf("usb: attach dev %d", dev_id);
	pad_lock();
	if (dev.dev_id >= 0) {
		pad_unlock();
		log_printf("usb: attach refused: dev %d already attached", dev.dev_id);
		return CELL_USBD_ATTACH_FAILED;
	}
	memset(&dev, 0, sizeof(dev));
	generation++;
	dev.dev_id = dev_id;
	dev.pipe_ctrl = dev.pipe_in = dev.pipe_out = -1;
	pad_unlock();

	cd = (usbConfigDescriptor *)cellUsbdScanStaticDescriptor(dev_id, NULL, USB_DESCRIPTOR_TYPE_CONFIG);
	if (cd == NULL)
		return attach_failed("no configuration descriptor");

	/* Walk every descriptor (type 0 = any, the next one after `d': ps3xpad's
	   loop, which produced the measured "interface 0 alt 0, ep_in 0x82,
	   ep_out 0x02, payload 64" on this console).  The GIP interface is the
	   first one; take its interrupt IN and OUT endpoints. */
	while ((d = (u8 *)cellUsbdScanStaticDescriptor(dev_id, d, 0)) != NULL) {
		if (d[1] == USB_DESCRIPTOR_TYPE_INTERFACE) {
			cur_if = (usbInterfaceDescriptor *)d;
			log_printf("usb:  interface %u alt %u class %02x/%02x/%02x, %u endpoints",
				   cur_if->bInterfaceNumber, cur_if->bAlternateSetting, cur_if->bInterfaceClass,
				   cur_if->bInterfaceSubClass, cur_if->bInterfaceProtocol, cur_if->bNumEndpoints);
			if (cur_if->bInterfaceNumber == 1)
				dev.has_audio = 1;
			if (target_if == NULL)
				target_if = cur_if;
		} else if (d[1] == USB_DESCRIPTOR_TYPE_ENDPOINT && cur_if != NULL && cur_if == target_if) {
			usbEndpointDescriptor *ed = (usbEndpointDescriptor *)d;

			if ((ed->bmAttributes & USB_ENDPOINT_TRANSFER_TYPE_BITS) != USB_ENDPOINT_TRANSFER_TYPE_INTERRUPT)
				continue;
			if ((ed->bEndpointAddress & USB_ENDPOINT_DIRECTION_BITS) == USB_ENDPOINT_DIRECTION_IN) {
				if (ep_in == NULL)
					ep_in = ed;
			} else if (ep_out == NULL) {
				ep_out = ed;
			}
		}
	}
	if (target_if == NULL || ep_in == NULL)
		return attach_failed("no interface with an interrupt IN endpoint");
	if (ep_out == NULL)
		return attach_failed("no interrupt OUT endpoint (needed for the GIP init packets)");

	dev.in_len = le16(&ep_in->wMaxPacketSize);
	if (dev.in_len <= 0 || dev.in_len > GIPPAD_PACKET_MAX)
		dev.in_len = GIPPAD_PACKET_MAX;
	log_printf("usb: attach: interface %u alt %u, ep_in 0x%02x, ep_out 0x%02x, payload %d, config %u",
		   target_if->bInterfaceNumber, target_if->bAlternateSetting, ep_in->bEndpointAddress,
		   ep_out->bEndpointAddress, dev.in_len, cd->bConfigurationValue);
	if (ep_in->bEndpointAddress != GIPPAD_EP_IN_EXPECTED || ep_out->bEndpointAddress != GIPPAD_EP_OUT_EXPECTED)
		log_printf("usb: note: endpoints differ from the measured 0x%02x/0x%02x", GIPPAD_EP_IN_EXPECTED, GIPPAD_EP_OUT_EXPECTED);
	if (target_if->bAlternateSetting != 0)
		log_printf("usb: note: alt setting %u is not selected (no SET_INTERFACE; measured alt 0)", target_if->bAlternateSetting);

	dev.pipe_ctrl = cellUsbdOpenPipe(dev_id, NULL);
	log_printf("usb: open control pipe -> %d", dev.pipe_ctrl);
	if (dev.pipe_ctrl < 0)
		return attach_failed("control pipe");
	dev.pipe_in = cellUsbdOpenPipe(dev_id, ep_in);
	log_printf("usb: open IN pipe -> %d", dev.pipe_in);
	if (dev.pipe_in < 0)
		return attach_failed("IN pipe");
	dev.pipe_out = cellUsbdOpenPipe(dev_id, ep_out);
	log_printf("usb: open OUT pipe -> %d", dev.pipe_out);
	if (dev.pipe_out < 0)
		return attach_failed("OUT pipe");

	gip_reset();

	/* The virtual pad is registered now, as ps3xpad does, so the port is
	   known before the first report.  If it fails the USB side still runs
	   and the log shows the packets: that is step 2 of the plan on its own. */
	pad_take(PAD_CABLE);

	/* SET_CONFIGURATION.  cellUsbdSetConfiguration is a header macro over
	   cellUsbdControlTransfer in Sony's SDK, not an export (see
	   stub/cellUsbd/cellUsbd.nids), so build the standard request here: the
	   same bytes as PSL1GHT's usbSetConfiguration macro.  The rest of the
	   bring-up continues in on_set_config_done. */
	dev.setcfg.bmRequestType = 0x00;
	dev.setcfg.bRequest = USB_REQUEST_SET_CONFIGURATION;
	dev.setcfg.wValue = cd->bConfigurationValue;
	dev.setcfg.wIndex = 0;
	dev.setcfg.wLength = 0;
	if (!pending_take())
		return attach_failed("closing during attach");
	r = cellUsbdControlTransfer(dev.pipe_ctrl, &dev.setcfg, NULL, OPD32(on_set_config_done), CB_ARG);
	log_printf("usb: set_configuration %u submitted -> 0x%08x", cd->bConfigurationValue, (u32)r);
	if (r != 0) {
		pending_drop();
		pad_lock();
		pad_give_up(PAD_CABLE);
		pad_unlock();
		return attach_failed("set_configuration submit");
	}

	vshNotify("Xbox controller connected");
	return CELL_USBD_ATTACH_SUCCEEDED;
}

static s32 on_detach(s32 dev_id)
{
	log_printf("usb: detach dev %d", dev_id);
	if (dev.dev_id != dev_id) {
		log_printf("usb: detach for a device we do not hold (have %d)", dev.dev_id);
		return CELL_USBD_DETACH_FAILED;
	}
	teardown(0);   /* waiting here would block the callbacks themselves */
	vshNotify("Xbox controller disconnected");
	return CELL_USBD_DETACH_SUCCEEDED;
}

/* Called by the worker every few milliseconds. */
void usb_repeat(u32 ms)
{
	pad_lock();
	if (owner != PAD_NOBODY) {
		vpad_repeat(ms);
		rumble_poll(ms);
	} else
		vpad_hold(ms);
	pad_unlock();
}

/* Called once a second by the worker. */
void usb_tick(void)
{
	s32 alive;

	pad_lock();
	alive = dev.dev_id >= 0 && !dev.closing && dev.pipe_out >= 0;
	pad_unlock();
	if (alive && gip_tick()) {
		log_printf("usb: the pad is silent (writes %u, pending %d)", dev.writes_ok, dev.pending);
		vshNotify("Xbox controller is not responding: press the Xbox button, or try fresh batteries");
	}
}

/* ---- registration -------------------------------------------------------- */

s32 usb_register(void)
{
	sys_mutex_attr_t attr;
	s32 r;

	if (!lock_ok) {
		sysMutexAttrInitialize(attr);
		/* Recursive: a completion callback that cellUsbd happened to run on
		   the submitting thread would otherwise deadlock on our own lock. */
		attr.attr_recursive = SYS_MUTEX_ATTR_RECURSIVE;
		r = sysMutexCreate(&lock, &attr);
		lock_ok = (r == 0);
		if (!lock_ok)
			log_printf("usb: mutex create failed (0x%08x); running unlocked", (u32)r);
	}
	memset(&dev, 0, sizeof(dev));
	dev.dev_id = -1;
	dev.pipe_ctrl = dev.pipe_in = dev.pipe_out = -1;

	/* The name must be unique among registered LDDs (0x80110006 otherwise);
	   the callbacks are the 8-byte descriptors, see OPD32 in gippad.h.
	   Filled at run time: __get_opd32 is not a constant expression. */
	ops.name = "gippad";
	ops.probe = OPD32(on_probe);
	ops.attach = OPD32(on_attach);
	ops.detach = OPD32(on_detach);

	r = cellUsbdRegisterExtraLdd(&ops, GIPPAD_VID, GIPPAD_PID);
	log_printf("usb: cellUsbdRegisterExtraLdd(%04x:%04x) -> 0x%08x", GIPPAD_VID, GIPPAD_PID, (u32)r);
	if (r == CELL_USBD_ERROR_LDD_ALREADY_REGISTERED)
		log_printf("usb: another driver already claims this VID/PID (is xpad.sprx loaded?)");
	registered = (r == 0);
	bt_register();
	return r;
}

void usb_unregister(void)
{
	s32 r;

	bt_unregister();
	teardown(1);
	if (registered) {
		r = cellUsbdUnregisterExtraLdd(&ops);
		log_printf("usb: cellUsbdUnregisterExtraLdd -> 0x%08x", (u32)r);
		registered = 0;
	}
	vpad_disconnect();   /* it may still be kept after an unplug */
	if (lock_ok) {
		sysMutexDestroy(lock);
		lock_ok = 0;
	}
}
