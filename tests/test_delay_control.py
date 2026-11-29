"""Reject incomplete or failed hardware runs even if the loader says no workers stuck."""
import importlib.util
from pathlib import Path
import unittest

spec = importlib.util.spec_from_file_location(
    "check_delay_control", Path(__file__).resolve().parents[1] / "tools/check_delay_control.py")
check = importlib.util.module_from_spec(spec)
spec.loader.exec_module(check)

LOADER = """OpenPak long delay control started 00000013
OpenPak lookup c0000225
OpenPak module 00000000
module file read access 00000000
case flags 00000000
  ExCreateThread 00000000
  ran 00000001
  wait 00000000
case flags 10000002
  ExCreateThread 00000000
  ran 00000001
  wait 00000000
DLL worker woke 00000001
DLL reopen status 00000000
DLL final write status 00000000
DLL final bytes 0000001c
loader process type 00000002
DLL attach process type 00000002
DLL worker process type 00000002
DLL worker wait 00000000
DLL worker completed 00000001
DLL worker file status 00000000
DLL worker bytes written 00000028
DLL worker delay status 00000000
system thread load result 00000000
stuck workers 00000000
diagnostic finished; returning to dashboard 00000000
"""
WORKER = b"OpenPak long delay control v19 started\r\nworker resumed after sleep\r\n"


class DelayControlTests(unittest.TestCase):
    def test_complete_control(self):
        self.assertEqual(check.failures(LOADER, WORKER), [])

    def test_missing_evidence(self):
        for line in LOADER.splitlines(keepends=True):
            with self.subTest(line=line):
                self.assertTrue(check.failures(LOADER.replace(line, "", 1), WORKER))

    def test_failures_despite_zero_stuck(self):
        for old, new in [
            ("DLL worker wait 00000000", "DLL worker wait 00000102"),
            ("DLL worker completed 00000001", "DLL worker completed 00000000"),
            ("DLL reopen status 00000000", "DLL reopen status c0000022"),
            ("DLL final write status 00000000", "DLL final write status c0000001"),
            ("DLL final bytes 0000001c", "DLL final bytes 00000001"),
            ("DLL worker woke 00000001", "DLL worker woke 00000000"),
            ("started 00000013", "started 00000012"),
        ]:
            with self.subTest(old=old):
                self.assertTrue(check.failures(LOADER.replace(old, new), WORKER))

    def test_truncated_or_stale_worker_log(self):
        for worker in [b"", WORKER[:40], WORKER.replace(b"v19", b"v18")]:
            self.assertTrue(check.failures(LOADER, worker))

    def test_concatenated_runs_are_ambiguous(self):
        self.assertTrue(check.failures(LOADER + LOADER, WORKER))
