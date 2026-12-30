#!/usr/bin/env python3
"""Tests for the Linux host battery reader using a fake power_supply tree."""

from __future__ import annotations

import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

from zmk_battery_core import discover, format_waybar  # noqa: E402


def make_supply(root: Path, serial: str, report_id: int, capacity: int, model: str):
    directory = root / f"hid-{serial}-battery-{report_id}"
    directory.mkdir(parents=True, exist_ok=True)
    (directory / "capacity").write_text(f"{capacity}\n")
    (directory / "model_name").write_text(f"{model}\n")
    (directory / "present").write_text("1\n")
    (directory / "status").write_text("Discharging\n")
    (directory / "type").write_text("Battery\n")


class ZmkBatteryCoreTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name) / "power_supply"
        self.root.mkdir()
        self.model = "ZMK Project Asterisk Flat"
        make_supply(self.root, "C9EA9DE4ACB54D26", 1, 100, self.model)
        make_supply(self.root, "C9EA9DE4ACB54D26", 2, 87, self.model)
        make_supply(self.root, "C9EA9DE4ACB54D26", 3, 92, self.model)
        # Unrelated HID mouse battery must be ignored by the ZMK model filter.
        make_supply(self.root, "MOUSE123", 1, 55, "Logitech Wireless Mouse")

    def tearDown(self):
        self.tmp.cleanup()

    def test_discovers_three_parts_and_ignores_other_devices(self):
        keyboards = discover(self.root)
        self.assertEqual(len(keyboards), 1)
        kb = keyboards[0]
        self.assertEqual(kb.name, self.model)
        self.assertEqual([(p.report_id, p.label, p.percent) for p in kb.parts],
                         [(1, "Center", 100), (2, "Left", 87), (3, "Right", 92)])
        self.assertEqual(kb.min_percent, 87)
        self.assertEqual(kb.compact, "C 100%  L 87%  R 92%")

    def test_swap_peripheral_labels(self):
        kb = discover(self.root, swap=True)[0]
        self.assertEqual([(p.label, p.percent) for p in kb.parts],
                         [("Center", 100), ("Right", 87), ("Left", 92)])
        self.assertEqual(kb.compact, "C 100%  R 87%  L 92%")

    def test_missing_part_and_unknown_capacity(self):
        (self.root / "hid-C9EA9DE4ACB54D26-battery-2" / "capacity").unlink()
        kb = discover(self.root)[0]
        self.assertIsNone(kb.part("peripheral0").percent)
        self.assertEqual(kb.compact, "C 100%  L --%  R 92%")

    def test_waybar_payload(self):
        kb = discover(self.root)[0]
        payload = format_waybar(kb)
        self.assertEqual(payload["text"], "C 100%  L 87%  R 92%")
        self.assertEqual(payload["class"], "normal")
        self.assertIn("Left: 87%", payload["tooltip"])

    def test_cli_json_and_compact(self):
        env = dict(os.environ, ZMK_BATTERY_SYSFS=str(self.root))
        cli = str(HERE / "zmk-battery")
        out = subprocess.check_output([sys.executable, cli, "--json"], env=env, text=True)
        data = json.loads(out)
        self.assertTrue(data["ok"])
        self.assertEqual(data["keyboards"][0]["parts"][1]["percent"], 87)
        out = subprocess.check_output([sys.executable, cli, "--compact", "--swap"], env=env, text=True)
        self.assertEqual(out.strip(), "C 100%  R 87%  L 92%")


if __name__ == "__main__":
    unittest.main(verbosity=2)
