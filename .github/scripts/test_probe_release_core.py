# SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
# SPDX-License-Identifier: MIT

"""Receipt contract tests. No test launches a binary or child process."""

import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parent))
import probe_release_core as probe_tool


VERSION = "1.27.102"
COMMIT = "76543210fedcba9876543210fedcba9876543210"
SHORT = COMMIT[:9]
WIN, LINUX = "windows-2022-x64", "debian-x86_64"
PAYLOAD = b"!<arch>\ndebian-binary fake package"
DEB = f"deskflow-{VERSION}-debian-trixie-x86_64.deb"
BANNER = f"deskflow-core v{VERSION} ({SHORT}), protocol v1.11\r\n".encode()
RAW_STDOUT = BANNER + b"fixture second line\r\n"
WINDOWS_STDOUT = RAW_STDOUT.replace(b"deskflow-core ", b"deskflow-core.exe ", 1)


class ProbeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        value = os.environ.get("DESKFLOW_ARTIFACT_TEST_TMP")
        if not value or not Path(value).is_absolute() or not Path(value).is_dir():
            raise ValueError("Set DESKFLOW_ARTIFACT_TEST_TMP to an existing absolute registered test directory")
        cls.scratch = Path(value).resolve(strict=True)

    def setUp(self):
        area = tempfile.TemporaryDirectory(prefix="core-probe-fixtures-", dir=self.scratch)
        self.addCleanup(area.cleanup)
        self.root = Path(area.name)
        self.packages, self.evidence, self.payloads = (self.root / name for name in ("packages", "evidence", "payloads"))
        for path in (self.packages, self.evidence, self.payloads):
            path.mkdir()
        self.artifact, self.payload, self.core = self.make_item(LINUX, DEB, PAYLOAD)
        self.run = self.enterContext(patch.object(probe_tool.subprocess, "run", return_value=self.result()))
        self.host = self.enterContext(patch.object(probe_tool.platform, "system", return_value="Linux"))
        self.machine = self.enterContext(patch.object(probe_tool.platform, "machine", return_value="x86_64"))

    def make_item(self, group, name, content):
        artifact = self.packages / name
        artifact.write_bytes(content)
        payload = self.payloads / name
        core = payload / probe_tool.collector.CORE_PATHS[group]
        core.parent.mkdir(parents=True)
        core.write_bytes(b"fixture - not an executable")
        return artifact, payload, core

    def result(self, code=0, stdout=RAW_STDOUT, stderr=b""):
        return subprocess.CompletedProcess(args=[], returncode=code, stdout=stdout, stderr=stderr)

    def call(self, **overrides):
        args = {"packages": self.packages, "evidence": self.evidence, "payloads": self.payloads,
                "group": LINUX, "version": VERSION, "commit": COMMIT, "short_sha": SHORT, "runtime": []}
        probe_tool.probe(**(args | overrides))

    def failure(self, name=DEB):
        failure_file = self.evidence / f"{name}.failure.json"
        self.assertEqual(list(self.evidence.iterdir()), [failure_file])
        return json.loads(failure_file.read_text(encoding="utf-8"))

    def test_exact_probe_call_and_collector_accepts_original_transcript(self):
        lib = self.payload / "runtime"
        lib.mkdir()
        with patch.dict(os.environ, {"PATH": "/other/application", "QT_PLUGIN_PATH": "/other/qt",
                                     "LD_PRELOAD": "/other/preload", "LD_LIBRARY_PATH": "/other/libs"}):
            self.call(runtime=[f"deb:LD_LIBRARY_PATH={lib}"])
        self.run.assert_called_once_with([str(self.core), "--version"], cwd=self.core.parent,
            env={"QT_QPA_PLATFORM": "offscreen", "LC_ALL": "C", "LD_LIBRARY_PATH": str(lib)},
            stdin=subprocess.DEVNULL, capture_output=True, shell=False, check=False,
            timeout=5, creationflags=0)
        data = (self.evidence / f"{DEB}.stdout").read_bytes()
        self.assertEqual(data, RAW_STDOUT)
        self.assertCountEqual([path.name for path in self.evidence.iterdir()], [f"{DEB}.stdout", f"{DEB}.json"])
        manifest = probe_tool.collector.collect(self.packages, self.evidence, self.payloads, LINUX, VERSION, COMMIT, SHORT)
        self.assertEqual((manifest["group"], manifest["commit"]), (LINUX, COMMIT))
        self.assertEqual(manifest["files"], [{"name": DEB, "type": "deb", "size": len(PAYLOAD),
            "sha256": hashlib.sha256(PAYLOAD).hexdigest(), "core": {"exit_code": 0, "first_line": BANNER.decode().rstrip("\r\n")}}])
        sys.stdout.write(f"Collector accepted exact simulated probe receipt: {DEB}\n")

    def test_nonzero_exit_preserved_without_success_receipts(self):
        self.run.return_value = self.result(code=7, stderr=b"x" * 800)
        with self.assertRaisesRegex(probe_tool.ProbeFailure, "core did not exit 0"):
            self.call()
        diag = self.failure()
        self.assertEqual((diag["exit_code"], len(diag["stderr_prefix"])), (7, 512))

    def test_timeout_does_not_simulate_an_exit_code(self):
        self.run.side_effect = subprocess.TimeoutExpired([str(self.core), "--version"], 5, output=b"partial")
        with self.assertRaisesRegex(probe_tool.ProbeFailure, "timed out"):
            self.call()
        diag = self.failure()
        self.assertIsNone(diag["exit_code"])
        self.assertEqual(diag["stdout_prefix"], "partial")

    def test_wrong_version_despite_exit_zero(self):
        self.run.return_value = self.result(stdout=RAW_STDOUT.replace(b"1.27.102", b"1.27.101"))
        with self.assertRaisesRegex(probe_tool.ProbeFailure, "first line does not match"):
            self.call()
        self.assertEqual(self.failure()["exit_code"], 0)

    def test_wrong_short_sha_despite_exit_zero(self):
        self.run.return_value = self.result(stdout=RAW_STDOUT.replace(SHORT.encode(), COMMIT[:8].encode()))
        with self.assertRaisesRegex(probe_tool.ProbeFailure, "first line does not match"):
            self.call()
        self.failure()

    def test_same_size_replacement_during_probe(self):
        def replaced(*args, **kwargs):
            self.artifact.write_bytes(PAYLOAD[:-1] + b"X")
            return self.result()
        self.run.side_effect = replaced
        with self.assertRaisesRegex(ValueError, "SHA-256 differs"):
            self.call()
        self.assertEqual(self.failure()["exit_code"], 0)

    def test_wrong_format_refused_before_launch(self):
        self.artifact.write_bytes(b"wrong header")
        with self.assertRaisesRegex(ValueError, "invalid package format"):
            self.call()
        self.run.assert_not_called()
        self.assertIsNone(self.failure()["exit_code"])

    def test_wrong_host_refused_before_launch(self):
        with self.assertRaisesRegex(ValueError, "does not match the local"):
            self.call(group=WIN)
        self.run.assert_not_called()
        self.assertEqual(list(self.evidence.iterdir()), [])

    def test_wrong_architecture_refused_before_launch(self):
        self.machine.return_value = "aarch64"
        with self.assertRaisesRegex(ValueError, "operating system and architecture"):
            self.call()
        self.run.assert_not_called()

    def test_bad_root_before_launch(self):
        with self.assertRaisesRegex(ValueError, "absolute path"):
            self.call(packages=Path("packages"))
        self.run.assert_not_called()

    def test_core_cannot_redirect_to_external_binary(self):
        outside = self.root / "deskflow-core"
        outside.write_bytes(b"other placeholder")
        original_resolve = Path.resolve

        def redirect(path, *args, **kwargs):
            return outside if path == self.core else original_resolve(path, *args, **kwargs)

        with patch.object(Path, "resolve", redirect):
            with self.assertRaisesRegex(ValueError, "crosses a link or redirects"):
                self.call()
        self.run.assert_not_called()

    def test_external_runtime_refused(self):
        sibling = self.root / "outside"
        sibling.mkdir()
        with self.assertRaisesRegex(ValueError, "inside its own payload"):
            self.call(runtime=[f"deb:LD_LIBRARY_PATH={sibling}"])
        self.run.assert_not_called()

    def test_injected_runtime_variable_refused(self):
        with self.assertRaisesRegex(ValueError, "invalid runtime rule"):
            self.call(runtime=[f"deb:LD_PRELOAD={self.payload}"])
        self.run.assert_not_called()

    def test_existing_receipts_are_not_replaced(self):
        receipt = self.evidence / f"{DEB}.json"
        receipt.write_bytes(b"original")
        with self.assertRaisesRegex(ValueError, "fresh, empty evidence directory"):
            self.call()
        self.run.assert_not_called()
        self.assertEqual(receipt.read_bytes(), b"original")

    def test_oversized_stdout_becomes_only_bounded_failure_receipt(self):
        self.run.return_value = self.result(stdout=RAW_STDOUT + b"Z" * 65536)
        with self.assertRaisesRegex(probe_tool.ProbeFailure, "transcript limit"):
            self.call()
        self.assertLessEqual(len(self.failure()["stdout_prefix"]), 512)

    def test_debian_rejects_windows_core_name(self):
        self.run.return_value = self.result(stdout=WINDOWS_STDOUT)
        with self.assertRaisesRegex(probe_tool.ProbeFailure, "first line does not match"):
            self.call()
        self.assertEqual(self.failure()["exit_code"], 0)

    def test_windows_rejects_core_name_without_extension(self):
        self.artifact.unlink()
        msi = f"deskflow-{VERSION}-win-x64.msi"
        self.make_item(WIN, msi, bytes.fromhex("d0cf11e0a1b11ae1") + b"msi")
        self.make_item(WIN, f"deskflow-{VERSION}-win-x64-portable.zip", b"PK\x03\x04zip")
        self.host.return_value = "Windows"
        with patch.dict(os.environ, {"SystemRoot": str(self.root)}), \
                patch.object(subprocess, "CREATE_NO_WINDOW", 0x08000000, create=True):
            with self.assertRaisesRegex(probe_tool.ProbeFailure, "first line does not match"):
                self.call(group=WIN)
        self.assertEqual(self.failure(msi)["exit_code"], 0)

    def test_windows_no_window_and_no_partial_success_after_second_package_error(self):
        self.artifact.unlink()
        msi = f"deskflow-{VERSION}-win-x64.msi"
        portable = f"deskflow-{VERSION}-win-x64-portable.zip"
        _, _, msi_core = self.make_item(WIN, msi, bytes.fromhex("d0cf11e0a1b11ae1") + b"msi")
        self.make_item(WIN, portable, b"PK\x03\x04zip")
        self.host.return_value = "Windows"
        self.run.side_effect = [self.result(stdout=WINDOWS_STDOUT), self.result(code=17, stdout=WINDOWS_STDOUT)]
        with patch.dict(os.environ, {"SystemRoot": str(self.root)}), \
                patch.object(subprocess, "CREATE_NO_WINDOW", 0x08000000, create=True):
            with self.assertRaisesRegex(probe_tool.ProbeFailure, "core did not exit 0"):
                self.call(group=WIN)
        self.assertEqual(self.run.call_count, 2)
        call = self.run.call_args_list[0]
        self.assertEqual(call.args[0], [str(msi_core), "--version"])
        self.assertEqual(call.kwargs["creationflags"], 0x08000000)
        self.assertEqual(call.kwargs["env"], {"QT_QPA_PLATFORM": "offscreen", "LC_ALL": "C", "SystemRoot": str(self.root)})
        self.assertEqual(self.failure(portable)["exit_code"], 17)


if __name__ == "__main__":
    unittest.main(verbosity=2)
