import os
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"


class SetupCoreTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        BUILD.mkdir(exist_ok=True)
        cc = os.environ.get("CC", "cc")
        common = [
            cc,
            "-std=gnu17",
            "-O2",
            "-g",
            "-Wall",
            "-Wextra",
            "-Werror",
            "-I",
            str(ROOT / "src"),
        ]
        cls.core = BUILD / "test-setup"
        subprocess.run(
            common
            + [
                str(ROOT / "src" / "setup_core.c"),
                str(ROOT / "tests" / "setup_test.c"),
                "-o",
                str(cls.core),
            ],
            check=True,
        )
        cls.run_binary = BUILD / "test-setup-run"
        subprocess.run(
            common
            + [
                str(ROOT / "src" / "setup_core.c"),
                str(ROOT / "src" / "setup_run.c"),
                str(ROOT / "tests" / "setup_run_test.c"),
                "-o",
                str(cls.run_binary),
            ],
            check=True,
        )

    def test_setup_core(self):
        result = subprocess.run([str(self.core)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_setup_run(self):
        result = subprocess.run([str(self.run_binary)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
