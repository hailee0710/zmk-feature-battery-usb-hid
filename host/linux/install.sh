#!/bin/sh
# Install the Linux host tools into ~/.local/bin.
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
DEST=${1:-"$HOME/.local/bin"}

install -d "$DEST"
install -m 755 "$SCRIPT_DIR/zmk-battery" "$DEST/zmk-battery"
install -m 755 "$SCRIPT_DIR/zmk-battery-tray" "$DEST/zmk-battery-tray"
install -m 644 "$SCRIPT_DIR/zmk_battery_core.py" "$DEST/zmk_battery_core.py"
echo "Installed zmk-battery, zmk-battery-tray and core reader to $DEST"
