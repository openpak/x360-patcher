from pathlib import Path
import os
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]


class TransitionTests(unittest.TestCase):
    def test_launcher_failure_gates(self):
        build = ROOT / "build"
        temporary = build / "tmp"
        temporary.mkdir(parents=True, exist_ok=True)
        binary = build / "test-transition"
        subprocess.run([
            "cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror",
            "-Wno-unused-parameter", "-I" + str(ROOT / "../../tools/x360-sdk/include"),
            str(ROOT / "tests/transition_test.c"), "-o", str(binary)],
            check=True, env=dict(os.environ, TMPDIR=str(temporary)))
        subprocess.run([str(binary)], check=True)
