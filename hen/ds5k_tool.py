#!/usr/bin/env python3
"""Optional PC tool for hen/ds5k_hen.bin: load it, read its counters, tune motion.
Needs Python 3 and curl on the PC, webMAN MOD (full, FTP on) on the PS3.

  ds5k_tool.py <PS3 IP> start              in the XMB, HEN on: load, check, switch on
  ds5k_tool.py <PS3 IP> status             counters and tuning (read only)
  ds5k_tool.py <PS3 IP> on|off             Bluetooth rumble/motion/LEDs on or off
  ds5k_tool.py <PS3 IP> tune neutral=now   how you hold the pad now becomes the centre
  ds5k_tool.py <PS3 IP> tune neutral=flat  centre = lying flat (as a DualShock 3)
  ds5k_tool.py <PS3 IP> tune lead=80       motion looks 80 ms ahead (0 = off)
  ds5k_tool.py <PS3 IP> tune gain=1.5      motion 1.5 times as strong (1 = normal)
  ds5k_tool.py <PS3 IP> tune spin=60       heavy rumble motor: ms to speed up (0 = at once)
  ds5k_tool.py <PS3 IP> tune weak=64       weakest heavy rumble played (0 = no DS3 curve)

It changes console memory only, plus the uploaded file /dev_hdd0/tmp/ds5k_hen.bin.
Tuning is lost when the console restarts.
"""
import hashlib, re, struct, subprocess, sys, tempfile, time, urllib.error, urllib.request
from pathlib import Path

IP, K = '', 1 << 63                         # IP: first argument
IMG = Path(__file__).resolve().parent / 'ds5k_hen.bin'
SHA = '7a1e7259e8e14eba77b66e99bc5309d9c28f77ff7b9d47b61680659547b89e6d'
REMOTE = '/dev_hdd0/tmp/ds5k_hen.bin'
SLOTS = {0x356F10: 0x319A50, 0x356EE0: 0x319F18, 0x356EE8: 0x319F00, 0x356EF8: 0x319E88, 0x3578F8: 0x31D290}
CTX, RX, ENABLE_TAIL = 0x2000, 0x2780, 0x1FF0
OFF_ENABLE = 0x70


def get(path, t=30):
    return urllib.request.urlopen(f'http://{IP}{path}', timeout=t).read()


def peek(a, n=0x200):
    """n bytes of kernel memory at a, through webMAN's /peek.lv2 page"""
    out = {}
    for b in range(a & ~0xF, a + n, 0x200):
        t = re.sub(r'<[^>]+>', '', get(f'/peek.lv2?{b:x}', 15).decode('latin1'))
        for m in re.finditer(r'(?m)([0-9A-F]{8})\s+((?:[0-9A-F]{2} ){16})', t):
            for i, x in enumerate(m[2].split()):
                out[int(m[1], 16) + i] = int(x, 16)
    # webMAN prints the low 32 bits of the address
    return bytes(out[(a + i) & 0xFFFFFFFF] for i in range(n))


def q(a):
    return int.from_bytes(peek(a, 8), 'big')


def ctx():
    h = q(0x356F10)
    if h == K + 0x319A50:
        sys.exit('payload not loaded (table is original)')
    c = h - 0x28
    if peek(c, 8) != b'DS5KHOOK':
        sys.exit(f'unexpected context at {c:#x}')
    if peek(c - CTX + 0x800, 0x200) != IMG.read_bytes()[0x800:0xA00]:
        sys.exit('another version is loaded: restart the console first')
    return c


def guard():
    """what the safety switch of ds5k_auto.bin noted, if it was ever used"""
    try:
        print('autostart:', get('/dev_hdd0/tmp/ds5k_guard.txt', 10).decode('latin1').strip())
    except urllib.error.HTTPError:
        pass


def status():
    guard()
    c = ctx()
    d = peek(c, 0xA0)
    en, = struct.unpack_from('>I', d, OFF_ENABLE)
    rep, conv, send, read, ret = struct.unpack_from('>4Ii', d, OFF_STATS)
    t = peek(c + OFF_TAIL, 16)
    init, long_, lost, back = struct.unpack('>4I', t)
    print(f'enable {en} | reports {rep} converted {conv} sent {send} last send {ret} reads {read}')
    print(f'mode switches pending {init} | too long {long_} lost {lost} put back {back}')
    div = struct.unpack_from('>i', d, 0x74)[0]
    lead, tx, tz = struct.unpack('>3i', peek(c + OFF_LEAD, 12))
    print(f'motion: lead {lead} ms, gain {72 / div:.2f}, neutral offset {tx}/{tz}')
    spin, weak = struct.unpack('>2i', peek(c + OFF_SPIN, 8))
    print(f'heavy rumble: speeds up in {spin} ms, weakest played {weak}')
    r = peek(c - CTX + RX, 4 * RXSZ)
    for i in range(4):
        be, _, hits, queued, fresh = struct.unpack_from('>QQIBB', r, i * RXSZ + 0x28)
        if be:
            print(f'pad {i}: backend {be:#x} wrapped reads {hits} queued {queued} extended {fresh}')
    return en


