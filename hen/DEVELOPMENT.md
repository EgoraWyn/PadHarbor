# HEN payload: how it works

Addresses are for LV2 4.93 CEX, from base `0x8000000000000000`.

## What differs from the CFW payload

- **No writes to protected kernel memory.** HEN puts the kernel below `0x352230`
  back to the original before every program start and patches it again after. The
  CFW payloads change code there. This one only changes five function table entries
  above that limit: four of the controller driver (`0x356EE0..0x356F10`) and the
  Bluetooth read (`0x3578F8`).
- **Checks every kernel function and variable it uses.** If one differs, nothing
  is changed.
- **Moves to its own memory,** so webMAN's Unload cannot free running code.
- **Flushes the instruction cache** after copying itself.
- **No VSH plugin** and no USB pairing (`ds5p`).

The source is shared with the CFW `ds5k.bin` (`#ifdef DS5K_HEN`). The CFW source
changed slightly with it (cache flush, DS4 PS button); the prebuilt CFW files in
this repository are still the original ones, and the new CFW build is untested.

## The problem

Rumble, motion, battery and LEDs need the DualSense's extended mode. In it the pad
sends 79-byte reports, and the kernel reads into a 65-byte buffer and rejects them.
The CFW payload patches that code; on HEN it lies in the protected area.

## Bluetooth receive path (4.93, checked in the dump)

- BT HID backend vtable 0x3578A8. Slot +0x50 (address 0x3578F8, unprotected) =
  OPD 0x31D290 -> `0xFAB98(be, buf, len, cb)`. Takes lock `*0x34C990` (lock
  0x135CC, unlock 0x135C4) and queues one read: be+0x50 cb, +0x58 buf, +0x60 len
  (u16), +0x68 data-pending flag; sets cb[2]=be. If the flag is already set it
  reads at once, calls the callback and clears the flag. Returns 0x8001000A if a
  read is already queued.
- Callback object: cb[0]=OPD pointer, cb[1]=arg, cb[2]=be; called as
  `fn(be, len, status, cb[1])`. The live callback was 0xCAAA4.
- Arrival: 0xFA6A8 (inline copy of 0xFA5DC). No queued read: only sets the flag.
  Otherwise `0xFA52C(be,&link)`, `0xF34DC(link, buf, &len, 1)`, then the callback,
  and clears be+0x50/58/60.
- 0xF34DC reads into global 0x40B6C8 with `0x1113EC(mac, 1, 2, buf, 0x41)` (arg
  2 = 0 sends), a second time if its last argument is set and the first read
  worked. Strips the A1 byte. On error sets len 0 and returns the error.
- 0x1113EC takes lock `0x10D3C4(-1)`, releases with 0x10D38C /
  `0x115070(*0x34D1C8,1)`, finds conn with `0x10CAF0(5, mac)`; channel 2 ->
  `0x110EE0(conn, dir, buf, len, 0)`. Receive FIFO = conn + (dir*0x12+0x4B2)*4,
  dir=1. Reads a 2-byte length with `0x11893C(fifo, dst, n, 0)`. If the buffer is
  too small it returns 0x80010028 having consumed ONLY the length; the data
  stays queued. `0x118158(fifo, 2)` puts bytes back; the kernel does this itself
  after failed reads.

## How the payload works around it

`ds5k_rdq` hooks the BT backend's read slot (0x3578F8). For a DualSense/Edge
(VID/PID at be+0x16/+0x18) it queues the read with its own callback object
(`struct ds5k_rx`). `ds5k_rxcb` then reads what the kernel left in the FIFO,
converts report 0x31 to the 10-byte short report and calls the HID layer's
callback. `ds5k_report` takes motion, battery etc. from `rx->raw`.

Found on the way (4.93 dump):
- Any error status makes the HID layer stop reading for good (+0x98 flag), so
  "too long" (0x80010028) is never passed on; a lost report becomes length 0.
- The HID layer's buffer is requested with 0x3A bytes: the 78-byte report must
  not be copied into it.
- RX FIFO: conn+0x1310 {write, read, level, capacity 134}, buffer pointer +0x20.
  One extended report takes 81 bytes. The writer (0x10F2BC) runs under the
  10D3C4 lock and FLUSHES the FIFO when a packet does not fit. So do not put 2
  bytes back blindly: `rx_drain` looks first (a length starts with 0, a report
  that lost its length with A1).
- The kernel's second read in 0xF34DC can eat a length word while returning
  success; the same check covers it.
- 0x34C990 and 0x34C710 are the same lock. The BT stack lock is taken in the same
  context by the kernel itself, so it is safe in the callback.
- Live backends: BT HID manager `**0x34C780`, 7 pointers at +0x18, cleared on
  disconnect. The backend has no cancel.
- 0x1113EC returns 0 when the send FIFO is full: nothing was sent. the payload retries
  (otherwise a rumble stop could get lost).

Safeguards: no output before 32 wrapped reads on that connection; after 3 mode
switches without an extended report it stays short; `DS5K_EN_BT` (32) in `enable`
turns the whole Bluetooth output off. Four pads at most; further ones stay short.

Layout: the file is still 8 KB. Context (0x2000) and rx objects (0x2780) lie behind
the image in the payload's own 0x2A00-byte allocation. Image words: 0x1FF0 `enable`
to start with (0 = all), 0x1FF4 load status. Built with -Os (GCC 14) to fit.

## Rumble

The system's request is read once per controller report (11.25 ms) and sent when it
changes. While a motor is on it is sent again every 2 s: without that, long steady
rumbles stopped in the middle. SDL does the same because the DualShock 4 ends a
rumble by itself after about 5 s.

`rotors()` imitates the DualShock 3's heavy motor. Measured with `hen/dev/rotor.py`: a
DualShock 3 lying on a DualSense, felt by the DualSense's accelerometer over USB, one
controller of each kind, few repeats. Times are from the request to 63 % of the final
strength, and from the stop to 37 %:

| Request | DualShock 3 | DualSense, value sent as is | DualSense with `rotors()` |
|---|---|---|---|
| 255 | 165 / 155 ms | 115 / 320 ms | 145 / 325 ms |
| 128 | 230 / 245 ms | 85 / 205 ms | 130 / 155 ms |
| 80 or less | does not start | 44 % of full at value 1, then linear | below 64 silent, 64..104 weakest |

`spin_ms` is the time constant of speeding up and `large_min` the weakest request
played; both 0 sends the request as it is. 64 instead of 80 is deliberate: The Last of Us
asks for 76 on a dirt road. The light motor measured much weaker on the DualShock 3, but
that value is not reliable enough to use. A DualShock 3 on a PC ignores motor commands
until its PS button is pressed.

## Motion

One report arrives every 11.25 ms and the newest sample is returned on each read, so
no large delay was found up to the game. Two settings help against smoothing and an
off-centre grip in games: `lead_ms` (tilt extrapolated with the gyro) and `trim`
(neutral position). Both are 0 at start. The gyro's axis signs have not been
verified on a pad.

## Build and test

```
docker build -t ps3-ppc64 - < hen/dev/Dockerfile
bash hen/dev/build.sh [outdir]                  # hen/ds5k_hen.bin is this ds5k_hen.bin
IMAGE=ps3-ppc64 bash tests/hen/run.sh           # PowerPC code against a fake kernel
```

In the tests the protected kernel area is read-only, so a write there fails.
`hen/hen_check.py` compares a kernel dump with the addresses used, and
`hen/dev/Dec.java` is a Ghidra script to decompile functions of a dump. Never commit
dumps or decompiled kernel code.
