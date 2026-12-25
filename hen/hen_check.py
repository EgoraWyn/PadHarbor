#!/usr/bin/env python3
"""Read-only check: does this console's LV2 match what the HEN payload expects?

  1. On the PS3, with HEN on, webMAN MOD (full) running and ds5k_hen.bin NOT
     loaded since the last boot, open http://localhost/dump.ps3?lv2
     -> /dev_hdd0/dump_lv2.bin (8 MB)
  2. Copy that file to the PC and run:  python3 hen/hen_check.py dump_lv2.bin

Nothing is sent to the console. Addresses come from src/kernel/ds5k.h.
The dump is a copy of kernel memory: keep it private.
Exit code 0 = everything required matches, 1 = do not load the payload.
"""
import re, struct, sys
from pathlib import Path

K = 0x8000000000000000
HDR = Path(__file__).resolve().parent.parent / 'src/kernel/ds5k.h'


def constants():
    c = {}
    for line in HDR.read_text().splitlines():
        m = re.match(r'#define (DS5K_\w+)\s+(?:DS5K_K\()?(0x[0-9A-Fa-f]+)\)?', line)
        if m:
            c[m[1]] = int(m[2], 16)
        f = re.search(r'#define (DS5K_OPD_\w+).*?FUN_([0-9A-F]+)', line)
        if f:
            c['F:' + f[1]] = int(f[2], 16)
    return c


# code words the CFW payloads patch: unmodified, they fingerprint the same code
WORDS = {'DS5K_RX_LI1': 0x38A00041, 'DS5K_RX_LI2': 0x38E00041, 'DS5K_RX_LI3': 0x38E00041,
         'DS5K_PM_MATCH_BNE': 0x409EFF8C, 'DS5K_PM_MATCH_B': 0x4BFFFFBC,
         'DS5K_PM_GETID': 0x38000004, 'DS5K_PM_SETID': 0x38000005,
         'DS5K_PM_DONE': 0x4BFFEF2C, 'DS5K_PM_REGISTER': 0x48017845,
         'DS5K_BT_SETREC': 0x48001485, 'DS5K_PM_PAIRED': 0x4BFFFF18,
         'DS5K_HGM_REG_CALL': 0x4BFF8E51}
# device-object fields the payload uses: some load/store in the HID gamepad
# driver must have exactly this displacement
FIELDS = {0x54: 'unregistered', 0xB0: 'decoded state', 0xD1: 'new data', 0x2E8: 'button map',
          0x2F4: 'PS button', 0x310: 'rumble request', 0x312: 'kernel rumble sender', 0x357: 'motors'}
