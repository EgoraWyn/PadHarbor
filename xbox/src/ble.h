/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * ble.h - a small Bluetooth LE host for one Xbox controller on a USB dongle.
 *
 * No PS3 calls and no waiting in here: the owner feeds in what the dongle sends,
 * calls ble_tick(), and provides the ble_out / ble_on functions below.  The same
 * file runs on a PC (tests/xbox/ble_pc.c).  Not thread safe: call it with a lock.
 */
#ifndef BLE_H
#define BLE_H

#include <ppu-types.h>

typedef struct {
	u8 valid, addr_type, addr[6];
	u8 ltk[16], rand[8], ediv[2];
	u8 pad[2];
} ble_bond;

enum { BLE_OFF, BLE_BOOT, BLE_SCAN, BLE_CONNECT, BLE_SECURE, BLE_DISCOVER, BLE_READY, BLE_CLOSING, BLE_FAILED };

void ble_start(const ble_bond *known);          /* the dongle is there; known may be NULL */
void ble_stop(void);                            /* it is gone */
void ble_tick(u32 ms);
void ble_rx_event(const u8 *data, u32 len);     /* bytes from the interrupt endpoint */
void ble_rx_acl(const u8 *data, u32 len);       /* bytes from the bulk endpoint */
s32  ble_state(void);
u32  ble_reports(void);                         /* since the connection */
s32  ble_rumble(u8 strong, u8 weak);            /* 0..100; 0 = sent */

/* provided by the owner */
s32  ble_out_command(const u8 *data, u32 len);  /* 0 = taken; the data is copied */
s32  ble_out_acl(const u8 *data, u32 len);
u32  ble_firmware(u32 config, u32 offset, u8 *buf, u32 len);   /* returns bytes read */
void ble_on_state(s32 state);
void ble_on_bond(const ble_bond *bond);         /* keep it for ble_start() */
void ble_on_report(const u8 *data, u32 len);    /* input report 1, without its number */
void ble_on_battery(u8 percent);
void ble_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* for the tests */
void ble_aes(const u8 key[16], const u8 in[16], u8 out[16]);   /* least significant byte first */
void ble_c1(const u8 r[16], const u8 preq[7], const u8 pres[7], u8 iat, const u8 ia[6],
            u8 rat, const u8 ra[6], u8 out[16]);
void ble_s1(const u8 srand[16], const u8 mrand[16], u8 out[16]);
void ble_f4(const u8 u[32], const u8 v[32], const u8 x[16], u8 z, u8 out[16]);
void ble_f5(const u8 w[32], const u8 n1[16], const u8 n2[16], const u8 a1[7], const u8 a2[7],
            u8 mackey[16], u8 ltk[16]);
void ble_f6(const u8 w[16], const u8 n1[16], const u8 n2[16], const u8 r[16], const u8 io[3],
            const u8 a1[7], const u8 a2[7], u8 out[16]);

#endif
