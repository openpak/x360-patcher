from pathlib import Path
import json
import re
import struct
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import x360_layout  # noqa: E402

PINS = json.loads(x360_layout.DEFAULT_PINS.read_text())
BASE = int(re.search(r"^DLL_BASE := (0x[0-9A-Fa-f]+)$", (ROOT / "Makefile").read_text(), re.M)[1], 16)


def header(base, size, flags=0xA):
    data = bytearray(0x400)
    struct.pack_into(">4s5I", data, 0, b"XEX2", flags, 0x400, 0, 0x100, 1)
    struct.pack_into(">II", data, 0x18, x360_layout.HEADER_IMAGE_BASE, base)
    struct.pack_into(">I", data, 0x104, size)
    return x360_layout.read_header(bytes(data))


class LayoutTests(unittest.TestCase):
    def test_pins_cover_dashboard_and_resident_plugins(self):
        names = {m["name"] for m in PINS["firmware"] + PINS["plugins"]}
        self.assertTrue({"dash.xex", "Xbdm.xex", "DashLaunch (launch.xex)"} <= names)

    def test_previous_bases_rejected(self):
        dash = x360_layout.problems(header(0x92000000, 0x21000), PINS)
        self.assertTrue(any("dash.xex" in p for p in dash))
        self.assertTrue(any("outside resident band" in p for p in dash))
        xbdm = x360_layout.problems(header(0x91000000, 0x21000), PINS)
        self.assertTrue(any("Xbdm.xex" in p for p in xbdm))

    def test_selected_base_clear(self):
        self.assertEqual(x360_layout.problems(header(BASE, 0x21000), PINS), [])

    def test_overflow_into_dashlaunch_rejected(self):
        self.assertTrue(x360_layout.problems(header(BASE, 0x210000), PINS))

    def test_title_and_unaligned_rejected(self):
        self.assertTrue(x360_layout.problems(header(BASE, 0x21000, flags=1), PINS))
        self.assertTrue(x360_layout.problems(header(BASE + 0x1000, 0x21000), PINS))

    def test_truncated_header_rejected(self):
        with self.assertRaises(ValueError):
            x360_layout.read_header(b"XEX2" + bytes(8))

    def test_built_mailbox_follows_base(self):
        built = ROOT / "build" / "openpak-worker-smoke.map"
        if not built.exists():
            self.skipTest("cross build not run")
        address = re.search(r"^ \.worker_status\s+0x([0-9a-f]{8,16})", built.read_text(), re.M)
        self.assertEqual(int(address[1], 16), BASE + 0x20000)


if __name__ == "__main__":
    unittest.main()
