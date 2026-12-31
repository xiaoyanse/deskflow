# SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
# SPDX-License-Identifier: MIT

"""Native unpacker tests with inert fixtures and stand-in system tools.

No test calls msiexec, dpkg-deb, hdiutil or ditto, and no test launches a binary.
"""

import os
from pathlib import Path
import shutil
import stat
import sys
import tempfile
import unittest
from unittest.mock import patch


sys.path.insert(0, str(Path(__file__).resolve().parent))
import stage_verified_packages as stage_tool
import unpack_release_packages as unpack_tool


rules = stage_tool.rules
VERSION = "1.27.102"
COMMIT = "76543210fedcba9876543210fedcba9876543210"
SHORT = COMMIT[:8]
WIN, LINUX, MAC = "windows-2022-x64", "debian-x86_64", "macos-arm64"
MSI = f"deskflow-{VERSION}-win-x64.msi"
ZIP = f"deskflow-{VERSION}-win-x64-portable.zip"
DEB = f"deskflow-{VERSION}-debian-trixie-x86_64.deb"
DMG = f"deskflow-{VERSION}-macos-arm64.dmg"
MSI_DATA = bytes.fromhex("d0cf11e0a1b11ae1") + b"inert fixture"
DEB_DATA = b"!<arch>\ndebian-binary fixture"
DMG_DATA = b"fixture" + b"koly" + b"\0" * 508
CORE = b"inert fixture - no executable machine code"
PROGRAM = {"deskflow-core.exe": CORE, "Qt6Core.dll": b"dll", "plugins/platforms/q.dll": b"plugin"}
LINUX_TREE = {"usr/bin/deskflow-core": CORE, "usr/share/doc/deskflow/copyright": b"(c)"}
MAC_TREE = {"Deskflow.app/Contents/MacOS/deskflow-core": CORE, "Deskflow.app/Contents/Info.plist": b"plist"}
CI = {"GITHUB_ACTIONS": "true"}


def make_tree(root, spec):
    for label, content in spec.items():
        path = root / label
        path.parent.mkdir(parents=True, exist_ok=True)
        if isinstance(content, tuple):
            path.symlink_to(content[1])
        else:
            path.write_bytes(content)


def deb_listing(spec):
    lines = []
    for label, content in spec.items():
        if isinstance(content, tuple):
            lines.append(f"lrwxrwxrwx root/root 0 2026-01-01 00:00 ./{label} -> {content[1]}")
        else:
            lines.append(f"-rw-r--r-- root/root {len(content)} 2026-01-01 00:00 ./{label}")
    return "\n".join(lines) + "\n"


class FakeTools:
    """Stand-in executor for every native tool; records each command line."""

    def __init__(self, handlers):
        self.handlers = {"*": handlers} if callable(handlers) else handlers
        self.calls = []

    def __call__(self, argv):
        argv = [str(item) for item in argv]
        self.calls.append(argv)
        handler = self.handlers.get(Path(argv[0]).name, self.handlers.get("*"))
        if handler is None:
            raise AssertionError(f"unexpected native tool: {argv[0]}")
        return handler(argv)

    def verbs(self):
        return [call[1] for call in self.calls]


def msiexec(package, fill):
    """Lay out the administrative image with fill(image); TARGETDIR is its argument."""
    def run(argv):
        if argv[1:4] != ["/a", str(package), "/qn"] or not argv[4].startswith("TARGETDIR="):
            raise AssertionError(f"unexpected msiexec arguments: {argv}")
        image = Path(argv[4].split("=", 1)[1])
        fill(image)
        return b""
    return run


def spread(layout):
    return lambda image: make_tree(image, layout)


def dpkg_deb(control, listing=None, layout=LINUX_TREE):
    def run(argv):
        if argv[1] == "-f":
            return control[argv[3]].encode("ascii") + b"\n"
        if argv[1] == "-c":
            return (deb_listing(layout) if listing is None else listing).encode("utf-8")
        if argv[1] == "-x":
            make_tree(Path(argv[3]), layout)
            return b""
        raise AssertionError(f"unexpected dpkg-deb arguments: {argv}")
    return run


