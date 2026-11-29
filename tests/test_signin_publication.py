from pathlib import Path
import os
import subprocess
import unittest
ROOT = Path(__file__).resolve().parents[1]
class PublicationTests(unittest.TestCase):
    def test_partial_install_and_cache_failure_rollback(self):
        tmp = ROOT / "build/tmp"
        tmp.mkdir(parents=True, exist_ok=True)
        binary = ROOT / "build/test-signin-publication"
        subprocess.run(["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror",
                        str(ROOT / "tests/signin_publication_test.c"), "-o", str(binary)],
                       check=True, env=dict(os.environ, TMPDIR=str(tmp)))
        subprocess.run([str(binary)], check=True)
