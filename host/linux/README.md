# ZMK HID battery host tools (Linux)

Companion for the `ZMK_BATTERY_USB_HID` firmware module in this repository.

The dongle exposes a second USB HID interface with three standard HID Battery
System reports:

| Report ID | Part |
|---|---|
| 1 | Center (dongle) |
| 2 | Peripheral slot 0 |
| 3 | Peripheral slot 1 |

Linux `hid-input` creates one `power_supply`/UPower battery per report ID:

```
/sys/class/power_supply/hid-<serial>-battery-1
/sys/class/power_supply/hid-<serial>-battery-2
/sys/class/power_supply/hid-<serial>-battery-3
```

Because these are standard batteries, KDE/Plasma, GNOME Settings, XFCE and
other UPower consumers can show them without this helper. The helper gives
friendly Center/Left/Right labels plus a StatusNotifierItem tray icon that
works in the Omarchy tray, KDE, XFCE and other tray hosts.

## Run from the repo

```sh
./host/linux/zmk-battery
./host/linux/zmk-battery --compact
./host/linux/zmk-battery --json
./host/linux/zmk-battery --waybar
./host/linux/zmk-battery-tray
```

`--swap` (or `ZMK_BATTERY_SWAP=1`) swaps the Left/Right labels because ZMK
assigns peripheral slot indices in pairing order, not by physical side.

Environment variables:

- `ZMK_BATTERY_SYSFS` – alternate power_supply directory (for tests).
- `ZMK_BATTERY_MODEL_FILTER` – substring required in `model_name`; default
  `ZMK`. Set empty to accept any HID battery device.
- `ZMK_BATTERY_SWAP` – `1/true/yes` swaps left/right labels.

## Tests

```sh
python3 host/linux/test_zmk_battery.py
```

## Install (optional)

```sh
sh host/linux/install.sh
```

This installs `zmk-battery`, `zmk-battery-tray` and `zmk_battery_core.py` into
`~/.local/bin`. Then run `zmk-battery-tray` from your autostart or pin its
system tray item.
