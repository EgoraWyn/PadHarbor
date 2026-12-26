# Xbox controller on PS3HEN 4.93 (beta)

Part of PadHarbor: an Xbox Series X|S controller (**model 1914**, USB `045e:0b12`, Bluetooth
`045e:0b13`) as a PS3 controller, by USB cable or through a USB Bluetooth dongle.
[How to install it](../INSTALL.md), including the warning about the two hangs.

## What works

| | State |
|---|---|
| Buttons, sticks, triggers | XMB, GTA V, Minecraft (split screen with a DualSense), Sly 3, LittleBigPlanet |
| Xbox button | the PS button |
| Share button | a second Select |
| Rumble | works in GTA V; the newest tuning has not been judged yet |
| Battery | shown by the PS3, dongle only |
| Reconnecting during a game | works, by cable and dongle |
| Several Xbox controllers | one at a time; the cable has priority over the dongle |
| Motion | the controller has no motion sensor |
| Other Xbox models | untested, and this version ignores them |

Known: over the dongle the link dropped twice in one session and came back after about four
seconds; the game kept the player. A fix is in, a long test is still missing.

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
after two minutes unplugged. It also passes rumble and battery on. It replaces two entries
of the virtual controller's function table and is inside `padharbor.sprx`.

## Wireless

Not possible with the PS3's own Bluetooth: this controller uses Bluetooth LE only, and
the chip of the tested Super Slim reports no LE support. So the plugin has its own small LE
driver (`src/ble.c`) for a USB dongle. It knows one: **Mercusys MA530** (USB ID 2c4e:0115,
chip RTL8761BU). Its firmware comes from
[linux-firmware](https://git.kernel.org/pub/scm/linux/kernel/git/firmware/linux-firmware.git/tree/rtl_bt)
and is part of the download, under [Realtek's licence](../dist/usb/padharbor/LICENCE.rtlwifi_firmware.txt).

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
