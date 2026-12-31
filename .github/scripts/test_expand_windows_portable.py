# SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
# SPDX-License-Identifier: MIT

"""Exercise the portable ZIP CLI with inert, generated fixtures."""

from copy import copy
import hashlib
import os
from pathlib import Path
import stat
import subprocess
import sys
import tempfile
import unittest
import warnings
import zipfile


HERE = Path(__file__).resolve().parent
SCRIPT = HERE / "expand_windows_portable.py"
NAME = "deskflow-1.27.102-win-x64-portable.zip"
STEM = Path(NAME).stem
CORE = "deskflow-core.exe"
CORE_DATA = b"inert fixture - no executable machine code"
MOCK_CLI = '''
from pathlib import Path
import sys
from unittest.mock import patch
sys.path.insert(0, str(Path(sys.argv[1]).parent))
import expand_windows_portable as tool
mode = sys.argv[2]
if mode == "replace-after-staging":
    original = tool.stage_files
    def replace(archive, entries, stage):
        original(archive, entries, stage)
        source = next(Path(sys.argv[4]).iterdir())
        with source.open("r+b") as stream:
            stream.seek(0, 2)
            end = stream.tell()
            stream.seek(end - 1)
            old = stream.read(1)
            stream.seek(end - 1)
            stream.write(bytes([old[0] ^ 1]))
    with patch.object(tool, "stage_files", side_effect=replace):
        sys.exit(tool.main(sys.argv[3:]))
else:
    key, value = mode.split("=")
    with patch.object(tool, key, int(value)):
        sys.exit(tool.main(sys.argv[3:]))
'''


def entry(name, *, mode=stat.S_IFREG | 0o644, attributes=0, host=3):
    info = zipfile.ZipInfo(name)
    info.create_system = host
    info.external_attr = (mode << 16) | attributes
    return info


class PortableZipTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        value = os.environ.get("DESKFLOW_ARTIFACT_TEST_TMP")
        if not value or not Path(value).is_absolute() or not Path(value).is_dir():
            raise ValueError("Set DESKFLOW_ARTIFACT_TEST_TMP to an existing absolute registered test directory")
        cls.scratch = Path(value).resolve(strict=True)

    def setUp(self):
        area = tempfile.TemporaryDirectory(prefix="portable-zip-fixtures-", dir=self.scratch)
        self.addCleanup(area.cleanup)
        self.root = Path(area.name)
        self.packages = self.root / "packages"
        self.payloads = self.root / "payloads"
        self.packages.mkdir()
        self.payloads.mkdir()
        self.package = self.packages / NAME

    def make_zip(
        self, extras=(), *, core: str | None = CORE, compression=zipfile.ZIP_DEFLATED,
        wrapper: str | None = STEM, wrap_extras=True,
    ):
        prefix = f"{wrapper}/" if wrapper is not None else ""
        with warnings.catch_warnings():
            warnings.filterwarnings("ignore", message="Duplicate name:", category=UserWarning)
            with zipfile.ZipFile(self.package, "w", compression=compression) as archive:
                if core:
                    archive.writestr(prefix + core, CORE_DATA)
                for info, data in extras:
                    if wrap_extras and isinstance(info, zipfile.ZipInfo):
                        info = copy(info)
                        info.filename = prefix + info.filename
                        info.orig_filename = info.filename
                    elif wrap_extras:
                        info = prefix + info
                    archive.writestr(info, data)

    def call(self, *, sha256=None, mode=None, packages=None):
        args = ["-c", MOCK_CLI, str(SCRIPT), mode] if mode else [str(SCRIPT)]
        sha256 = sha256 if sha256 is not None else hashlib.sha256(self.package.read_bytes()).hexdigest()
        args.extend(("--packages", str(packages or self.packages), "--payloads", str(self.payloads), "--sha256", sha256))
        return subprocess.run([sys.executable, "-I", "-B", "-X", "utf8", *args],
                              capture_output=True, encoding="utf-8", timeout=20, check=False)

    def assert_rejected(self, diagnostic, *, original=(), **options):
        result = self.call(**options)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertEqual(result.stdout, "")
        self.assertIn(diagnostic, result.stderr)
        self.assertCountEqual([item.name for item in self.payloads.iterdir()], original)

    def test_valid_portable_layout_and_matching_sha(self):
        self.make_zip([(entry("lib/", mode=stat.S_IFDIR | 0o755, attributes=0x10), b""),
                       ("lib/placeholder.dll", b"fixture")])
        result = self.call()
        self.assertEqual(result.returncode, 0, result.stderr)
        target = self.payloads / NAME
        self.assertEqual(Path(result.stdout.strip()), target)
        self.assertEqual((target / CORE).read_bytes(), CORE_DATA)
        self.assertEqual((target / "lib/placeholder.dll").read_bytes(), b"fixture")
        self.assertEqual(list(self.payloads.iterdir()), [target])
        sys.stdout.write(f"Fixture CLI: exit=0 layout={NAME}/{CORE}\n")

    def test_bad_expected_sha(self):
        self.make_zip()
        self.assert_rejected("SHA-256 mismatch", sha256="f" * 64)

    def test_expected_snapshot_detects_same_size_replacement_during_staging(self):
        self.make_zip()
        self.assert_rejected("SHA-256 differs", mode="replace-after-staging")

    def test_duplicates_or_msi_are_not_accepted_in_portable_root(self):
        self.make_zip()
        alternate = self.packages / "deskflow-1.27.103-win-x64-portable.zip"
        alternate.write_bytes(self.package.read_bytes())
        self.assert_rejected("expected exactly one Windows portable ZIP")
        alternate.rename(self.packages / "deskflow-1.27.103-win-x64.msi")
        self.assert_rejected("expected exactly one Windows portable ZIP")

    def test_nonportable_zip_name_rejected(self):
        self.make_zip()
        sha256 = hashlib.sha256(self.package.read_bytes()).hexdigest()
        self.package.rename(self.packages / NAME.replace("-portable", ""))
        self.assert_rejected("expected exactly one Windows portable ZIP", sha256=sha256)

    def test_zip_input_itself_must_be_a_regular_file(self):
        self.package.mkdir()
        self.assert_rejected("expected a regular path", sha256="a" * 64)

    def test_unsafe_windows_path_aliases(self):
        for name in ("../escape", "/escape", "C:/escape", "//host/share", "f/../escape", "f/aux.log", "f/COM¹.txt",
                     "f/file:stream", "f/with-dot.", "f/PROGRA~1/file"):
            with self.subTest(name=name):
                self.make_zip([(name, b"bad")])
                self.assert_rejected("unsafe Windows ZIP path")

    def test_raw_backslash_name_even_if_zipfile_normalizes_it(self):
        self.make_zip([("nestedXescaped", b"bad")])
        data = self.package.read_bytes().replace(b"nestedXescaped", b"nested\\escaped")
        self.package.write_bytes(data)
        result = self.call()
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertEqual(result.stdout, "")
        self.assertRegex(result.stderr, "unsafe (Windows ZIP path|or normalized ZIP name)")
        self.assertEqual(list(self.payloads.iterdir()), [])

    def test_raw_nul_name_is_not_truncated_and_accepted(self):
        self.make_zip([("badXname", b"bad")])
        data = self.package.read_bytes().replace(b"badXname", b"bad\x00name")
        self.package.write_bytes(data)
        self.assert_rejected("unsafe or normalized ZIP name")

    def test_symlink_or_special_unix_attribute_refused(self):
        for mode in (stat.S_IFLNK | 0o777, stat.S_IFIFO | 0o644, stat.S_IFCHR | 0o644):
            with self.subTest(mode=mode):
                self.make_zip([(entry("lib/alias", mode=mode), b"outside")])
                self.assert_rejected("link, special entry or mismatched type")

    def test_windows_reparse_attribute_refused(self):
        self.make_zip([(entry("lib/alias", mode=0, attributes=0x0400, host=10), b"fixture")])
        self.assert_rejected("reparse, device or volume attribute refused")

    def test_duplicate_member_refused(self):
        self.make_zip([(CORE, b"another file")])
        self.assert_rejected("duplicate ZIP path")

    def test_case_conflict_on_implicit_directory(self):
        self.make_zip([("lib/a.dll", b"x"), ("LIB/b.dll", b"y")])
        self.assert_rejected("ZIP path spelling conflict")

    def test_ancestor_file_conflict(self):
        self.make_zip([("lib/a.dll", b"x"), ("lib", b"y")])
        self.assert_rejected("file conflicts with an ancestor")

    def test_flat_core_is_refused(self):
        self.make_zip(wrapper=None)
        self.assert_rejected("outside the exact filename-stem wrapper")

    def test_mixed_flat_and_wrapped_core_is_refused(self):
        self.make_zip([(CORE, b"flat extra")], wrap_extras=False)
        self.assert_rejected("outside the exact filename-stem wrapper")

    def test_second_top_level_root_is_refused(self):
        self.make_zip([("other/readme.txt", b"other root")], wrap_extras=False)
        self.assert_rejected("outside the exact filename-stem wrapper")

    def test_guessed_wrapper_is_not_accepted(self):
        self.make_zip(wrapper="portable")
        self.assert_rejected("outside the exact filename-stem wrapper")

    def test_wrong_case_wrapper_is_refused(self):
        self.make_zip(wrapper=STEM.upper())
        self.assert_rejected("outside the exact filename-stem wrapper")

    def test_wrapper_case_alias_is_refused(self):
        self.make_zip([(f"{STEM.upper()}/readme.txt", b"alias")], wrap_extras=False)
        self.assert_rejected("ZIP path spelling conflict")

    def test_wrapper_cannot_be_a_file(self):
        self.make_zip([(STEM, b"not a directory")], core=None, wrap_extras=False)
        self.assert_rejected("wrapper must be a directory")

    def test_wrapper_file_cannot_also_be_an_ancestor(self):
        self.make_zip([(STEM, b"not a directory")], wrap_extras=False)
        self.assert_rejected("file conflicts with an ancestor")

    def test_explicit_wrapper_directory_is_removed_once(self):
        root_entry = entry(f"{STEM}/", mode=stat.S_IFDIR | 0o755, attributes=0x10)
        self.make_zip([(root_entry, b"")], wrap_extras=False)
        result = self.call()
        self.assertEqual(result.returncode, 0, result.stderr)
        target = self.payloads / NAME
        self.assertEqual(Path(result.stdout.strip()), target)
        self.assertEqual(list(target.iterdir()), [target / CORE])
        self.assertEqual((target / CORE).read_bytes(), CORE_DATA)

    def test_explicit_wrapper_still_checks_original_local_header(self):
        root_entry = entry(f"{STEM}/", mode=stat.S_IFDIR | 0o755, attributes=0x10)
        self.make_zip([(root_entry, b"")], core=None, wrap_extras=False)
        with zipfile.ZipFile(self.package, "a") as archive:
            archive.writestr(f"{STEM}/{CORE}", CORE_DATA)
        original = f"{STEM}/".encode()
        data = self.package.read_bytes().replace(original, b"x" + original[1:], 1)
        self.package.write_bytes(data)
        self.assert_rejected("differ")

    def test_wrong_case_core_is_refused(self):
        self.make_zip(core="Deskflow-core.exe")
        self.assert_rejected("one exact wrapped deskflow-core.exe")

    def test_empty_core_is_refused(self):
        self.make_zip([(CORE, b"")], core=None)
        self.assert_rejected("must be a non-empty regular file")

    def test_directory_spelled_like_core_is_refused(self):
        self.make_zip([(entry(f"{CORE}/", mode=stat.S_IFDIR | 0o755), b"")], core=None)
        self.assert_rejected("must be a non-empty regular file")

    def test_extra_same_name_core_in_subdirectory_is_refused(self):
        self.make_zip([("nested/DESKFLOW-CORE.EXE", b"other core")])
        self.assert_rejected("one exact wrapped deskflow-core.exe")

    def test_nested_core_does_not_substitute_for_exact_root_core(self):
        self.make_zip(core=f"nested/{CORE}")
        self.assert_rejected("one exact wrapped deskflow-core.exe")

    def test_destination_must_be_empty(self):
        self.make_zip()
        sentinel = self.payloads / "unchanged.txt"
        sentinel.write_bytes(b"caller file")
        self.assert_rejected("empty destination root", original=[sentinel.name])
        self.assertEqual(sentinel.read_bytes(), b"caller file")

    def test_bounds_prevent_oversized_archive_and_inventory(self):
        self.make_zip([("more.txt", b"extra")])
        for mode, diagnostic in (("MAX_ARCHIVE=8", "archive size limit"),
                                 ("MAX_ZIP_READ=8", "per-read limit"),
                                 ("MAX_ENTRIES=1", "member count"),
                                 ("MAX_ENTRY=1", "member exceeds"),
                                 (f"MAX_TOTAL={len(CORE_DATA)}", "total expanded size")):
            with self.subTest(mode=mode):
                self.assert_rejected(diagnostic, mode=mode)

    def test_bad_crc_never_promotes_partial_staging(self):
        self.make_zip(compression=zipfile.ZIP_STORED)
        changed = self.package.read_bytes().replace(CORE_DATA, b"x" + CORE_DATA[1:], 1)
        self.package.write_bytes(changed)
        self.assert_rejected("Bad CRC-32")

    def test_invalid_local_header_cannot_hide_behind_central_inventory(self):
        self.make_zip()
        data = self.package.read_bytes().replace(CORE.encode(), b"x" + CORE.encode()[1:], 1)
        self.package.write_bytes(data)
        self.assert_rejected("differ")


if __name__ == "__main__":
    unittest.main(verbosity=2)
