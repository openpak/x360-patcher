from pathlib import Path
import os
import subprocess
import unittest
ROOT = Path(__file__).resolve().parents[1]
class DnsConfigTests(unittest.TestCase):
    def test_preserves_network_settings_and_rejects_invalid_config(self):
        tmp = ROOT / "build/tmp"
        tmp.mkdir(parents=True, exist_ok=True)
        binary = ROOT / "build/test-signin-dns-config"
        subprocess.run(["cc", "-std=gnu17", "-Wall", "-Wextra", "-Werror",
                        str(ROOT / "tests/signin_dns_config_test.c"), "-o", str(binary)],
                       check=True, env=dict(os.environ, TMPDIR=str(tmp)))
        subprocess.run([str(binary)], check=True)
