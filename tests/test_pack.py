"""Exercise the host-side bundle packager without a console."""
from pathlib import Path
import json
import shutil
import sys
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import pack


class PackTests(unittest.TestCase):
    def setUp(self):
        self.base = ROOT / "build" / "tmp" / "pack-tests"
        shutil.rmtree(self.base, ignore_errors=True)
        self.base.mkdir(parents=True)
        self.source = self.base / "source"
        (self.source / "BadUpdatePayload").mkdir(parents=True)
        (self.source / "BadUpdatePayload" / "default.xex").write_bytes(b"payload")
        self.launch = self.source / "launch.ini"
        self.launch.write_text(
            "[Plugins]\nplugin1 = \nplugin2 = Hdd:\\other.xex\n\n[Settings]\nDefault = \n",
            encoding="utf-8",
        )
        self.module = self.base / "openpak.xex"
        self.module.write_bytes(b"module")
        self.setup = self.base / "openpak-setup.xex"
        self.setup.write_bytes(b"setup")
        self.autoexit = self.base / "xeunshackle-autoexit.xex"
        self.autoexit.write_bytes(b"autoexit-payload")
        self.out = self.base / "out"
        self.layout = {
            "name": "test",
            "files": [
                {
                    "source": "BadUpdatePayload/default.xex",
                    "dest": "BadUpdatePayload/default.xex",
                }
            ],
        }

    def tearDown(self):
        shutil.rmtree(self.base, ignore_errors=True)

    def build(self, medium="hdd", force=False, dry_run=False, setup_xex=None, xeunshackle_autoexit=None):
        pins = pack.generate_pins(self.source, self.layout)
        return pack.build_bundle(
            self.source, pins, self.module, self.launch, self.out, medium,
            setup_xex_path=setup_xex,
            xeunshackle_autoexit_path=xeunshackle_autoexit,
            force=force,
            dry_run=dry_run,
        )

    def test_build_and_verify_hdd(self):
        bundle = self.build()
        self.assertEqual(
            bundle["plugin"],
            {"slot": "plugin1", "path": "Hdd:\\OpenPak\\openpak.xex"},
        )
        self.assertEqual(
            (self.out / "BadUpdatePayload" / "default.xex").read_bytes(), b"payload"
        )
        self.assertEqual(
            (self.out / "OpenPak" / "openpak.xex").read_bytes(), b"module"
        )
        text = (self.out / "launch.ini").read_text(encoding="utf-8")
        self.assertIn("plugin1 = Hdd:\\OpenPak\\openpak.xex\n", text)
        self.assertIn("plugin2 = Hdd:\\other.xex\n", text)
        self.assertIn("[Settings]\nDefault = \n", text)
        pack.verify_bundle(self.out, pack.generate_pins(self.source, self.layout), "hdd")

    def test_usb_path(self):
        bundle = self.build("usb")
        self.assertEqual(bundle["plugin"]["path"], "Usb:\\OpenPak\\openpak.xex")
        self.assertIn(
            "plugin1 = Usb:\\OpenPak\\openpak.xex\n",
            (self.out / "launch.ini").read_text(encoding="utf-8"),
        )

    def test_pin_mismatch_is_rejected(self):
        pins = pack.generate_pins(self.source, self.layout)
        (self.source / "BadUpdatePayload" / "default.xex").write_bytes(b"changed")
        with self.assertRaisesRegex(pack.PackError, "pin mismatch"):
            pack.build_bundle(
                self.source, pins, self.module, self.launch, self.out, "hdd"
            )

    def test_no_free_plugin_slot(self):
        self.launch.write_text(
            "[Plugins]\n"
            "plugin1 = a\nplugin2 = b\nplugin3 = c\nplugin4 = d\nplugin5 = e\n",
            encoding="utf-8",
        )
        with self.assertRaisesRegex(pack.PackError, "no free"):
            pack.build_bundle(
                self.source, None, self.module, self.launch, self.out, "hdd"
            )

    def test_existing_entry_is_idempotent(self):
        self.launch.write_text(
            "[Plugins]\nplugin3 = Hdd:\\OpenPak\\openpak.xex\nplugin1 = \n",
            encoding="utf-8",
        )
        bundle = self.build()
        self.assertEqual(bundle["plugin"]["slot"], "plugin3")
        self.assertEqual(
            (self.out / "launch.ini").read_text(encoding="utf-8"),
            self.launch.read_text(encoding="utf-8"),
        )

    def test_credentials_are_rejected(self):
        layout = {
            "files": [
                {
                    "source": "OpenPak/credentials/device.json",
                    "dest": "OpenPak/credentials/device.json",
                }
            ]
        }
        with self.assertRaisesRegex(pack.PackError, "credential"):
            pack.generate_pins(self.source, layout)

    def test_path_traversal_is_rejected(self):
        for source, dest in (("../outside", "x"), ("x", "../outside")):
            layout = {"files": [{"source": source, "dest": dest}]}
            with self.assertRaises(pack.PackError):
                pack.generate_pins(self.source, layout)

    def test_module_and_launch_are_reserved(self):
        for dest in ("launch.ini", "OpenPak/openpak.xex"):
            layout = {"files": [{"source": "launch.ini", "dest": dest}]}
            with self.assertRaisesRegex(pack.PackError, "must not contain"):
                pack.generate_pins(self.source, layout)

    def test_verify_detects_tampering(self):
        self.build()
        (self.out / "BadUpdatePayload" / "default.xex").write_bytes(b"tampered")
        with self.assertRaisesRegex(pack.PackError, "bundle mismatch"):
            pack.verify_bundle(self.out)

    def test_verify_checks_plugin_slot(self):
        self.build()
        launch = self.out / "launch.ini"
        launch.write_text(
            launch.read_text(encoding="utf-8").replace(
                "Hdd:\\OpenPak\\openpak.xex", ""
            ),
            encoding="utf-8",
        )
        manifest = json.loads((self.out / "openpak-bundle.json").read_text(encoding="utf-8"))
        data = launch.read_bytes()
        for item in manifest["files"]:
            if item["dest"] == "launch.ini":
                item["sha256"] = pack.sha256_bytes(data)
                item["bytes"] = len(data)
        (self.out / "openpak-bundle.json").write_text(
            json.dumps(manifest, indent=2, sort_keys=True) + "\n", encoding="utf-8"
        )
        with self.assertRaisesRegex(pack.PackError, "does not hold"):
            pack.verify_bundle(self.out)

    def test_crlf_is_preserved(self):
        self.launch.write_bytes(
            b"[Plugins]\r\nplugin1 = \r\nplugin2 = Hdd:\\other.xex\r\n\r\n"
            b"[Settings]\r\nDefault = \r\n"
        )
        self.build()
        data = (self.out / "launch.ini").read_bytes()
        self.assertIn(b"plugin1 = Hdd:\\OpenPak\\openpak.xex\r\n", data)
        self.assertIn(b"plugin2 = Hdd:\\other.xex\r\n", data)

    def test_nonempty_output_requires_force(self):
        self.out.mkdir()
        (self.out / "stale").write_text("stale", encoding="utf-8")
        with self.assertRaisesRegex(pack.PackError, "not empty"):
            self.build()
        self.build(force=True)
        self.assertTrue((self.out / "OpenPak" / "openpak.xex").is_file())

    def test_dry_run_writes_nothing(self):
        bundle = self.build(dry_run=True)
        self.assertEqual(bundle["medium"], "hdd")
        self.assertFalse(self.out.exists())

    def test_plan_shows_single_slot_diff(self):
        pins = pack.generate_pins(self.source, self.layout)
        plan = pack.plan_bundle(self.source, pins, self.module, self.launch, "hdd")
        self.assertEqual(
            plan["bundle"]["plugin"],
            {"slot": "plugin1", "path": "Hdd:\\OpenPak\\openpak.xex"},
        )
        self.assertIn("-plugin1 = \n", plan["diff"])
        self.assertIn("+plugin1 = Hdd:\\OpenPak\\openpak.xex\n", plan["diff"])
        self.assertIn("BadUpdatePayload/default.xex", plan["files"])
        self.assertFalse(self.out.exists())
        text = pack.format_plan(plan)
        self.assertIn("plugin1 = Hdd:\\OpenPak\\openpak.xex", text)
        self.assertIn("launch.ini diff:", text)
        self.assertNotIn("BadUpdatePayload/default.xex", text)
        self.assertIn(
            "BadUpdatePayload/default.xex", pack.format_plan(plan, verbose=True)
        )

    def test_plan_without_pins_lists_two_files(self):
        plan = pack.plan_bundle(None, None, self.module, self.launch, "usb")
        self.assertEqual(plan["files"], ["OpenPak/openpak.xex", "launch.ini"])
        self.assertIn("+plugin1 = Usb:\\OpenPak\\openpak.xex\n", plan["diff"])
        self.assertFalse(self.out.exists())

    def test_setup_is_bundled_on_hdd(self):
        bundle = self.build(setup_xex=self.setup)
        self.assertIn("setup", bundle)
        self.assertEqual(
            bundle["setup"]["xex"]["dest"],
            "Applications/OpenPakSetup/default.xex",
        )
        self.assertEqual(
            (self.out / "Applications" / "OpenPakSetup" / "default.xex").read_bytes(),
            b"setup",
        )
        ini = (self.out / "OpenPak" / "setup.ini").read_text(encoding="utf-8")
        self.assertIn("action=status\n", ini)
        self.assertIn("consent=0\n", ini)
        self.assertNotIn("action=install", ini)
        manifest = json.loads((self.out / "openpak-bundle.json").read_text(encoding="utf-8"))
        self.assertEqual(manifest["setup"]["ini"]["dest"], "OpenPak/setup.ini")
        pack.verify_bundle(self.out, pack.generate_pins(self.source, self.layout), "hdd")

    def test_setup_xex_is_rejected_on_usb(self):
        with self.assertRaisesRegex(pack.PackError, "HDD-only"):
            self.build("usb", setup_xex=self.setup)

    def test_setup_xex_must_be_regular(self):
        with self.assertRaisesRegex(pack.PackError, "regular file"):
            self.build(setup_xex=self.base)

    def test_setup_paths_are_reserved(self):
        for dest in ("Applications/OpenPakSetup/default.xex", "OpenPak/setup.ini"):
            layout = {"files": [{"source": "BadUpdatePayload/default.xex", "dest": dest}]}
            with self.assertRaisesRegex(pack.PackError, "must not contain"):
                pack.generate_pins(self.source, layout)

    def test_plan_lists_setup(self):
        plan = pack.plan_bundle(
            self.source,
            pack.generate_pins(self.source, self.layout),
            self.module,
            self.launch,
            "hdd",
            self.setup,
        )
        self.assertIn("Applications/OpenPakSetup/default.xex", plan["files"])
        self.assertIn("OpenPak/setup.ini", plan["files"])
        text = pack.format_plan(plan)
        self.assertIn("setup: Applications/OpenPakSetup/default.xex, OpenPak/setup.ini", text)
        self.assertIn("Applications/OpenPakSetup/default.xex", text)
        self.assertIn("OpenPak/setup.ini", text)

    def test_doctor_inspects_setup_state(self):
        self.build(setup_xex=self.setup)
        (self.out / "launch.ini.openpak-original").write_bytes(b"original")
        (self.out / "OpenPak" / "setup.ini").write_text(
            "action=install\nconsent=1\nenrollment=linked\nlast_result=first-run\n",
            encoding="utf-8",
        )
        report = pack.doctor_bundle(self.out)
        self.assertEqual(report["module"], "ok")
        self.assertTrue(report["backup"])
        self.assertEqual(report["setup"]["xex"], "ok")
        self.assertEqual(report["setup"]["ini"]["action"], "install")
        self.assertEqual(report["setup"]["ini"]["consent"], "1")
        self.assertTrue(report["setup"]["ini"]["modified"])
        self.assertIn("local state", "\n".join(report["warnings"]))
        text = pack.format_doctor(report)
        self.assertIn("action=install", text)
        self.assertIn("backup: present", text)

    def test_doctor_warns_without_backup(self):
        self.build()
        report = pack.doctor_bundle(self.out)
        self.assertFalse(report["backup"])
        self.assertIn("launch.ini.openpak-original is missing", report["warnings"])

    def test_doctor_rejects_plugin_drift(self):
        self.build()
        launch = self.out / "launch.ini"
        launch.write_text(
            launch.read_text(encoding="utf-8").replace(
                "Hdd:\\OpenPak\\openpak.xex", "Hdd:\\Other\\openpak.xex"
            ),
            encoding="utf-8",
        )
        with self.assertRaisesRegex(pack.PackError, "plugin path"):
            pack.doctor_bundle(self.out)

    def test_bundle_manifest_is_reproducible(self):
        self.build()
        first = (self.out / "openpak-bundle.json").read_text(encoding="utf-8")
        shutil.rmtree(self.out)
        self.build()
        second = (self.out / "openpak-bundle.json").read_text(encoding="utf-8")
        self.assertEqual(first, second)

    def test_xeunshackle_autoexit_installs_with_backup(self):
        for medium in ("hdd", "usb"):
            shutil.rmtree(self.out, ignore_errors=True)
            pins = pack.generate_pins(self.source, self.layout)
            bundle = self.build(medium=medium, xeunshackle_autoexit=self.autoexit)
            self.assertIn("xeunshackle", bundle)
            self.assertEqual(
                (self.out / "BadUpdatePayload" / "default.xex").read_bytes(),
                b"autoexit-payload",
            )
            self.assertEqual(
                (self.out / "BadUpdatePayload" / "default.xex.openpak-original").read_bytes(),
                b"payload",
            )
            pack.verify_bundle(self.out, pins, medium)
            report = pack.doctor_bundle(self.out, pins, medium)
            self.assertEqual(report["xeunshackle"], {"mode": "auto-exit", "backup": "ok"})
            self.assertIn("xeunshackle: auto-exit (backup: ok)", pack.format_doctor(report))

    def test_xeunshackle_autoexit_requires_pinned_default_xex(self):
        with self.assertRaisesRegex(pack.PackError, "requires pinned BadUpdatePayload/default.xex"):
            pack.build_bundle(
                None,
                None,
                self.module,
                self.launch,
                self.out,
                "hdd",
                xeunshackle_autoexit_path=self.autoexit,
            )

    def test_xeunshackle_autoexit_plan_lists_replacement_and_backup(self):
        pins = pack.generate_pins(self.source, self.layout)
        plan = pack.plan_bundle(
            self.source,
            pins,
            self.module,
            self.launch,
            "hdd",
            xeunshackle_autoexit_path=self.autoexit,
        )
        text = pack.format_plan(plan)
        self.assertIn("xeunshackle: BadUpdatePayload/default.xex", text)
        self.assertIn("BadUpdatePayload/default.xex.openpak-original", text)
        self.assertIn("xeunshackle auto-exit + backup", text)

    def test_xeunshackle_autoexit_verify_and_doctor_detect_tampering(self):
        pins = pack.generate_pins(self.source, self.layout)
        self.build(xeunshackle_autoexit=self.autoexit)
        (self.out / "BadUpdatePayload" / "default.xex.openpak-original").write_bytes(b"corrupt")
        with self.assertRaisesRegex(pack.PackError, "bundle mismatch"):
            pack.verify_bundle(self.out, pins, "hdd")
        report = pack.doctor_bundle(self.out, pins, "hdd")
        self.assertEqual(report["xeunshackle"]["backup"], "drifted")
        self.assertIn("does not match the bundle manifest", "\n".join(report["warnings"]))

    def test_xeunshackle_backup_and_staged_paths_are_reserved(self):
        for dest in (
            "BadUpdatePayload/default.xex.openpak-original",
            "OpenPak/xeunshackle-autoexit.xex",
        ):
            layout = {"files": [{"source": "BadUpdatePayload/default.xex", "dest": dest}]}
            with self.assertRaisesRegex(pack.PackError, "must not contain"):
                pack.generate_pins(self.source, layout)


if __name__ == "__main__":
    unittest.main()
