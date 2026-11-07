"""Execute the plugin against host kernel mocks, including failure paths."""
from pathlib import Path
import os
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]


class PluginTests(unittest.TestCase):
    def test_kernel_contract(self):
        build = ROOT / "build"
        build.mkdir(exist_ok=True)
        temporary = build / "tmp"
        temporary.mkdir(exist_ok=True)
        env = dict(os.environ, TMPDIR=str(temporary))
        binary = build / "test-plugin"
        subprocess.run(["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror",
                        "-Wno-unused-parameter", "-I" + str(ROOT / "../../tools/x360-sdk/include"),
                        str(ROOT / "tests/kernel_mock.c"), "-o", str(binary)], check=True, env=env)
        subprocess.run([str(binary)], check=True)
