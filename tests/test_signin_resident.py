from pathlib import Path
import os
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]


class SigninResidentTests(unittest.TestCase):
    def test_loader_failure_gates(self):
        temporary = ROOT / "build/tmp"
        temporary.mkdir(parents=True, exist_ok=True)
        binary = ROOT / "build/test-signin-resident-loader"
        subprocess.run(["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror",
                        "-Wno-unused-parameter", "-fno-pie", "-no-pie",
                        "-I" + str(ROOT / "../../tools/x360-sdk/include"),
                        str(ROOT / "tests/signin_resident_loader_test.c"), "-o", str(binary)],
                       check=True, env=dict(os.environ, TMPDIR=str(temporary)))
        subprocess.run([str(binary)], check=True)
