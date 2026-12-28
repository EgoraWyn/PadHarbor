<p align="center"><img src="assets/logo.svg" width="128" alt="PadHarbor logo: a tilted controller"></p>

# PadHarbor

### DualSense and Xbox controllers on PS3 HEN

One plugin that lets a PS3 with **PS3HEN on firmware 4.93** use a PS5 or Xbox Series controller,
in the menu and in games, also both at the same time.

**[Download](https://github.com/EgoraWyn/PadHarbor/releases)** · **[How to install it](INSTALL.md)** · [Report a problem](https://github.com/EgoraWyn/PadHarbor/issues)

> **Beta, at your own risk.** Tested on one console, a Super Slim with PS3HEN 3.6.0. It has hung
> three times with PadHarbor running, and the cause is not proven. Read
> [Known problems](#known-problems) first.

## What works

| | DualSense (PS5) | Xbox Series X\|S, model 1914 | Xbox Series X\|S, model 1914 |
|---|---|---|---|
| **Connection** | Bluetooth | USB Bluetooth dongle | USB cable |
| Buttons, sticks, triggers | yes | yes | yes |
| PS button | yes | Xbox button | Xbox button |
| Rumble | yes | yes, needs tuning | yes, needs tuning |
| Motion | yes | the controller has none | the controller has none |
| Battery in the PS menu | yes | yes | no |
| Reconnects during a game | yes | yes | yes |
| Extra hardware | none | Mercusys MA530 | none |

Played with it: GTA V, LittleBigPlanet, and Minecraft in split screen with both controllers.
More in the details: [DualSense](hen/README.md) · [Xbox](xbox/README.md).

**Not supported:** other firmware than 4.93, CFW, PS2 games, other dongles, other Xbox models.

## Quick start

1. Unpack the download and copy what is inside the folder `usb` to a **FAT32** USB stick.
2. If you have your own `/dev_hdd0/boot_plugins.txt`, copy its lines to the list on the stick:
   HEN reads that one instead.
3. Plug the stick in, start the console and enable HEN. **"PadHarbor is on"** appears.
4. DualSense: pair it in the PS3's Bluetooth settings. Xbox: plug in the cable, or the dongle and
   hold the controller's pairing button until it blinks faster.

The [installation guide](INSTALL.md) has every step, the start from the hard disk, and how to switch it off.

## Is it safe?

- It starts after HEN and does not change the firmware, so it cannot keep the console from starting.
- Without the stick everything is as before.
- If the console freezes within three minutes of the start, PadHarbor stays off until you allow
  it again.
- On a kernel it does not recognise, the system parts refuse to load.

## Known problems

- **Hangs.** Two with earlier builds: one while loading, one while a PC kept reading the console's
  memory through webMAN. One with version 0.1.0, after 22 hours, when starting PKGi; similar hangs
  of PKGi are reported without PadHarbor. No cause is proven.
  **If the console hangs, switch it off right away** (hold the power button): the fan may stay
  slow while it heats up.
- The Xbox controller's rumble is not nice yet.
- If a controller moves the menu but not the game, another one is player 1: Settings > Accessory
  Settings > Reassign Controllers.

## Help wanted

Most useful are reports from other consoles, also when everything worked: open an
[issue](https://github.com/EgoraWyn/PadHarbor/issues) with your model, HEN version and
`/dev_hdd0/padharbor/log.txt` (never `key.bin`). Support for other controllers and dongles is welcome too.

**Next:** better rumble on the Xbox controller, DualShock 4 and DualSense Edge, other dongles.

## For developers

| Folder | |
|---|---|
| [`xbox/`](xbox/README.md) | the plugin: start and safety switch, Xbox controller, Bluetooth LE for the dongle |
| [`hen/`](hen/DEVELOPMENT.md) | the DualSense kernel part for HEN |
| `tests/xbox/`, `tests/hen/` | tests that run on a PC |
| `dist/` | the files of the download |
| `src/`, `ps3_ready/`, `ps2_netemu/`, `docs/` | from the original CFW project; `src/kernel/` is shared. [Its page](docs/ORIGINAL_CFW.md) |

## Credits

Built on [PS3-Dualsense](https://github.com/MrPrinceYL/PS3-Dualsense) by MrPrinceYL, a fork of
[DualSense-PS3](https://github.com/domyno6773/DualSense-PS3) by domyno6773, and on
[gippad](https://github.com/YouSsefDjOGeek/ps3-gippad-gamesir-ge7-se) by YouSsefDjOGeek. The older
projects behind them are named on the [original page](docs/ORIGINAL_CFW.md#credits). The dongle's
firmware is Realtek's, from linux-firmware.

Licence: GPL-2.0, see [LICENSE](LICENSE). Not affiliated with Sony or Microsoft.
