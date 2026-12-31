# SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
# SPDX-License-Identifier: MIT

"""Local CLI fixtures; the payloads contain no executable code."""

import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest


HERE = Path(__file__).resolve().parent
COLLECTOR = HERE / "collect_release_artifacts.py"
VERIFIER = HERE / "verify_release_artifacts.py"
VERSION = "1.27.102"
COMMIT = "76543210fedcba9876543210fedcba9876543210"
WIN, LINUX, MAC = "windows-2022-x64", "debian-x86_64", "macos-arm64"
SHORT = {WIN: COMMIT[:8], LINUX: COMMIT[:9], MAC: COMMIT[:10]}
MSI = f"deskflow-{VERSION}-win-x64.msi"
ZIP = f"deskflow-{VERSION}-win-x64-portable.zip"
DEB = f"deskflow-{VERSION}-debian-trixie-x86_64.deb"
DMG = f"deskflow-{VERSION}-macos-arm64.dmg"
FILES = {
    WIN: {MSI: bytes.fromhex("d0cf11e0a1b11ae1") + b"msi", ZIP: b"PK\x03\x04zip"},
    LINUX: {DEB: b"!<arch>\ndebian-binary fixture"},
    MAC: {DMG: b"fixture" + b"koly" + bytes(508)},
}
NON_EXECUTABLE = b"Fixture placeholder, never a program."
CORE = {WIN: "deskflow-core.exe", LINUX: "usr/bin/deskflow-core", MAC: "Deskflow.app/Contents/MacOS/deskflow-core"}


def run_python(script, args):
    return subprocess.run([sys.executable, "-I", "-B", "-X", "utf8", str(script), *args],
                          capture_output=True, encoding="utf-8", timeout=15, check=False)


class CollectorTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        configured = os.environ.get("DESKFLOW_ARTIFACT_TEST_TMP")
        if not configured:
            raise ValueError("Set DESKFLOW_ARTIFACT_TEST_TMP to a registered scratch directory")
        root = Path(configured)
        if not root.is_absolute() or not root.is_dir():
            raise ValueError("DESKFLOW_ARTIFACT_TEST_TMP must point to an existing absolute directory")
        cls.scratch = root.resolve(strict=True)

    def setUp(self):
        area = tempfile.TemporaryDirectory(prefix="collector-fixtures-", dir=self.scratch)
        self.addCleanup(area.cleanup)
        self.root = Path(area.name)
        self.downloads = self.root / "downloads"
        self.receipts = {}
        for group, files in FILES.items():
            packages, evidence, payloads = self.dirs(group)
            for path in (packages, evidence, payloads):
                path.mkdir(parents=True)
            for name, data in files.items():
                artifact = packages / name
                artifact.write_bytes(data)
                binary = payloads / name / CORE[group]
                binary.parent.mkdir(parents=True)
                binary.write_bytes(NON_EXECUTABLE)
                transcript = self.stdout_path(group, name)
                banner = f"{binary.name} v{VERSION} ({SHORT[group]}), protocol v1.11"
                transcript.write_bytes((banner + "\r\nsecond line\r\n").encode("utf-8"))
                self.receipts[group, name] = {"artifact": str(artifact), "commit": COMMIT, "size": len(data),
                    "sha256": hashlib.sha256(data).hexdigest(), "argv": [str(binary), "--version"],
                    "stdout": str(transcript), "exit_code": 0}
                self.save(group, name)

    def dirs(self, group):
        return self.downloads / group, self.root / "receipts" / group, self.root / "unpacked" / group

    def stdout_path(self, group, name):
        return self.dirs(group)[1] / f"{name}.stdout"

    def save(self, group, name):
        path = self.dirs(group)[1] / f"{name}.json"
        path.write_text(json.dumps(self.receipts[group, name]), encoding="utf-8")

    def collect(self, group, script=COLLECTOR):
        packages, evidence, payloads = self.dirs(group)
        args = ["--packages", str(packages), "--evidence", str(evidence), "--payloads", str(payloads), "--group", group,
                "--version", VERSION, "--commit", COMMIT, "--short-sha", SHORT[group]]
        return run_python(script, args)

    def reject(self, group, diagnostic):
        result = self.collect(group)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertEqual(result.stdout, "")
        self.assertIn(diagnostic, result.stderr)

    def test_three_runner_manifests_feed_aggregate_cli(self):
        for group in FILES:
            result = self.collect(group)
            self.assertEqual(result.returncode, 0, result.stderr)
            manifest = json.loads(result.stdout)
            self.assertEqual((manifest["group"], manifest["commit"]), (group, COMMIT))
            self.assertCountEqual([file["name"] for file in manifest["files"]], list(FILES[group]))
            for entry in manifest["files"]:
                rc = self.receipts[group, entry["name"]]
                self.assertEqual(entry["core"]["exit_code"], rc["exit_code"])
                self.assertEqual(entry["core"]["first_line"], Path(rc["stdout"]).read_text(encoding="utf-8").splitlines()[0])
            (self.dirs(group)[0] / "manifest.json").write_text(result.stdout, encoding="utf-8")
        args = [str(self.downloads), "--version", VERSION, "--commit", COMMIT]
        for group, sha in SHORT.items():
            args.extend(("--short-sha", f"{group}={sha}"))
        verified = run_python(VERIFIER, args)
        self.assertEqual(verified.returncode, 0, verified.stderr)
        report = json.loads(verified.stdout)
        self.assertEqual(report["count"], 4)
        self.assertCountEqual([(file["group"], file["name"]) for file in report["files"]],
                              [(group, name) for group, files in FILES.items() for name in files])
        sys.stdout.write("Aggregate fixture: exit=0 count=4 files=" + ",".join(file["name"] for file in report["files"]) + "\n")

    def test_transcript_with_wrong_platform_core_name_is_rejected(self):
        for group, files in FILES.items():
            for name in files:
                with self.subTest(group=group, name=name):
                    path = self.stdout_path(group, name)
                    original = path.read_bytes()
                    wrong = b"deskflow-core" if group == WIN else b"deskflow-core.exe"
                    path.write_bytes(wrong + b" " + original.split(b" ", 1)[1])
                    self.reject(group, f"{name}: core first line does not match")
                    path.write_bytes(original)

    def test_stdout_top_line_wrong_despite_valid_later_banner(self):
        transcript = self.stdout_path(WIN, MSI)
        transcript.write_bytes(b"unexpected text\n" + transcript.read_bytes())
        self.reject(WIN, "first line does not match")

    def test_stdout_without_complete_first_line(self):
        path = self.stdout_path(LINUX, DEB)
        path.write_bytes(path.read_bytes().partition(b"\r\n")[0])
        self.reject(LINUX, "missing a complete stdout first line")

    def test_nonzero_exit_even_if_stdout_matches(self):
        self.receipts[WIN, ZIP]["exit_code"] = 5
        self.save(WIN, ZIP)
        self.reject(WIN, "core did not exit 0")

    def test_missing_exit_is_not_synthesized(self):
        del self.receipts[WIN, MSI]["exit_code"]
        self.save(WIN, MSI)
        self.reject(WIN, "unexpected fields")

    def test_same_size_package_replaced_after_probe(self):
        (self.dirs(WIN)[0] / ZIP).write_bytes(FILES[WIN][ZIP][:-1] + b"x")
        self.reject(WIN, "SHA-256 differs")

    def test_two_package_names_with_same_kind(self):
        (self.dirs(WIN)[0] / "deskflow-1.27.103-win-x64.msi").write_bytes(FILES[WIN][MSI])
        self.reject(WIN, "duplicate artifact type")

    def test_artifact_receipt_cannot_refer_outside_package_dir(self):
        other = self.root / MSI
        other.write_bytes(FILES[WIN][MSI])
        self.receipts[WIN, MSI]["artifact"] = str(other)
        self.save(WIN, MSI)
        self.reject(WIN, "differs from the bound absolute path")

    def test_external_stdout_even_with_matching_banner(self):
        external = self.root / "external.stdout"
        external.write_bytes(self.stdout_path(MAC, DMG).read_bytes())
        self.receipts[MAC, DMG]["stdout"] = str(external)
        self.save(MAC, DMG)
        self.reject(MAC, "differs from the bound absolute path")

    def test_core_cannot_reuse_the_other_windows_package(self):
        self.receipts[WIN, MSI]["argv"][0] = self.receipts[WIN, ZIP]["argv"][0]
        self.save(WIN, MSI)
        self.reject(WIN, "differs from the bound absolute path")

    def test_relative_core_path_is_not_accepted(self):
        self.receipts[MAC, DMG]["argv"][0] = CORE[MAC]
        self.save(MAC, DMG)
        self.reject(MAC, "differs from the bound absolute path")

    def test_wrong_full_commit_even_if_short_banner_is_unchanged(self):
        self.receipts[MAC, DMG]["commit"] = COMMIT[:-1] + "1"
        self.save(MAC, DMG)
        self.reject(MAC, "does not match the full SHA")

    def test_absent_shared_rules_has_a_clear_failure(self):
        isolated = self.root / COLLECTOR.name
        shutil.copyfile(COLLECTOR, isolated)
        result = self.collect(MAC, script=isolated)
        self.assertEqual((result.returncode, result.stdout), (1, ""))
        self.assertIn("requires the adjacent verify_release_artifacts.py", result.stderr)


if __name__ == "__main__":
    unittest.main(verbosity=2)
