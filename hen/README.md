# DualSense on PS3HEN 4.93 (beta)

`ds5k_hen.bin` is an 8 KB kernel payload for consoles that run HEN instead of
CFW (Super Slim, late Slims). With it the PS3's own controller driver handles a
DualSense over Bluetooth much like a DualShock 3, rumble and motion included.

It lives in memory only. Nothing is installed, and a restart removes it.

> **Beta, at your own risk.** It is kernel code and has run on **one** console so
> far: a Super Slim with 4.93 CEX and PS3HEN 3.6.0. A bug can freeze the console,
> so save your game first. Only firmware 4.93 is supported; on a kernel it does
> not recognise it changes nothing.

## What works

| DualSense over Bluetooth | State |
|---|---|
| Buttons, sticks, L2/R2 pressure | works |
| Rumble | works, tested in The Last of Us |
| Motion | works, but felt late in GTA V; can be tuned (below) |
| Battery level, player LEDs | implemented, display not confirmed yet |
| PS button | implemented, not confirmed inside games yet |
| Several DualSense at once (up to 4) | only tested in emulation |

Also there but untested on a console: DualSense Edge, and the DualSense by cable.
DualShock 4: only the PS button is added.
Not supported on HEN: pairing by plugging in the cable, and PS2 games.

## Steps

Stop at the first step that does not go as described.

1. **Pair the controller** without the payload: hold Create + PS until it blinks,
   then Settings > Accessory Settings > Manage Bluetooth Devices. Buttons and
   sticks should work now. If not, the payload will not help.
2. **Check the kernel** (recommended). With HEN on and webMAN MOD (full) running,
   open `http://localhost/dump.ps3?lv2` in the PS3 browser. Copy
   `/dev_hdd0/dump_lv2.bin` to a PC and run
   `python3 hen/hen_check.py dump_lv2.bin`. Go on only if it says "All required
   items match". The dump is Sony's code: do not upload or share it.
3. **Load it.** Close games. Put `ds5k_hen.bin` on a FAT32 USB stick and open in
   the PS3 browser:
   `http://localhost/kernelplugin.ps3mapi?prx=/dev_usb000/ds5k_hen.bin&load_slot=1`
   (`dev_usb001` if the stick is in the other port). Load it once per start.
4. **Try it** in the XMB first, then in a game.

**If the controller stops responding:** turn it off and on (hold PS). **If the
console freezes:** hold the power button until it switches off. The payload is
gone after that.

webMAN's Unload button does not switch it off; a restart does.

## Start it together with HEN (optional, not tested yet)

PS3HEN loads the kernel plugins listed in `boot_plugins_kernel.txt` each time HEN
starts, and looks on a USB stick first. Do this only after a few days without
problems:

1. Copy `ds5k_hen.bin` and `autostart/boot_plugins_kernel.txt` to the top folder
   of a FAT32 USB stick.
2. Leave the stick plugged in and enable HEN as usual.

To undo it, pull the stick out. HEN's source also skips all boot plugins while R2
is held as HEN starts. Prefer the stick to `/dev_hdd0`: if the payload ever froze
the console at that point, a file on the hard disk would be harder to get rid of.

This is not `boot_plugins.txt`, which lists webMAN and others. Leave that one alone.

## Tuning motion (optional, needs a PC)

`ds5k_tool.py` talks to webMAN over the network and changes settings while you play:

```
python3 hen/ds5k_tool.py <PS3 IP> tune neutral=now    # current position = centre
python3 hen/ds5k_tool.py <PS3 IP> tune lead=80        # against games that smooth motion
python3 hen/ds5k_tool.py <PS3 IP> tune gain=1.5       # stronger
python3 hen/ds5k_tool.py <PS3 IP> tune neutral=flat lead=0 gain=1    # defaults
python3 hen/ds5k_tool.py <PS3 IP> status
```

If `lead` makes things worse, try a negative value and please report it.

## Reporting a problem

Say which console model, firmware, HEN and webMAN version you have, which
controller, the game, and what you did just before. Add the output of
`ds5k_tool.py <PS3 IP> status` if you can. Never attach a kernel dump.

## Please do not

- use `ds5k.bin`, `ds5p.bin` or the `.sprx` from `ps3_ready/` on HEN: they are for CFW;
- use this file on CFW, or on a firmware other than 4.93.

How it works, building and tests: [DEVELOPMENT.md](DEVELOPMENT.md).

## Credits

Based on [MrPrinceYL/PS3-Dualsense](https://github.com/MrPrinceYL/PS3-Dualsense),
which is a fork of [domyno6773/DualSense-PS3](https://github.com/domyno6773/DualSense-PS3).
Licence: GPL-2.0, as the rest of the repository.