DRIVER = (0xD62F8, 0xE1044)
USED = ('REPORT', 'READ', 'READ40', 'IOCTL', 'HID_SEND')
# Bluetooth receive (v2)
USED_BT = ('BT_RDQ', 'BT_LINK', 'L2CAP_SEND', 'BT_LOCK', 'BT_UNLOCK', 'BT_CONN', 'BT_RXTX', 'FIFO_BACK')


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    d = Path(sys.argv[1]).read_bytes()
    if len(d) < 0x500000:
        sys.exit(f'{sys.argv[1]}: only {len(d):#x} bytes, not a full LV2 dump')
    c = constants()
    q = lambda a: struct.unpack_from('>Q', d, a)[0]
    w = lambda a: struct.unpack_from('>I', d, a)[0]
    bad = warn = 0

    def need(ok, text):
        nonlocal bad
        bad += not ok
        print(('ok    ' if ok else 'WRONG ') + text)

    def info(ok, text):
        nonlocal warn
        warn += not ok
        print(('ok    ' if ok else 'note  ') + text)

    vt = c['DS5K_VTABLE']
    print('-- required by the HEN payload')
    for slot, opd in (('REPORT', 'REPORT'), ('READ', 'READ'), ('READ40', 'READ40'), ('IOCTL', 'IOCTL')):
        a = vt + c['DS5K_VT_' + slot]
        need(q(a) == K + c['DS5K_OPD_' + opd], f'vtable {slot:7s} {a:#x} = {q(a):#x}')
    for n in USED:
        o, f = c['DS5K_OPD_' + n], c['DS5K_FN_' + n]
        need(q(o) == K + f and q(o + 8) == K + c['DS5K_TOC'], f'function {n:8s} {o:#x} -> {q(o):#x}, TOC {q(o + 8):#x}')
    a = c['DS5K_BT_VT_RDQ']
    need(q(a) == K + c['DS5K_OPD_BT_RDQ'], f'BT backend read slot {a:#x} = {q(a):#x}')
    for n in USED_BT:
        o, f = c['DS5K_OPD_' + n], c['F:DS5K_OPD_' + n]
        need(q(o) == K + f and q(o + 8) == K + c['DS5K_TOC'], f'function {n:10s} {o:#x} -> {q(o):#x}')
    for n in ('PADMGR_PP', 'HGM_PP', 'BTMGR_PP', 'HIDLIST_PP'):
        p = q(c['DS5K_' + n]) - K
        ok = 0x10000 <= p < 0x800000 and p % 8 == 0
        need(ok, f'variable {n:9s} -> {p + K:#x}' if p >= 0 else f'variable {n} is not a kernel pointer')
        if ok and p + 8 <= len(d):
            need(q(p) >> 28 == K >> 28, f'object   {n[:-3]:9s} {q(p):#x}')
    a = c['DS5K_FN_ALLOC']
    need(w(a) != 0, f'allocator {a:#x} starts with {w(a):#010x} (PS3HEN calls it too)')
    print('-- required by the safety switch (ds5k_auto.bin)')
    g = dict(re.findall(r'#define (GUARD_\w+)\s+(0x[0-9A-Fa-f]+)', (HDR.parent / 'guard.h').read_text()))
    for n, want in re.findall(r'\.long (GUARD_FN_\w+),\s*(0x[0-9A-Fa-f]+)', (HDR.parent / 'guard.S').read_text()):
        a, h = int(g[n], 16), 0
        for i in range(16):
            h = (h * 31 + w(a + 4 * i)) & 0xFFFFFFFF
        need(h == int(want, 16), f'function {n[9:]:8s} {a:#x}: fingerprint {h:#010x}')
    a = int(g['GUARD_FS_SLOT'], 16)
    need(q(a) == K + int(g['GUARD_FS_PP'], 16), f'file system {a:#x} -> {q(a):#x}')
    print('-- device fields (loads and stores in the HID gamepad driver)')
    seen = {}
    for a in range(*DRIVER, 4):
        i = w(a)
        if 32 <= i >> 26 <= 55 or i >> 26 in (58, 62):
            disp = i & (0xFFFC if i >> 26 in (58, 62) else 0xFFFF)
            seen[disp] = seen.get(disp, 0) + 1
    for off, name in FIELDS.items():
        need(seen.get(off, 0) > 0, f'+{off:#05x} {name}: used {seen.get(off, 0)}x')
    print('-- same code as 4.84? (not needed by the HEN payload)')
    for n, v in WORDS.items():
        info(w(c[n]) == v, f'{n:20s} {c[n]:#x} = {w(c[n]):#010x}')
    for n in sorted(k[2:] for k in c if k.startswith('F:')):
        if n[9:] not in USED + USED_BT and n in c and c[n] < 0x352230:
            info(q(c[n]) == K + c['F:' + n], f'{n:26s} -> {q(c[n]):#x}')
    print()
    if bad:
        print(f'{bad} required item(s) wrong: do NOT load the payload on this console.')
    else:
        print('All required items match.' + (f' {warn} optional item(s) differ from 4.84.' if warn else
              ' Everything known from 4.84 is identical.'))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
