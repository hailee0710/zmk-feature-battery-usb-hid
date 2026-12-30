# ZMK Feature: Battery over USB HID

A ZMK module that exposes the battery level of a split keyboard's **central + peripherals** over a second USB HID interface, using standard HID Battery System reports. No Bluetooth link to the host and no custom kernel driver are needed.

Tested on Flake (central dongle + left/right peripherals) with ZMK v0.3, Linux 7.3 (Omarchy) and UPower 1.91.

## How it works

The module adds `HID_1` (a second HID interface) with three HID Battery System reports:

| Report ID | Part |
|---|---|
| 1 | central / dongle |
| 2 | peripheral slot 0 |
| 3 | peripheral slot 1 |

Linux `hid-input` creates one `power_supply` per report ID:

```
/sys/class/power_supply/hid-<serial>-battery-1
/sys/class/power_supply/hid-<serial>-battery-2
/sys/class/power_supply/hid-<serial>-battery-3
```

UPower picks them up automatically, so KDE Plasma, GNOME Settings, XFCE and other desktop environments can show them without extra software. Values are live (`GET_REPORT` returns the current ZMK battery state) and are pushed as input reports whenever the central or a peripheral reports a new level.

The descriptor contains a field-less `Generic Desktop / System Control` application collection. Linux's `hidinput_connect()` ignores interfaces whose only application collection is Power (0x84); this harmless collection lets hid-input parse the Battery System fields on a standalone battery interface.

> On a USB-powered dongle without a battery, the central reading comes from the board's battery divider/VBATT and will normally show 100% (UPower marks it fully-charged). Hide it in your desktop if you only care about the halves.

## Requirements

- ZMK v0.3 (tested) with USB support (`CONFIG_ZMK_USB=y`, the default for a central/dongle build).
- `CONFIG_ZMK_BATTERY_REPORTING=y` (default with BLE).
- Split central with battery fetching enabled:
  ```kconfig
  CONFIG_ZMK_SPLIT_BLE_CENTRAL_PERIPHERALS=2
  CONFIG_ZMK_SPLIT_BLE_CENTRAL_BATTERY_LEVEL_FETCHING=y
  ```
- Linux kernel with `CONFIG_HID_BATTERY_STRENGTH=y` (enabled on most desktop distros; UPower is optional for the host CLI/tray).
- Enough free USB endpoints for one more HID interface (the nRF52840 handles dongle keyboard HID + CDC ACM Studio + this HID interface).

## Installation (ZMK config)

1. Add the module to `config/west.yml`:

   ```yaml
   manifest:
     remotes:
       - name: zmkfirmware
         url-base: https://github.com/zmkfirmware
       - name: hailee0710
         url-base: https://github.com/hailee0710
     projects:
       - name: zmk
         remote: zmkfirmware
         revision: v0.3
         import: app/west.yml
       - name: zmk-feature-battery-usb-hid
         remote: hailee0710
         revision: main
     self:
       path: config
   ```

2. Enable it in the dongle/central shield `.conf` (not in the shared config that peripherals also compile):

   ```kconfig
   CONFIG_ZMK_BATTERY_USB_HID=y
   CONFIG_USB_HID_DEVICE_COUNT=2
   ```

   `CONFIG_USB_HID_DEVICE_COUNT=2` is required so Zephyr creates `HID_1` for this module. Do not enable this on peripherals: they do not have USB.

3. Build and flash the dongle. Check on the host:

   ```sh
   ls /sys/class/power_supply/hid-*-battery-*
   upower -e | grep hid
   ```

## Linux host tools

See [`host/linux/README.md`](host/linux/README.md). They give friendly Center/Left/Right labels and a StatusNotifierItem tray icon usable in Omarchy's tray, KDE, XFCE and other tray hosts:

```sh
./host/linux/zmk-battery
./host/linux/zmk-battery --compact
./host/linux/zmk-battery --json
./host/linux/zmk-battery --waybar
./host/linux/zmk-battery-tray
```

ZMK assigns peripheral slot indices in pairing order, not by physical side. If Left/Right are reversed, run with `--swap` or set `ZMK_BATTERY_SWAP=1`.

Install (optional):

```sh
sh host/linux/install.sh
```

## Tests

```sh
python3 host/linux/test_zmk_battery.py
```

## Files

```
Kconfig                  CONFIG_ZMK_BATTERY_USB_HID
CMakeLists.txt           builds src/battery_usb_hid.c
src/battery_usb_hid.c    HID_1 descriptor, GET_REPORT, event listeners
zephyr/module.yml        Zephyr module manifest
host/linux/              CLI, tray app, sysfs reader, tests, docs
```