def hdiutil(*layouts, detach_error=False):
    state = {}

    def run(argv):
        if argv[1] == "attach":
            if [Path(argv[2]).name, *argv[3:6]] != [DMG, "-readonly", "-nobrowse", "-mountpoint"]:
                raise AssertionError(f"unexpected hdiutil attach arguments: {argv}")
            state["mount"] = argv[-1]
            for layout in layouts:
                make_tree(Path(state["mount"]), layout)
            return b""
        if argv[1] == "detach":
            if argv[2:] != [state["mount"]]:
                raise AssertionError(f"force or unexpected detach arguments: {argv}")
            shutil.rmtree(state["mount"], ignore_errors=True)
            if detach_error:
                raise ValueError("hdiutil exited with code 16: Device busy")
            return b""
        raise AssertionError(f"unexpected hdiutil arguments: {argv}")
    return run


def ditto(corrupt=None):
    def run(argv):
        shutil.copytree(argv[1], argv[2], symlinks=True)
        if corrupt:
            corrupt(Path(argv[2]))
        return b""
    return run


def change_one(target):
    (target / "Contents/Info.plist").write_bytes(b"corrupted copy")


class Fixture(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        value = os.environ.get("DESKFLOW_ARTIFACT_TEST_TMP")
        if not value or not Path(value).is_absolute() or not Path(value).is_dir():
            raise ValueError("Set DESKFLOW_ARTIFACT_TEST_TMP to an existing absolute registered test directory")
        cls.scratch = Path(value).resolve(strict=True)

    def setUp(self):
        area = tempfile.TemporaryDirectory(prefix="verified-stage-", dir=self.scratch)
        self.addCleanup(area.cleanup)
        self.root = Path(area.name)
        self.packages, self.payloads, self.work = (self.root / name for name in ("packages", "payloads", "work"))
        for path in (self.packages, self.payloads):
            path.mkdir()

    def package(self, name, data):
        path = self.packages / name
        path.write_bytes(data)
        return path

    def tool(self, handler):
        fake = FakeTools(handler)
        self.enterContext(patch.object(unpack_tool, "run_tool", fake))
        return fake

    def hosted(self, system, machine):
        self.enterContext(patch.dict(os.environ, CI))
        self.enterContext(patch.object(stage_tool.platform, "system", return_value=system))
        self.enterContext(patch.object(stage_tool.platform, "machine", return_value=machine))

    def can_symlink(self):
        """Tell whether this host can create file symlinks."""
        try:
            (self.work / "symlink-probe").symlink_to("nowhere")
        except (OSError, NotImplementedError):
            return False
        return True


class MsiTests(Fixture):
    def setUp(self):
        super().setUp()
        self.work.mkdir()
        self.hosted("Windows", "AMD64")
        self.enterContext(patch.object(unpack_tool, "msiexec_path", lambda: Path("C:/fake/msiexec.exe")))
        self.msi = self.package(MSI, MSI_DATA)

    def expand(self):
        return unpack_tool.unpack_msi(self.msi, self.payloads, self.work)

    def test_refused_without_ci_environment(self):
        for environment in ({"GITHUB_ACTIONS": "false"}, {}):
            with self.subTest(environment=environment), patch.dict(os.environ, environment, clear=True):
                with self.assertRaisesRegex(ValueError, "hosted temporary runner only"):
                    self.expand()
        self.assertFalse((self.work / f"{MSI}.admin").exists())

    def test_copies_the_whole_program_directory_with_identical_hashes(self):
        layout = {"ProgramFiles/Deskflow" + "/" + label: data for label, data in PROGRAM.items()}
        layout["other/readme.txt"] = b"outside the program directory"
        fake = self.tool(msiexec(self.msi, spread(layout)))
        target = self.expand()
        self.assertEqual(fake.verbs(), ["/a"])
        self.assertEqual(fake.calls[0][2:], [str(self.msi), "/qn", f"TARGETDIR={self.work / (MSI + '.admin')}"])
        expected = self.payloads / MSI
        self.assertEqual(sorted(path.relative_to(target).as_posix() for path in target.rglob("*")),
                         sorted(["deskflow-core.exe", "Qt6Core.dll", "plugins", "plugins/platforms", "plugins/platforms/q.dll"]))
        for label, data in PROGRAM.items():
            self.assertEqual((expected / label).read_bytes(), data)

    def test_refuses_more_than_one_core(self):
        self.tool(msiexec(self.msi, spread({"a/deskflow-core.exe": CORE, "b/DESKFLOW-CORE.EXE": CORE})))
        with self.assertRaisesRegex(ValueError, "exactly one deskflow-core.exe"):
            self.expand()
        self.assertFalse((self.payloads / MSI).exists())

    def test_refuses_a_linked_core(self):
        if not self.can_symlink():
            self.skipTest("this host cannot create symlinks")
        real_core = self.work / "elsewhere" / "core.exe"
        real_core.parent.mkdir()
        real_core.write_bytes(CORE)

        def fill(image):
            (image / "a").mkdir()
            (image / "a" / "deskflow-core.exe").symlink_to(real_core)
        self.tool(msiexec(self.msi, fill))
        with self.assertRaisesRegex(ValueError, "regular path, not a link"):
            self.expand()
        self.assertFalse((self.payloads / MSI).exists())

    def test_refuses_a_file_hash_mismatch(self):
        layout = {"a" + "/" + label: data for label, data in PROGRAM.items()}
        self.tool(msiexec(self.msi, spread(layout)))
        real = unpack_tool.digest

        def flaky(path):
            return "0" * 64 if path.is_relative_to(self.payloads) else real(path)
        self.enterContext(patch.object(unpack_tool, "digest", flaky))
        with self.assertRaisesRegex(ValueError, "copied file differs"):
            self.expand()

    def test_refuses_an_existing_destination(self):
        fake = self.tool(msiexec(self.msi, spread(PROGRAM)))
        (self.payloads / MSI).mkdir()
        with self.assertRaisesRegex(ValueError, "payload destination already exists"):
            self.expand()
        self.assertEqual(fake.calls, [])


class DebTests(Fixture):
    CONTROL = {"Package": "deskflow", "Architecture": "amd64"}

    def setUp(self):
        super().setUp()
        self.work.mkdir()
        self.hosted("Linux", "x86_64")
        self.deb = self.package(DEB, DEB_DATA)

    def expand(self):
        return unpack_tool.unpack_deb(self.deb, self.payloads, self.work)

    def test_checks_control_then_lists_then_extracts(self):
        fake = self.tool(dpkg_deb(self.CONTROL))
        target = self.expand()
        self.assertEqual(fake.verbs(), ["-f", "-f", "-c", "-x"])
        self.assertEqual([call[3] for call in fake.calls[:2]], ["Package", "Architecture"])
        self.assertEqual(fake.calls[-1][2:], [str(self.deb), str(self.payloads / DEB)])
        self.assertEqual((target / "usr/bin/deskflow-core").read_bytes(), CORE)

    def test_refuses_a_foreign_architecture_or_package(self):
        for control, message in (({"Package": "deskflow", "Architecture": "i386"}, "Architecture is 'i386'"),
                                 ({"Package": "other", "Architecture": "amd64"}, "Package is 'other'")):
            with self.subTest(control=control):
                fake = self.tool(dpkg_deb(control))
                with self.assertRaisesRegex(ValueError, message):
                    self.expand()
                self.assertNotIn("-x", fake.verbs())
        self.assertFalse((self.payloads / DEB).exists())

    def test_refuses_unsafe_listings(self):
        suid = deb_listing({"usr/bin/suid": b"x"}).replace("-rw-r--r--", "-rwsr-xr-x")
        device = deb_listing({"dev/zero": b""}).replace("-rw-r--r--", "crw-r--r--")
        outside = "-rw-r--r-- root/root 1 2026-01-01 00:00 ../outside\n"
        cases = ((deb_listing({"usr/link-escape": ("link", "../../etc/passwd")}), "link escapes"),
                 (deb_listing({"usr/link-abs": ("link", "/etc/passwd")}), "absolute path"),
                 (suid, "setuid, setgid or sticky"), (device, "setuid, setgid or sticky"),
                 (outside, "outside the package root"), ("", "empty package listing"),
                 ("garbage line\n", "unreadable"))
        for listing, message in cases:
            with self.subTest(listing=listing.splitlines()[:1]):
                fake = self.tool(dpkg_deb(self.CONTROL, listing))
                with self.assertRaisesRegex(ValueError, message):
                    self.expand()
                self.assertNotIn("-x", fake.verbs())
                self.assertFalse((self.payloads / DEB).exists())

    def test_accepts_a_link_that_stays_inside_the_package(self):
        if not self.can_symlink():
            self.skipTest("this host cannot create symlinks")
        self.tool(dpkg_deb(self.CONTROL, layout={**LINUX_TREE, "usr/bin/core-link": ("link", "deskflow-core")}))
        target = self.expand()
        self.assertTrue((target / "usr/bin/core-link").is_symlink())

    def test_refuses_an_escaping_link_in_the_extracted_tree(self):
        if not self.can_symlink():
            self.skipTest("this host cannot create symlinks")
        layout = {**LINUX_TREE, "usr/bin/hidden": ("link", "../../../outside")}
        # The listing is clean; the extractor misbehaves and plants an escaping link.
        self.tool(dpkg_deb(self.CONTROL, listing=deb_listing(LINUX_TREE), layout=layout))
        with self.assertRaisesRegex(ValueError, "link escapes the package"):
            self.expand()

    def test_refuses_an_existing_destination(self):
        fake = self.tool(dpkg_deb(self.CONTROL))
        (self.payloads / DEB).mkdir()
        with self.assertRaisesRegex(ValueError, "payload destination already exists"):
            self.expand()
        self.assertEqual(fake.calls, [])


class DmgTests(Fixture):
    def setUp(self):
        super().setUp()
        self.work.mkdir()
        self.hosted("Darwin", "arm64")
        self.dmg = self.package(DMG, DMG_DATA)

    def mount(self):
        return self.work / f"{DMG}.mount"

    def attaches(self, fake):
        return [call[1] for call in fake.calls if Path(call[0]).name == "hdiutil"]

    def expand(self):
        return unpack_tool.unpack_dmg(self.dmg, self.payloads, self.work)

    def test_copies_the_single_app_and_detaches(self):
        fake = self.tool({"hdiutil": hdiutil(MAC_TREE), "ditto": ditto()})
        target = self.expand()
        self.assertEqual((target / "Deskflow.app/Contents/MacOS/deskflow-core").read_bytes(), CORE)
        self.assertEqual([Path(call[0]).name for call in fake.calls], ["hdiutil", "ditto", "hdiutil"])
        self.assertEqual(fake.calls[0][2:5], [str(self.dmg), "-readonly", "-nobrowse"])
        self.assertEqual(fake.calls[1][1:], [str(self.mount() / "Deskflow.app"), str(self.payloads / DMG / "Deskflow.app")])
        self.assertFalse(self.mount().exists())

    def test_detaches_after_a_failed_copy_and_reraises_it(self):
        fake = self.tool({"hdiutil": hdiutil(MAC_TREE), "ditto": ditto(change_one)})
        with self.assertRaisesRegex(ValueError, "copied file differs"):
            self.expand()
        self.assertEqual(self.attaches(fake), ["attach", "detach"])

    def test_detach_failure_fails_the_step_without_force(self):
        for corrupt, expected in ((None, "copy result: ok"), (change_one, "copied file differs")):
            with self.subTest(corrupt=corrupt):
                shutil.rmtree(self.payloads / DMG, ignore_errors=True)
                shutil.rmtree(self.mount(), ignore_errors=True)
                fake = self.tool({"hdiutil": hdiutil(MAC_TREE, detach_error=True), "ditto": ditto(corrupt)})
                with self.assertRaisesRegex(ValueError, f"detach failed.*{expected}"):
                    self.expand()
                self.assertEqual(self.attaches(fake), ["attach", "detach"])
                self.assertEqual(fake.calls[-1][2:], [str(self.mount())])

    def test_refuses_a_volume_without_exactly_one_app_and_still_detaches(self):
        # No app at all; an app that is a link; two same-named entries collapse on disk, so a
        # linked sibling named like the bundle stands in for the "more than one" case.
        layouts = (({"readme.txt": b"x"},), ({"readme.txt": b"x"}, {"Deskflow.app": ("link", "readme.txt")}))
        for layout in layouts[:2 if self.can_symlink() else 1]:
            with self.subTest(layout=[list(item) for item in layout]):
                shutil.rmtree(self.payloads / DMG, ignore_errors=True)
                shutil.rmtree(self.mount(), ignore_errors=True)
                fake = self.tool({"hdiutil": hdiutil(*layout), "ditto": ditto()})
                with self.assertRaisesRegex(ValueError, "exactly one Deskflow.app"):
                    self.expand()
                self.assertEqual(self.attaches(fake), ["attach", "detach"])

    def test_refuses_an_existing_destination(self):
        fake = self.tool({"hdiutil": hdiutil(MAC_TREE), "ditto": ditto()})
        (self.payloads / DMG).mkdir()
        with self.assertRaisesRegex(ValueError, "payload destination already exists"):
            self.expand()
        self.assertEqual(fake.calls, [])


if __name__ == "__main__":
    unittest.main()
