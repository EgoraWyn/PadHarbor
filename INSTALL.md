# Installing PadHarbor

For a PS3 with **firmware 4.93 and PS3HEN**. On other firmware the system parts refuse to
load. PadHarbor starts after HEN: it does not change the firmware and cannot keep the
console from starting.

> **Beta, at your own risk.** Tested on one console (Super Slim, PS3HEN 3.6.0). Save your game first.

> **If the console hangs or webMAN stops answering, switch it off right away** (hold the
> power button). webMAN can control the fan; if it hangs, the fan can stay slow while the
> console heats up. This happened twice with earlier builds, once while loading and once while
> a PC was reading the console's memory through webMAN all the time. The cause is not proven.
> With version 0.1.0 it happened once, after 22 hours, when starting PKGi. Similar hangs of PKGi are
> reported without PadHarbor.

## You need

- a USB stick, formatted as **FAT32** (any size). NTFS and exFAT do not work.
- for a wireless Xbox controller: a **Mercusys MA530** USB Bluetooth dongle. Others are not supported yet.

## From a USB stick (recommended)

1. Copy everything from the folder `usb` to the top of the stick, so that it holds
   `boot_plugins.txt` and the folder `padharbor`.
2. **Check your own plugin list.** With this stick in, HEN reads the list on the stick
   *instead of* `/dev_hdd0/boot_plugins.txt`. The one here starts webMAN MOD from its usual
   place and then PadHarbor. If your list has other lines, copy them to the top of the one on the stick.
3. Plug the stick in, start the console, enable HEN. After about ten seconds
   **"PadHarbor is on"** appears. Leave the console on for three minutes the first time.

Without the stick everything is as before.

## From the hard disk

Use the stick for a few days first.

1. Copy the folder `padharbor` to `/dev_hdd0/` (for example with webMAN's FTP server).
2. Make a copy of `/dev_hdd0/boot_plugins.txt`, then add this line at its end:
   `/dev_hdd0/padharbor/padharbor.sprx`

## Controllers

**DualSense, Bluetooth.** Pair it once: hold Create + PS until it blinks, then Settings >
Accessory Settings > Manage Bluetooth Devices. After that the PS button connects it.

**Xbox Series X|S (model 1914), USB cable.** Plug it in. Fresh batteries help: with weak
ones it did not work.

**Xbox Series X|S (model 1914), dongle.** Plug the dongle in. Switch the controller on and hold
its small pairing button until the light blinks clearly faster; that can take some seconds.
Later the Xbox button is enough. PadHarbor remembers one Xbox controller.

**It moves the menu but not the game?** Another controller is player 1: Settings > Accessory
Settings > Reassign Controllers.

## Switching it off

- **By itself:** if the console freezes or is switched off within the first three minutes,
  PadHarbor stays off from then on and says so. To switch it on again, delete
  `/dev_hdd0/padharbor/guard.txt`.
- **With a stick:** put an empty file named `PADHARBOR_OFF.txt` on it.
- **All plugins:** by its source code, HEN skips them while R2 is held as it starts (not tested).
- **For good:** remove the stick, or the line in `boot_plugins.txt`, and delete `/dev_hdd0/padharbor`.

A freeze later than three minutes after the start does not switch it off.

## Rumble of the Xbox controller

Optional: a text file `/dev_hdd0/padharbor/rumble.txt` with four numbers, read when the
controller connects. `55 35 40 50` is the default:
heavy motor in percent, light motor in percent, length of the first push in milliseconds,
and how much the light motor takes over from the heavy one (0 = nothing).

## Reporting a problem

Open an issue and attach `/dev_hdd0/padharbor/log.txt`; after a freeze also
`log_previous.txt`. They hold no addresses or serial numbers. **Never share `key.bin`:** it is
the key of your controller.
