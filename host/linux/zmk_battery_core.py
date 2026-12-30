"""Read ZMK split battery levels exposed through Linux HID power_supply nodes.

The firmware module registers a second USB HID interface with standard HID
Battery System reports. Linux's hid-input driver creates one power_supply per
report ID, named ``hid-<serial>-battery-<report id>``:

  report ID 1 -> central (dongle / main side)
  report ID 2 -> peripheral slot 0
  report ID 3 -> peripheral slot 1

No Bluetooth connection or /dev/hidraw permission is needed; the kernel reads
the reports and exposes capacity in sysfs.
"""

from __future__ import annotations

from dataclasses import dataclass
from pathlib import Path
import os
import re

REPORT_IDS = (1, 2, 3)
SYSFS_DEFAULT = "/sys/class/power_supply"
MODEL_FILTER_DEFAULT = "ZMK"

_POWER_SUPPLY_RE = re.compile(r"^(hid-.+)-battery-([1-3])$")


@dataclass
class Part:
    report_id: int
    key: str
    label: str
    percent: int | None
    present: bool | None
    status: str

    @property
    def initial(self) -> str:
        return self.label[0].upper()


@dataclass
class Keyboard:
    device_id: str
    name: str
    parts: list[Part]

    def part(self, key: str) -> Part | None:
        for p in self.parts:
            if p.key == key:
                return p
        return None

    @property
    def min_percent(self) -> int | None:
        values = [p.percent for p in self.parts if p.percent is not None]
        return min(values) if values else None

    @property
    def compact(self) -> str:
        chunks = []
        for p in self.parts:
            value = "--" if p.percent is None else str(p.percent)
            chunks.append(f"{p.initial} {value}%")
        return "  ".join(chunks)

    @property
    def text(self) -> str:
        lines = [self.name]
        for p in self.parts:
            value = "unknown" if p.percent is None else f"{p.percent}%"
            lines.append(f"{p.label}: {value}")
        return "\n".join(lines)


def _read_text(path: Path) -> str | None:
    try:
        return path.read_text(encoding="utf-8", errors="replace").strip()
    except OSError:
        return None


def _read_int(path: Path) -> int | None:
    text = _read_text(path)
    if text is None:
        return None
    try:
        return int(text)
    except ValueError:
        return None


def _read_bool(path: Path) -> bool | None:
    text = _read_text(path)
    if text is None:
        return None
    return text.lower() in ("1", "yes", "true")


def _labels(swap: bool) -> dict[int, tuple[str, str]]:
    # report id -> (key, label)
    left, right = ("Right", "Left") if swap else ("Left", "Right")
    return {
        1: ("central", "Center"),
        2: ("peripheral0", left),
        3: ("peripheral1", right),
    }


def discover(
    sysfs_root: str | os.PathLike[str] | None = None,
    *,
    swap: bool | None = None,
    model_filter: str | None = None,
) -> list[Keyboard]:
    """Return keyboards exposing the ZMK battery HID reports."""
    if sysfs_root is None:
        sysfs_root = os.environ.get("ZMK_BATTERY_SYSFS", SYSFS_DEFAULT)
    if swap is None:
        swap = os.environ.get("ZMK_BATTERY_SWAP", "").lower() in ("1", "true", "yes")
    if model_filter is None:
        model_filter = os.environ.get("ZMK_BATTERY_MODEL_FILTER", MODEL_FILTER_DEFAULT)

    root = Path(sysfs_root)
    if not root.is_dir():
        return []

    labels = _labels(swap)
    groups: dict[str, dict[int, tuple[Path, str]]] = {}
    models: dict[str, str] = {}

    try:
        entries = sorted(root.iterdir(), key=lambda p: p.name)
    except OSError:
        return []

    for entry in entries:
        if not entry.is_dir():
            continue
        match = _POWER_SUPPLY_RE.match(entry.name)
        if not match:
            continue

        device_id, report_id_text = match.group(1), match.group(2)
        report_id = int(report_id_text)
        model = _read_text(entry / "model_name") or ""

        groups.setdefault(device_id, {})[report_id] = (entry, model)
        if model and device_id not in models:
            models[device_id] = model

    keyboards: list[Keyboard] = []
    for device_id, by_report in sorted(groups.items()):
        name = models.get(device_id, device_id)
        if model_filter and model_filter.lower() not in name.lower():
            continue

        parts: list[Part] = []
        for report_id in REPORT_IDS:
            found = by_report.get(report_id)
            if not found:
                continue
            path, _model = found
            key, label = labels[report_id]
            parts.append(
                Part(
                    report_id=report_id,
                    key=key,
                    label=label,
                    percent=_read_int(path / "capacity"),
                    present=_read_bool(path / "present"),
                    status=_read_text(path / "status") or "Unknown",
                )
            )

        if parts:
            keyboards.append(Keyboard(device_id=device_id, name=name, parts=parts))

    return keyboards


def format_text(keyboards: list[Keyboard]) -> str:
    if not keyboards:
        return "No ZMK battery device found."
    return "\n\n".join(kb.text for kb in keyboards)


def format_waybar(keyboard: Keyboard) -> dict[str, object]:
    min_percent = keyboard.min_percent
    if min_percent is None:
        css_class = "unknown"
    elif min_percent <= 20:
        css_class = "low"
    elif min_percent <= 50:
        css_class = "medium"
    else:
        css_class = "normal"

    return {
        "text": keyboard.compact,
        "tooltip": keyboard.text,
        "class": css_class,
        "percentage": min_percent if min_percent is not None else 0,
    }
