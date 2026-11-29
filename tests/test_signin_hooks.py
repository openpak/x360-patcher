from pathlib import Path
import os
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]


class SigninHooksTests(unittest.TestCase):
    def test_identity_binding_and_kernel_failure_handling(self):
        temporary = ROOT / "build/tmp"
        temporary.mkdir(parents=True, exist_ok=True)
        binary = ROOT / "build/test-signin-hooks"
        subprocess.run(["cc", "-std=c17", "-Wall", "-Wextra", "-Werror",
                        "-I" + str(ROOT / "../../tools/x360-sdk/include"),
                        str(ROOT / "tests/signin_hooks_test.c"),
                        str(ROOT / "src/signin_hooks.c"), "-o", str(binary)],
                       check=True, env=dict(os.environ, TMPDIR=str(temporary)))
        subprocess.run([str(binary)], check=True)
