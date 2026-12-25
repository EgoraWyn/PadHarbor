#!/usr/bin/env python3
"""Measure a pad's rumble motors with the pad's own motion sensor (Linux, USB cable).

  rotor.py list                      pads found
  rotor.py ds3|ds3on|ds|ds2 out.npz [N]
                                     run the motors N times (default 3), save the samples
  rotor.py show out.npz              rise and fall times from a saved run

ds3on: DualShock 3 lying on a DualSense, felt by the DualSense's better sensor;
ds: DualSense as the payload drives it; ds2: its newer "compatible vibration 2".
Put the pad on something soft and keep hands off. Needs python-evdev (DualShock 3),
numpy and access to the pad's /dev/hidraw* and /dev/input/event*. It only plays rumble.
"""
import fcntl, glob, os, struct, sys, threading, time
import numpy as np

HID = {'ds3': '0000054C:00000268', 'ds3on': '0000054C:00000268', 'ds': '0000054C:00000CE6', 'ds2': '0000054C:00000CE6'}
# (large, small), 0..255; the DualShock 3's small motor is only on or off
STEPS = [(255, 0), (192, 0), (128, 0), (96, 0), (72, 0), (56, 0), (0, 255)]
STEPS_DS = STEPS[:-1] + [(0, 192)]          # 192: what the payload sends for "on"
ON, OFF = 0.8, 1.2
GET_INPUT = 3 << 30 | 49 << 16 | 0x48 << 8 | 0x0A


def find(kind):
    for d in glob.glob('/sys/class/hidraw/*'):
        p = os.path.realpath(d + '/device')
        if '0003:' + HID[kind] in open(p + '/uevent').read():
            for e in glob.glob(p + '/input/input*/event*'):
                if open(os.path.dirname(e) + '/capabilities/ff').read().strip() != '0':
                    return '/dev/' + os.path.basename(d), '/dev/input/' + os.path.basename(e)
    return None


def player(kind, f, ev):
    if kind[:3] != 'ds3':
        def play(big, small):
            r = bytearray(48)
            r[0] = 2
            m = 1
            r[m], r[m + 2], r[m + 3] = (3 if kind == 'ds' else 2), small, big
            r[m + 38] = 0 if kind == 'ds' else 4
            os.write(f, r)
        return play
    from evdev import InputDevice, ecodes, ff
    dev, last = InputDevice(ev), []

    def play(big, small):
        while last:
            dev.write(ecodes.EV_FF, last[0], 0)
            dev.erase_effect(last.pop())
        if big or small:
            r = ff.Rumble(strong_magnitude=big * 257, weak_magnitude=small * 257)
            last.append(dev.upload_effect(ff.Effect(ecodes.FF_RUMBLE, -1, 0, ff.Trigger(0, 0),
                        ff.Replay(5000, 0), ff.EffectType(ff_rumble_effect=r))))
            dev.write(ecodes.EV_FF, last[0], 1)
    return play


def record(kind, out, repeat=3):
    raw, ev = find(kind) or sys.exit(f'{kind}: not found on USB')
    f = os.open(raw, os.O_RDWR)
    sense = os.open(find('ds')[0], os.O_RDONLY) if kind == 'ds3on' else f
    t, a, marks, run = [], [], [], [True]

    def reader():
        while run[0]:
            if kind == 'ds3':           # asked for: it streams only after the PS button
                d = bytearray(49)
                d[0] = 1
                t0 = time.monotonic()
                fcntl.ioctl(f, GET_INPUT, d)
                t.append((t0 + time.monotonic()) / 2)
                a.append(struct.unpack_from('>3H', d, 41))
            else:
                d = os.read(sense, 128)
                if d[0] == 1:
                    t.append(time.monotonic())
                    a.append(struct.unpack_from('<3h', d, 22))
    th = threading.Thread(target=reader, daemon=True)
    play = player(kind, f, ev)
    th.start()
    time.sleep(1)
    try:
        for _ in range(repeat):
            for big, small in STEPS if kind[:3] == 'ds3' else STEPS_DS:
                t0 = time.monotonic()
                play(big, small)
                time.sleep(ON)
                t1 = time.monotonic()
                play(0, 0)
                time.sleep(OFF)
                marks.append((big, small, t0, t1))
    finally:
        play(0, 0)
        run[0] = False
        th.join(1)
    np.savez(out, t=t, a=np.array(a, float), marks=marks)
    print(f'{len(t)} samples, {len(t) / (t[-1] - t[0]):.0f} per second')


def curve(t, p, starts, grid, width):
    """strength at grid ms after each start: all runs pooled, Gaussian window"""
    x = np.concatenate([(t - s) * 1000 for s in starts])
    y = np.tile(p, len(starts))
    k = (x > grid[0] - 100) & (x < grid[-1] + 100)
    w = np.exp(-((grid[:, None] - x[k]) / width) ** 2 / 2)
    return np.sqrt((w * y[k]).sum(1) / w.sum(1))


def show(path, width=10):
    z = np.load(path)
    t, a, marks = z['t'], z['a'], z['marks']
    m = max(9, round(0.4 / np.median(np.diff(t)))) | 1
    pad = np.pad(a, ((m // 2, m // 2), (0, 0)), 'edge')
    slow = np.stack([np.convolve(pad[:, i], np.ones(m) / m, 'valid') for i in range(3)], 1)
    p = ((a - slow) ** 2).sum(1)
    print('large small | strength  noise | rise ms: 10%  50%  63%  90% | fall ms: 90%  50%  37%  10%')
    for big, small in dict.fromkeys((int(x[0]), int(x[1])) for x in marks):
        runs = marks[(marks[:, 0] == big) & (marks[:, 1] == small)]
        up = curve(t, p, runs[:, 2], np.arange(-150., 800, 2), width)
        dn = curve(t, p, runs[:, 3], np.arange(-150., 1000, 2), width)
        noise, full = np.median(dn[-100:]), np.median(up[-150:-15])
        head = f'{big:5} {small:5} | {full:8.1f} {noise:6.1f} |'
        if full < 2 * noise:
            print(head, 'not turning, or too weak to measure')
            continue
        up, dn = ((np.sqrt(np.maximum(x ** 2 - noise ** 2, 0)) / full)[75:] for x in (up, dn))
        print(head, '        ', ' '.join(f'{2 * np.argmax(up > k):4}' for k in (.1, .5, .63, .9)),
              '|         ', ' '.join(f'{2 * np.argmax(dn < k):4}' for k in (.9, .5, .37, .1)))


if __name__ == '__main__':
    a = sys.argv[1:]
    if a == ['list']:
        for k in HID:
            print(k, find(k) or 'not connected')
    elif len(a) in (2, 3) and a[0] in HID:
        record(a[0], a[1], int(a[2]) if len(a) == 3 else 3); show(a[1])
    elif len(a) == 2 and a[0] == 'show':
        show(a[1])
    else:
        sys.exit(__doc__)
