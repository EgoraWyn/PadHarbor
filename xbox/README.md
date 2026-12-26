# Xbox controller by USB cable on PS3HEN 4.93 (beta)

`xboxpad.sprx` is a plugin for the PS3's menu (VSH). It makes an Xbox Series X|S
controller (**model 1914**, USB `045e:0b12`) work as a PS3 controller over its USB cable.

It runs in memory only. Nothing is installed, and a restart removes it.

> **Beta, at your own risk.** Tested on **one** console (Super Slim, 4.93 CEX, PS3HEN
> 3.6.0) with **one** controller. Save your game before loading it.

> **Known problem: the test console hung twice.** Once while loading the plugin (the same
> file loaded normally later), once after about 14 minutes of GTA V with a newer build,
> while a PC was reading memory through webMAN many times a second. The cause of neither is
> proven. This is for people who want to test and help, not a finished release.

> **If webMAN stops answering or the console hangs, switch it off right away** (hold the
> power button). webMAN can control the fan; if it hangs, the fan can stay at its last
> speed while the console heats up. The test console showed its heat warning both times. A
> fixed, higher fan speed in webMAN is safer while testing.

## What works

| Xbox controller by cable | State |
|---|---|
| Buttons, sticks, triggers | works in the XMB, Sly 3, LittleBigPlanet and GTA V |
| Xbox button | works as the PS button |
| Share button | a second Select |
| Games that ignore virtual controllers (GTA V) | work (`xboxpad.sprx`: connect the controller before the game starts) |
| Unplugging and plugging in again | works in the XMB. In GTA V it works if you are back within 15 seconds; after a longer break the game ignores the controller until it is restarted |
| Rumble | works in GTA V with the kernel part, by cable and Bluetooth; feel still being tuned; source only |
| Battery level | not yet |
| Wireless | works in the XMB and in GTA V with one USB Bluetooth dongle; source only, see below |
| Motion | the controller has no motion sensor |
| Other Xbox models | untested, and this version ignores them |

## Steps

You need webMAN MOD (full).

1. **Put fresh batteries in the controller.** With weak ones the PS3 recognised it but
   got no input, and without batteries it did not connect at all.
2. Copy `xboxpad.sprx` to `/dev_hdd0/tmp/` over FTP.
3. Enable HEN, wait a minute in the XMB, then open in the PS3 browser:
   `http://localhost/loadprx.ps3?prx=/dev_hdd0/tmp/xboxpad.sprx&slot=3`
   (use another slot if 3 is taken). Load it once per start.
4. Plug the controller in and press the Xbox button if nothing happens.

**It moves the menu but not the game?** It is probably player 2, because another
controller was on first. Turn that one off and plug the Xbox controller in again, or use
Settings > Accessory Settings > Reassign Controllers.

**Console frozen?** Hold the power button until it switches off. The plugin is gone
after that.

## Buttons

A = Cross, B = Circle, X = Square, Y = Triangle, LB/RB = L1/R1, LT/RT = L2/R2,
View and Share = Select, Menu = Start, Xbox = PS.

## What it changes in memory

The PS3 marks a virtual controller as type 5, and GTA V ignores such a controller.
Right after connecting the plugin gives **its own** controller the vendor, product and
type of a DualShock 3: one 8-byte write to a kernel data object, nothing on disk
(`src/padtype.c`). It first compares three pieces of kernel code; if they are not those
of 4.93 CEX it writes nothing, and such games may then ignore the controller.

After unplugging, the controller stays registered for 15 seconds with nothing pressed, so a
game does not notice a short interruption. It is also not paused by it. For longer
breaks there is a kernel part, `src/kernel/xk.c`: with it GTA V took the controller back
after two minutes unplugged. `xboxpad.sprx` works without it, but then has no
rumble and no such reconnect.

## Wireless

Not possible with the PS3's own Bluetooth: this controller uses Bluetooth LE only, and
the chip of the tested Super Slim reports no LE support. The plugin therefore has its own
small LE driver for a USB dongle. So far it knows one: **Mercusys MA530** (USB ID
2c4e:0115, chip RTL8761BU). On the test console it pairs, reconnects by itself, and
plays GTA V with rumble. `xboxpad.sprx` here is an older build without it: build the plugin
yourself (below), and the kernel part with `make xk.bin` in `src/kernel`.

To pair, hold the pairing button until the light blinks clearly faster. It takes some
seconds longer than one expects; only then the plugin accepts the controller.

The dongle needs its firmware, `rtl8761bu_fw.bin` and `rtl8761bu_config.bin` from
[linux-firmware](https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git/tree/rtl_bt),
in `/dev_hdd0/tmp/`. The plugin writes `xboxpad_key.bin` there: it holds the key of your
controller, do not share it.

## Reporting a problem

Attach `/dev_hdd0/tmp/xboxpad.log`. It holds USB messages, the Xbox button and the first
input packet, but not the controller's device ID.

## Another wired Xbox-type controller?

Contributions are welcome. Many use the same protocol (GIP) and mainly need their USB ID
in `src/gippad.h`. For the GameSir G7 SE, use the original project below.

## Build and test

```
docker build -t ps3-psl1ght-045c225 - < xbox/dev/Dockerfile
xbox/dev/build.sh [outdir]
tests/xbox/run.sh
```

The signed `.sprx` differs with the time of signing; to compare two builds use the `.prx`.

Keep the PSL1GHT version in the Dockerfile: our plugin built with a newer one froze the
console on load.

## Credits

Based on [gippad](https://github.com/YouSsefDjOGeek/ps3-gippad-gamesir-ge7-se) by
YouSsefDjOGeek. Packets follow Linux's `xpad.c`. Licence: GPL-2.0.
