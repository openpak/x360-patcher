#!/usr/bin/env python3
"""Validate V19's bounded control logs; never certify cross-title residency."""

import argparse
from pathlib import Path
import re


def failures(loader, worker):
    fields = {}
    for line in loader.splitlines():
        match = re.fullmatch(r"\s*(.*?) ([0-9a-fA-F]{8})", line)
        if match:
            fields.setdefault(match[1], []).append(int(match[2], 16))
    expected = {
        "OpenPak long delay control started": [19],
        "OpenPak lookup": [0xC0000225],
        "OpenPak module": [0],
        "module file read access": [0],
        "case flags": [0, 0x10000002],
        "ExCreateThread": [0, 0], "ran": [1, 1], "wait": [0, 0],
        "DLL worker woke": [1], "DLL reopen status": [0],
        "DLL final write status": [0], "DLL final bytes": [28],
        "loader process type": [2], "DLL attach process type": [2],
        "DLL worker process type": [2], "DLL worker wait": [0],
        "DLL worker completed": [1], "DLL worker file status": [0],
        "DLL worker bytes written": [40], "DLL worker delay status": [0],
        "system thread load result": [0], "stuck workers": [0],
        "diagnostic finished; returning to dashboard": [0],
    }
    errors = [f"{name}: expected {value}, got {fields.get(name)}"
              for name, value in expected.items() if fields.get(name) != value]
    if "worker pending; cold restart the console" in fields:
        errors.append("launcher reported a pending worker")
    expected_worker = (b"OpenPak long delay control v19 started\r\n"
                       b"worker resumed after sleep\r\n")
    if worker != expected_worker:
        errors.append("worker log does not contain the complete V19 result")
    return errors


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("loader", type=Path)
    parser.add_argument("worker", type=Path)
    args = parser.parse_args()
    errors = failures(args.loader.read_text(), args.worker.read_bytes())
    if errors:
        for error in errors:
            print(f"FAIL: {error}")
        return 1
    print("PASS: bounded V19 worker completed. Cross-title residency remains unverified.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
