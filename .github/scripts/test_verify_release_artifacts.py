# SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
# SPDX-License-Identifier: MIT

"""CLI regression fixtures for the local release artifact gate."""

import copy
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


HERE = Path(__file__).resolve().parent
SCRIPT = HERE / "verify_release_artifacts.py"
VERSION = "1.27.102"
COMMIT = "76543210fedcba9876543210fedcba9876543210"
WINDOWS = "windows-2022-x64"
DEBIAN = "debian-x86_64"
MAC = "macos-arm64"
SHORT_SHAS = {WINDOWS: COMMIT[:8], DEBIAN: COMMIT[:9], MAC: COMMIT[:10]}
MSI = f"deskflow-{VERSION}-win-x64.msi"
ZIP = f"deskflow-{VERSION}-win-x64-portable.zip"
DEB = f"deskflow-{VERSION}-debian-trixie-x86_64.deb"
DMG = f"deskflow-{VERSION}-macos-arm64.dmg"
FIXTURES = {
    WINDOWS: {
        MSI: ("msi", bytes.fromhex("d0cf11e0a1b11ae1") + b"fixture MSI"),
        ZIP: ("portable-zip", b"PK\x03\x04fixture ZIP"),
    },
    DEBIAN: {DEB: ("deb", b"!<arch>\ndebian-binary fixture DEB")},
    MAC: {DMG: ("dmg", b"fixture DMG" + b"koly" + bytes(508))},
}


class ArtifactGateTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        setting = "DESKFLOW_ARTIFACT_TEST_TMP"
        configured = os.environ.get(setting)
        if not configured:
            raise ValueError(f"Set {setting} to an existing test directory registered under the temporary root")
        root = Path(configured)
        if not root.is_absolute() or not root.is_dir():
            raise ValueError(f"{setting} must be an absolute path to an existing test directory")
        cls.fixture_root = root.resolve(strict=True)

    def setUp(self):
        area = tempfile.TemporaryDirectory(prefix="fixtures-", dir=self.fixture_root)
        self.addCleanup(area.cleanup)
        self.root = Path(area.name)
        self.records = {}
        for group, files in FIXTURES.items():
            folder = self.root / group
            folder.mkdir()
            entries = []
            program = "deskflow-core.exe" if group == WINDOWS else "deskflow-core"
            for name, (kind, data) in files.items():
                (folder / name).write_bytes(data)
                entries.append({"name": name, "type": kind, "size": len(data),
                                "sha256": hashlib.sha256(data).hexdigest(), "core": {"exit_code": 0,
                                    "first_line": f"{program} v{VERSION} ({SHORT_SHAS[group]}), protocol v1.11"}})
            self.records[group] = {"group": group, "commit": COMMIT, "files": entries}
            self.save(group)

    def save(self, group):
        (self.root / group / "manifest.json").write_text(json.dumps(self.records[group]), encoding="utf-8")

    def run_gate(self, short_shas=None):
        shas = [f"{group}={sha}" for group, sha in SHORT_SHAS.items()] if short_shas is None else short_shas
        args = [sys.executable, "-I", "-X", "utf8", str(SCRIPT), str(self.root), "--version", VERSION,
                "--commit", COMMIT]
        for sha in shas:
            args.extend(("--short-sha", sha))
        return subprocess.run(args, capture_output=True, encoding="utf-8", timeout=15, check=False)

    def reject(self, message, short_shas=None):
        result = self.run_gate(short_shas)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertEqual(result.stdout, "")
        self.assertIn(message, result.stderr)

    def test_verified_four_files_and_full_commit(self):
        result = self.run_gate()
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(result.stdout)
        self.assertEqual(set(report), {"version", "commit", "count", "files"})
        self.assertEqual((report["version"], report["commit"], report["count"]), (VERSION, COMMIT, 4))
        self.assertCountEqual([(entry["group"], entry["name"]) for entry in report["files"]],
                              [(group, name) for group, files in FIXTURES.items() for name in files])
        for entry in report["files"]:
            self.assertEqual(set(entry), {"group", "name", "type", "size", "sha256"})
            name = entry["name"]
            kind, data = FIXTURES[entry["group"]][name]
            self.assertEqual((entry["type"], entry["size"], entry["sha256"]),
                             (kind, len(data), hashlib.sha256(data).hexdigest()))
        sys.stdout.write(f"Verified CLI report: {result.stdout}")

    def test_missing_file(self):
        (self.root / WINDOWS / MSI).unlink()
        self.reject(MSI)

    def test_missing_record(self):
        self.records[WINDOWS]["files"].pop()
        self.save(WINDOWS)
        self.reject("wrong number of files")

    def test_duplicate_artifact_type(self):
        self.records[WINDOWS]["files"][1] = copy.deepcopy(self.records[WINDOWS]["files"][0])
        self.save(WINDOWS)
        self.reject("duplicate artifact type")

    def test_unlisted_duplicate_file(self):
        (self.root / WINDOWS / f"extra-{MSI}").write_bytes(b"extra payload")
        self.reject("unexpected files in download")

    def test_core_name_must_match_platform_for_each_artifact(self):
        for group, manifest in self.records.items():
            for entry in manifest["files"]:
                with self.subTest(group=group, name=entry["name"]):
                    core = entry["core"]
                    original = core["first_line"]
                    actual, suffix = original.split(" ", 1)
                    wrong = "deskflow-core" if group == WINDOWS else "deskflow-core.exe"
                    self.assertNotEqual(actual, wrong)
                    core["first_line"] = f"{wrong} {suffix}"
                    self.save(group)
                    self.reject(f'{entry["name"]}: core first line does not match')
                    core["first_line"] = original
                    self.save(group)

    def test_wrong_core_version(self):
        self.records[WINDOWS]["files"][0]["core"]["first_line"] = f"deskflow-core.exe v1.27.101 ({SHORT_SHAS[WINDOWS]}), protocol v1.11"
        self.save(WINDOWS)
        self.reject("first line does not match")

    def test_wrong_core_commit_with_correct_prefix(self):
        self.records[DEBIAN]["files"][0]["core"]["first_line"] = f"deskflow-core v{VERSION} ({SHORT_SHAS[WINDOWS]}), protocol v1.11"
        self.save(DEBIAN)
        self.reject("first line does not match")

    def test_mixed_full_commit_matching_same_short_sha(self):
        self.records[MAC]["commit"] = COMMIT[:-1] + "1"
        self.save(MAC)
        self.reject("manifest commit does not match")

    def test_nonzero_actual_record(self):
        self.records[DEBIAN]["files"][0]["core"]["exit_code"] = 7
        self.save(DEBIAN)
        self.reject("core did not exit 0")

    def test_false_is_not_exit_code_zero(self):
        self.records[DEBIAN]["files"][0]["core"]["exit_code"] = False
        self.save(DEBIAN)
        self.reject("core did not exit 0")

    def test_missing_core_output(self):
        del self.records[DEBIAN]["files"][0]["core"]["first_line"]
        self.save(DEBIAN)
        self.reject("unexpected fields")

    def test_download_hash_drift_with_same_size_and_magic(self):
        path = self.root / WINDOWS / ZIP
        data = path.read_bytes()
        path.write_bytes(data[:-1] + b"z")
        self.reject("downloaded SHA-256 differs")

    def test_wrong_size_field(self):
        self.records[WINDOWS]["files"][0]["size"] += 1
        self.save(WINDOWS)
        self.reject("downloaded size differs")

    def test_empty_file_and_zero_size_field(self):
        path = self.root / DEBIAN / DEB
        path.write_bytes(b"")
        self.records[DEBIAN]["files"][0].update(size=0, sha256=hashlib.sha256(b"").hexdigest())
        self.save(DEBIAN)
        self.reject("invalid artifact size")

    def test_extension_not_enough_even_when_hash_matches(self):
        data = b"not a ZIP header"
        (self.root / WINDOWS / ZIP).write_bytes(data)
        self.records[WINDOWS]["files"][1].update(size=len(data), sha256=hashlib.sha256(data).hexdigest())
        self.save(WINDOWS)
        self.reject("invalid portable-zip header")

    def test_duplicate_json_key(self):
        manifest = self.root / MAC / "manifest.json"
        data = manifest.read_text(encoding="utf-8")
        manifest.write_text(data[:-1] + f', "group": "{MAC}"}}', encoding="utf-8")
        self.reject("duplicate JSON key")

    def test_manifest_group_mismatch(self):
        self.records[DEBIAN]["group"] = MAC
        self.save(DEBIAN)
        self.reject("different group")

    def test_conflicting_platform_inputs(self):
        self.reject("duplicate short SHA group", [f"{WINDOWS}={COMMIT[:8]}", f"{WINDOWS}={COMMIT[:9]}"])

    def test_manifest_field_injection(self):
        self.records[WINDOWS]["files"][0]["approved"] = True
        self.save(WINDOWS)
        self.reject("unexpected fields")

    def test_wrong_platform_short_sha(self):
        self.reject("invalid short SHA", [f"{WINDOWS}=abcdefab"])


if __name__ == "__main__":
    unittest.main(verbosity=2)
