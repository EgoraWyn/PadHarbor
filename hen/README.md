# DualSense on PS3HEN 4.93 (beta)

> **Most people want [PadHarbor as one plugin](../INSTALL.md)**, which contains this. This page
> has the details, and the DualSense part on its own.

`ds5k_hen.bin` is an 8 KB kernel payload for consoles that run HEN instead of
CFW (Super Slim, late Slims). With it the PS3's own controller driver handles a
DualSense over Bluetooth much like a DualShock 3, rumble and motion included.

It lives in memory only. Nothing is installed, and a restart removes it.

> **Beta, at your own risk.** It is kernel code and has run on **one** console so
> far: a Super Slim with 4.93 CEX and PS3HEN 3.6.0. A bug can freeze the console,
> so save your game first. Only firmware 4.93 is supported; on a kernel it does
> not recognise it changes nothing.

> **If webMAN stops answering or the console hangs, switch it off right away** (hold the
> power button). webMAN can control the fan; if it hangs, the fan can stay at its last
> speed while the console heats up. This happened twice on the test console, both times with
> the Xbox plugin.

## What works

| DualSense over Bluetooth | State |
|---|---|
| Buttons, sticks, L2/R2 pressure | works |
| Rumble | works, tested in The Last of Us and GTA V; the DualShock 3 motor feel (below) in GTA V |
| Motion | works, but felt late in GTA V; can be tuned (below) |
| Player number | works: lightbar colour per player |
| Battery | works: low battery and charging are shown |
| Disconnecting and reconnecting during a game | works, tested in GTA V |
| PS button | works: opens the menu in a game and returns to it |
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

## Start it together with HEN (optional, new)

The safety switch was tested on a console (good start, cut-short start, reset). Being
started by HEN itself from the list below has not been tried on a console yet.

PS3HEN loads the kernel plugins listed in `boot_plugins_kernel.txt` each time HEN
starts. `ds5k_auto.bin` is made for that: the same payload with a safety switch.

It writes "1" to `/dev_hdd0/tmp/ds5k_guard.txt`, loads the payload, and writes "0"
after three minutes. **If the console freezes in between, the "1" stays, and from then
on it loads nothing** until you delete that file, with a file manager or by opening
`http://localhost/delete.ps3/dev_hdd0/tmp/ds5k_guard.txt` in the PS3 browser. HEN
itself starts as usual.

Use the manual steps above for a few days first. Then:

- **USB stick:** copy `ds5k_auto.bin` and `autostart/usb/boot_plugins_kernel.txt` to the
  top folder of a FAT32 stick, leave it plugged in and enable HEN.
- **Hard disk, once the stick works:** copy `ds5k_auto.bin` and
  `autostart/hdd/boot_plugins_kernel.txt` to `/dev_hdd0/`. If you already have a
  `boot_plugins_kernel.txt` there, add the line to it instead of replacing it.

Good to know:

- Switching off or restarting within the three minutes looks like a freeze: delete the
  file to switch it on again. A freeze later than that is not noticed.
- Nothing runs before you enable HEN, so it cannot stop the console from starting.
- HEN reads the list on a stick before the one on the hard disk. A stick with an empty
  `boot_plugins_kernel.txt` therefore skips the hard disk's list. HEN's source also
  skips all boot plugins while R2 is held as HEN starts.
- To remove it, delete the two files.

This is not `boot_plugins.txt`, which lists webMAN and others. Leave that one alone.

## Rumble like a DualShock 3

A DualShock 3 has two spinning weights. The heavy one needs time to speed up and does
not turn at all for weak requests, while a DualSense jumps to almost half strength at
the weakest one. Both were measured (one controller each), and the payload now follows
the DualShock 3: rumble builds up, and requests below 64 of 255 stay silent. How long the
DualSense takes to stop is up to its own firmware. The light motor is unchanged.

## Tuning rumble and motion (optional, needs a PC)

`ds5k_tool.py` talks to webMAN over the network and changes settings while you play:

```
python3 hen/ds5k_tool.py <PS3 IP> tune neutral=now    # current position = centre
python3 hen/ds5k_tool.py <PS3 IP> tune lead=80        # against games that smooth motion
python3 hen/ds5k_tool.py <PS3 IP> tune gain=1.5       # stronger
python3 hen/ds5k_tool.py <PS3 IP> tune neutral=flat lead=0 gain=1    # defaults
python3 hen/ds5k_tool.py <PS3 IP> tune spin=30        # rumble builds up faster (default 60 ms)
python3 hen/ds5k_tool.py <PS3 IP> tune weak=80        # silence more weak rumble (default 64)
python3 hen/ds5k_tool.py <PS3 IP> tune spin=0 weak=0  # rumble without the DualShock 3 feel
python3 hen/ds5k_tool.py <PS3 IP> status
```

If `lead` makes things worse, try a negative value and please report it.

## Planned

Ideas, not promises, and none of it is in this release:

- One tool for all of it: today the DualSense payload and the
  [Xbox plugin](../xbox/README.md) are two files, and using both together is untested.
- Xbox controllers: by cable they already work in beta. Rumble comes next, then wireless
  with a USB Bluetooth dongle.
- Other brands, depending on what each one sends and on contributions.
- More testing: several controllers at once, DualSense Edge, other consoles.

## Known problem

The test console froze twice in one evening: while Sly Cooper: Thieves in Time was
loading with this payload active, and later while HEN was being enabled, before anything of
ours was loaded. The cause is not known.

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
