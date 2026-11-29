from pathlib import Path
import os
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]


class EnrollTests(unittest.TestCase):
    def test_request_layout_and_failure_gates(self):
        build = ROOT / "build"
        temporary = build / "tmp"
        temporary.mkdir(parents=True, exist_ok=True)
        binary = build / "test-enroll"
        subprocess.run([
            "cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror", "-Wno-unused-parameter",
            "-I" + str(ROOT / "../../tools/x360-sdk/include"),
            str(ROOT / "tests/enroll_test.c"), "-o", str(binary)],
            check=True, env=dict(os.environ, TMPDIR=str(temporary)))
        out = subprocess.run([str(binary)], check=True, capture_output=True, text=True).stdout
        self.assertIn("unsupported kernel", out)
