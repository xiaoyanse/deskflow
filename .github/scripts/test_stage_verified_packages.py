# SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
# SPDX-License-Identifier: MIT

"""Artifact-root and workflow wiring tests; fixtures come from the unpacker tests."""

from pathlib import Path
import shutil
import stat
import subprocess
import sys
import unittest
from unittest.mock import patch
import zipfile


sys.path.insert(0, str(Path(__file__).resolve().parent))
import stage_verified_packages as stage_tool
import test_unpack_release_packages as unpack_tests
from test_unpack_release_packages import (
    COMMIT, CORE, DMG, DMG_DATA, DEB, DEB_DATA, LINUX, MAC, MAC_TREE, MSI, MSI_DATA, SHORT, VERSION, WIN, ZIP,
    dpkg_deb, ditto, hdiutil, msiexec, rules, spread)


class StageTests(unpack_tests.Fixture):
    def setUp(self):
        super().setUp()
        self.build = self.root / "build"
        self.build.mkdir()
        self.enterContext(patch.object(stage_tool.PROBE, "run_core", lambda *args: None))

    def core(self, program):
        banner = f"{program} v{VERSION} ({SHORT}), protocol v1.11\r\n".encode()
        return subprocess.CompletedProcess([], 0, banner, b"")

    def stage(self, group, runtime=None):
        return stage_tool.stage(self.build, self.work, group, VERSION, COMMIT, SHORT, runtime or [])

    def check_release_layout(self, group):
        """The release job checks this exact directory after download."""
        types = [item["type"] for item in rules.check_group(self.work / "packages", group, VERSION, COMMIT, SHORT)]
        self.assertEqual(sorted(path.name for path in (self.work / "packages").iterdir()),
                         sorted(["manifest.json"] + [f"deskflow-{VERSION}-{suffix}" for suffix in
                                  {"windows-2022-x64": ("win-x64.msi", "win-x64-portable.zip"),
                                   "debian-x86_64": ("debian-trixie-x86_64.deb",),
                                   "macos-arm64": ("macos-arm64.dmg",)}[group]]))
        return types

    def test_windows_normal_order_zip_then_msi(self):
        self.hosted("Windows", "AMD64")
        info = zipfile.ZipInfo(f"{Path(ZIP).stem}/deskflow-core.exe")
        info.create_system, info.external_attr = 3, (stat.S_IFREG | 0o644) << 16
        with zipfile.ZipFile(self.build / ZIP, "w") as archive:
            archive.writestr(info, CORE)
        (self.build / MSI).write_bytes(MSI_DATA)
        self.enterContext(patch.object(stage_tool.PROBE, "run_core", lambda core, env, host: self.core(core.name)))
        fake = self.tool(msiexec(self.work / "packages" / MSI,
                                 spread({"P/deskflow-core.exe": CORE, "P/Qt6Core.dll": b"dll"})))
        result = self.stage(WIN)
        self.assertEqual(sorted(result["files"]), [ZIP, MSI])
        self.assertEqual(self.check_release_layout(WIN), ["msi", "portable-zip"])
        self.assertEqual(sorted(path.name for path in (self.work / "evidence").iterdir()),
                         sorted([f"{MSI}.json", f"{MSI}.stdout", f"{ZIP}.json", f"{ZIP}.stdout"]))
        self.assertEqual(fake.verbs(), ["/a"])  # The ZIP expansion ran first, on an empty payload root.
        self.assertTrue((self.work / "payloads" / ZIP / "deskflow-core.exe").is_file())

    def test_deb_normal_order(self):
        self.hosted("Linux", "x86_64")
        (self.build / DEB).write_bytes(DEB_DATA)
        self.enterContext(patch.object(stage_tool.PROBE, "run_core", lambda core, env, host: self.core("deskflow-core")))
        fake = self.tool(dpkg_deb(unpack_tests.DebTests.CONTROL))
        self.stage(LINUX)
        self.assertEqual(self.check_release_layout(LINUX), ["deb"])
        self.assertEqual(fake.verbs(), ["-f", "-f", "-c", "-x"])

    def test_mac_normal_order(self):
        self.hosted("Darwin", "arm64")
        (self.build / DMG).write_bytes(DMG_DATA)
        self.enterContext(patch.object(stage_tool.PROBE, "run_core", lambda core, env, host: self.core("deskflow-core")))
        self.tool({"hdiutil": hdiutil(MAC_TREE), "ditto": ditto()})
        self.stage(MAC)
        self.assertEqual(self.check_release_layout(MAC), ["dmg"])

    def test_refuses_an_existing_work_directory(self):
        self.hosted("Linux", "x86_64")
        self.work.mkdir()
        with self.assertRaises(FileExistsError):
            self.stage(LINUX)

    def test_refuses_a_missing_package(self):
        self.hosted("Darwin", "arm64")
        with self.assertRaisesRegex(ValueError, "exactly one dmg package"):
            self.stage(MAC)
        self.assertTrue((self.work / "packages").is_dir())


class WorkflowWiringTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        text = (Path(__file__).resolve().parent.parent / "workflows" / "fork-ci.yml").read_text(encoding="utf-8")
        cls.build, _, cls.release = text.partition("\n  release:\n")

    def step(self, name):
        start = self.build.index(f"      - name: {name}\n")
        end = self.build.find("\n      - name: ", start + 1)
        return self.build[start:end if end > 0 else None]

    def test_exactly_one_upload_step_serves_all_three_matrix_targets(self):
        self.assertEqual(self.build.count("name: fork-verified-"), 1)
        upload = self.step("Upload verified packages")
        self.assertIn("uses: actions/upload-artifact@v7", upload)
        self.assertIn("name: fork-verified-${{ matrix.target.name }}", upload)
        for forbidden in ("runner.os", "matrix.target.name }}", "continue-on-error"):
            self.assertNotIn(forbidden, upload.replace("fork-verified-${{ matrix.target.name }}", ""))
        self.assertIn("if-no-files-found: error", upload)
        for name in ("windows-2022-x64", "debian-x86_64", "macos-arm64"):
            self.assertIn(f'- name: "{name}"\n', self.build)

    def test_verify_runs_only_after_every_earlier_step_succeeded(self):
        verify = self.step("Verify packages")
        self.assertIn("if: ${{ success() }}", verify)
        self.assertNotIn("continue-on-error", verify)
        for earlier in ("id: package-build", "id: checkout-clean", "id: package-unit-tests",
                        "uses: ./.github/actions/test-package"):
            self.assertLess(self.build.index(earlier), self.build.index("id: verified-packages"))
        self.assertLess(self.build.index("id: verified-packages"), self.build.index("- name: Upload verified packages"))
        self.assertNotIn("diagnose_windows_portable.py", self.build)  # No second ZIP check.
        for required in ("--group", "--version", "--commit", "--short-sha", "stage_verified_packages.py"):
            self.assertIn(required, verify)

    def test_release_job_is_untouched(self):
        self.assertIn("vars.FORK_CI_RELEASE_ALLOWED == 'true'", self.release)
        self.assertIn("needs.build-test.result == 'success'", self.release)
        self.assertIn("contents: write", self.release)
        self.assertNotIn("upload-artifact", self.release)
        self.assertEqual(self.release.count("actions/download-artifact@v8"), 3)
        for name in ("windows-2022-x64", "debian-x86_64", "macos-arm64"):
            self.assertIn(f"name: fork-verified-{name}\n", self.release)


if __name__ == "__main__":
    unittest.main()