OFF_STATS, OFF_TAIL, RXSZ = 0x84, 0x608, 0x90


def load():
    img = bytearray(IMG.read_bytes())
    assert hashlib.sha256(img).hexdigest() == SHA, 'wrong image'
    st = re.sub(r'<[^>]+>', ' ', get('/cpursx.ps3').decode('latin1'))
    assert '(XMB)' in st, 'not in the XMB: a game may be running'
    for a, v in SLOTS.items():
        assert q(a) == K + v, f'{a:#x} is hooked already ({q(a):#x}): restart the console first'
    struct.pack_into('>I', img, ENABLE_TAIL, 31)
    with tempfile.NamedTemporaryFile() as f:
        f.write(img); f.flush()
        subprocess.run(['curl', '-sS', '--fail', '-T', f.name, f'ftp://{IP}{REMOTE}'], check=True, timeout=60)
    assert get(REMOTE) == bytes(img), 'upload differs'
    print('uploaded and compared; loading')
    get(f'/kernelplugin.ps3mapi?prx={REMOTE}&load_slot=1')
    time.sleep(2)
    c = ctx()
    assert q(0x3578F8) == c + OFF_RDQ, 'Bluetooth read slot not hooked'
    status()


OFF_RDQ = 0x5D8


OFF_LEAD = 0x618
OFF_SPIN = 0x628                            # s32: spin_ms, large_min


def poke(a, new):
    get(f'/poke.lv2?{a:x}={new:016x}')
    assert q(a) == new, 'poke did not take'


def switch(on):
    c = ctx()
    old = q(c + OFF_ENABLE)
    assert old >> 32 in (31, 63), hex(old)
    poke(c + OFF_ENABLE, (63 if on else 31) << 32 | old & 0xFFFFFFFF)
    time.sleep(1)
    status()


def start():
    load()
    c = ctx()
    time.sleep(2)
    a = struct.unpack('>I', peek(c - CTX + RX + 0x38, 4))[0]
    if a < 32:
        sys.exit('no Bluetooth reports seen yet: turn the controller on, then: on')
    switch(1)


def tune(args):
    c = ctx()
    u = lambda v: v & 0xFFFFFFFF
    for a in args:
        k, v = a.split('=')
        lead, tx, tz = struct.unpack('>3i', peek(c + OFF_LEAD, 12))
        if k == 'lead':
            v = int(v)
            assert -300 <= v <= 300, 'lead: -300..300 ms'
            poke(c + OFF_LEAD, u(v) << 32 | u(tx))
        elif k == 'gain':
            v = round(72 / float(v))
            assert 18 <= v <= 288, 'gain: 0.25..4'
            en = q(c + OFF_ENABLE) >> 32
            assert en in (31, 63), hex(en)
            poke(c + OFF_ENABLE, en << 32 | v)
        elif k in ('spin', 'weak'):
            v = int(v)
            assert 0 <= v <= (500 if k == 'spin' else 104), 'spin: 0..500 ms, weak: 0..104'
            old = q(c + OFF_SPIN)
            poke(c + OFF_SPIN, v << 32 | u(old) if k == 'spin' else old >> 32 << 32 | v)
        elif k == 'neutral':
            if v == 'now':
                s = []
                for _ in range(5):              # raw report: accel at e + 21, x y z
                    r = peek(c - CTX + RX, 0x90)
                    s.append(struct.unpack_from('<3h', r, 0x3E + 3 + 21))
                    time.sleep(0.2)
                tx, tz = (-sorted(x[i] for x in s)[2] for i in (0, 2))
            else:
                assert v == 'flat', 'neutral: now or flat'
                tx = tz = 0
            poke(c + OFF_LEAD, u(lead) << 32 | u(tx))
            poke(c + OFF_LEAD + 8, u(tz) << 32)
        else:
            sys.exit(__doc__)
    status()


if __name__ == '__main__':
    args = sys.argv[1:]
    if len(args) < 2 or not re.fullmatch(r'\d+(\.\d+){3}', args[0]):
        sys.exit(__doc__)
    IP = args[0]
    f = {'start': start, 'load': load, 'status': status, 'on': lambda: switch(1),
         'off': lambda: switch(0), 'tune': lambda: tune(args[2:])}.get(args[1])
    f() if f else sys.exit(__doc__)
