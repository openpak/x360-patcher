from pathlib import Path
import os
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]


class SigninThunkTests(unittest.TestCase):
    def test_rejects_unknown_and_invalid_thunks(self):
        temporary = ROOT / "build/tmp"
        temporary.mkdir(parents=True, exist_ok=True)
        binary = ROOT / "build/test-signin-thunk"
        subprocess.run(["cc", "-std=c17", "-Wall", "-Wextra", "-Werror",
                        str(ROOT / "tests/signin_thunk_test.c"), "-o", str(binary)],
                       check=True, env=dict(os.environ, TMPDIR=str(temporary)))
        subprocess.run([str(binary)], check=True)
