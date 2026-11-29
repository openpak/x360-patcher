#!/usr/bin/env python3
"""Check a fixed-base OpenPak DLL against the console's module address map.

`scan` reads only XEX headers (base, image size, module flags) from a local,
owner-dumped firmware tree and writes a pin file of ranges; no firmware bytes are
copied. `check` rejects a DLL XEX that leaves the resident system-DLL band or
overlaps any pinned firmware module or known resident plugin.
"""
import argparse
import json
import struct
import sys
from pathlib import Path

HEADER_IMAGE_BASE = 0x00010201
MODULE_TITLE = 0x1
MODULE_DLL = 0x8
# Titles load at 0x82000000 (games) and 0x92000000+ (dash, Zune, AvatarEditor);
# title-scoped DLLs (flags 9) at 0x98000000+. Only system DLLs (flags 8/0xA) and
# resident plugins (DashLaunch 0x91F00000 on hardware) use this band, so a module
# here is not replaced by a later title's image.
RESIDENT_BAND = (0x90000000, 0x92000000)
DEFAULT_PINS = Path(__file__).resolve().parent / "pins" / "x360-17559-modules.json"


def read_header(data):
    if len(data) < 0x18 or data[:4] != b"XEX2":
        raise ValueError("not an XEX2 image")
    flags, _, _, security, count = struct.unpack_from(">5I", data, 4)
    if 0x18 + 8 * count > len(data) or security + 0x114 > len(data):
        raise ValueError("truncated XEX header")
    options = dict(struct.unpack_from(">II", data, 0x18 + 8 * i) for i in range(count))
    size = struct.unpack_from(">I", data, security + 4)[0]
    base = options.get(HEADER_IMAGE_BASE, struct.unpack_from(">I", data, security + 0x110)[0])
    return {"base": base, "size": size, "flags": flags}


def read_xex(path):
    with open(path, "rb") as handle:
        return read_header(handle.read(0x10000))


def scan(root):
    modules = []
    for path in sorted(Path(root).rglob("*")):
        if path.is_file() and path.suffix.lower() == ".xex":
            try:
                module = read_xex(path)
            except ValueError:
                continue
            modules.append({"name": path.name, **{k: f"0x{v:08X}" for k, v in module.items()}})
    return modules


def problems(module, pins):
    base, end = module["base"], module["base"] + module["size"]
    found = []
    if not module["flags"] & MODULE_DLL or module["flags"] & MODULE_TITLE:
        found.append("not a system DLL (module flags 0x%X)" % module["flags"])
    if module["size"] == 0 or base % 0x10000:
        found.append("base 0x%08X not 64 KB aligned or empty image" % base)
    if base < RESIDENT_BAND[0] or end > RESIDENT_BAND[1]:
        found.append("0x%08X-0x%08X outside resident band 0x%08X-0x%08X" % (base, end, *RESIDENT_BAND))
    for other in pins["firmware"] + pins["plugins"]:
        lo = int(other["base"], 16)
        hi = lo + int(other["size"], 16)
        if base < hi and lo < end:
            found.append("overlaps %s 0x%08X-0x%08X" % (other["name"], lo, hi))
    return found


def main(argv=None):
    parser = argparse.ArgumentParser()
    sub = parser.add_subparsers(dest="command", required=True)
    scan_parser = sub.add_parser("scan")
    scan_parser.add_argument("root")
    check_parser = sub.add_parser("check")
    check_parser.add_argument("xex")
    check_parser.add_argument("--pins", default=DEFAULT_PINS)
    check_parser.add_argument("--expect-base", type=lambda text: int(text, 0))
    args = parser.parse_args(argv)
    if args.command == "scan":
        json.dump(scan(args.root), sys.stdout, indent=1)
        print()
        return 0
    module = read_xex(args.xex)
    found = problems(module, json.loads(Path(args.pins).read_text()))
    if args.expect_base is not None and module["base"] != args.expect_base:
        found.append("base 0x%08X != expected 0x%08X" % (module["base"], args.expect_base))
    for line in found:
        print(f"{args.xex}: {line}", file=sys.stderr)
    if not found:
        print("%s: 0x%08X-0x%08X clear of pinned modules" % (args.xex, module["base"], module["base"] + module["size"]))
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
