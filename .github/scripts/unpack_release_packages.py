#!/usr/bin/env python3
# SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
# SPDX-License-Identifier: MIT

"""Unpack MSI, DEB and DMG packages on a hosted temporary CI runner only.

Each unpacker shells out to a system tool (msiexec, dpkg-deb, hdiutil, ditto)
and is refused unless GITHUB_ACTIONS=true. The MSI administrative image only
lays files out; it never registers the product. Nothing here runs a packaged
program: that is the job of probe_release_core.py.
"""

import argparse
import hashlib
import importlib.util
import os
from pathlib import Path, PurePosixPath
import re
import stat
import subprocess
import sys


def load(name):
    """Load an adjacent script as the module called name, shared through sys.modules."""
    if name not in sys.modules:
        spec = importlib.util.spec_from_file_location(name, Path(__file__).resolve().with_name(f"{name}.py"))
        if spec is None or spec.loader is None:
            raise SystemExit(f"This script requires the adjacent {name}.py")
        sys.modules[name] = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(sys.modules[name])
    return sys.modules[name]


collector = load("probe_release_core").collector
rules = collector.rules
TIMEOUT_SECONDS = 600
DIAGNOSTIC_LIMIT = 512
BLOCK = 1024 * 1024
DEB_PACKAGE = "deskflow"
DEB_ARCHITECTURE = "amd64"
MAC_CORE = "Deskflow.app"
# dpkg-deb -c: mode, owner, group, size, date, time, name ("link -> target" for links).
DEB_LISTING = re.compile(r"^([-dlbcphs][rwxStTs-]{9})\s+\S+\s+(\d+)\s+\S+\s+\S+\s+(.+)$")


def run_tool(argv):
    """Run one system tool without a shell; a nonzero exit is a failure."""
    try:
        result = subprocess.run([str(item) for item in argv], stdin=subprocess.DEVNULL, capture_output=True,
                                check=False, shell=False, timeout=TIMEOUT_SECONDS)
    except (OSError, subprocess.SubprocessError) as error:
        raise ValueError(f"{Path(str(argv[0])).name}: could not run: {str(error)[:DIAGNOSTIC_LIMIT]}") from error
    detail = result.stderr.decode("utf-8", errors="replace").strip()[:DIAGNOSTIC_LIMIT]
    rules.require(result.returncode == 0,
                  f"{Path(str(argv[0])).name} exited with code {result.returncode}: {detail}")
    return result.stdout


def require_hosted_runner():
    rules.require(os.environ.get("GITHUB_ACTIONS") == "true",
                  "native package unpacking is allowed on a hosted temporary runner only "
                  "(GITHUB_ACTIONS=true), never on a lab machine")


def fresh_destination(payloads, package):
    destination = payloads / package.name
    rules.require(not destination.exists() and not destination.is_symlink(),
                  f"{destination.name}: payload destination already exists")
    return destination


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def raise_walk_error(error):
    raise error


def stays_inside(parts, target):
    """Tell whether a relative link target resolves below the package root."""
    depth = len(parts) - 1
    for part in PurePosixPath(target).parts:
        if part == "..":
            depth -= 1
            if depth < 0:
                return False
        elif part != ".":
            depth += 1
    return True


def check_tree(root, allow_links):
    """Inventory one unpacked tree; refuse reparse points, special files and privilege bits."""
    inventory = {}
    real_root = os.path.realpath(root)
    for base, directories, files in os.walk(root, followlinks=False, onerror=raise_walk_error):
        for name in directories + files:
            path = Path(base) / name
            info = path.lstat()
            label = path.relative_to(root).as_posix()
            rules.require(not info.st_mode & 0o7000, f"{label}: setuid, setgid or sticky payload refused")
            if stat.S_ISLNK(info.st_mode):  # Also a reparse point on Windows.
                rules.require(allow_links, f"{label}: link refused")
                check_inside_link(root, real_root, path, label)
                inventory[label] = ("link", info.st_mode)
                continue
            reparse = getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT
            rules.require(not reparse, f"{label}: link or reparse point refused")
            if stat.S_ISDIR(info.st_mode):
                inventory[label] = ("dir", info.st_mode)
            else:
                rules.require(stat.S_ISREG(info.st_mode), f"{label}: special file refused")
                inventory[label] = ("file", info.st_mode)
    return inventory


def check_inside_link(root, real_root, path, label):
    target = os.readlink(path)
    rules.require(target and not os.path.isabs(target), f"{label}: link to an absolute path refused")
    resolved = os.path.normpath(os.path.join(os.path.dirname(path), target))
    inside = os.path.commonpath([os.path.normpath(root), resolved]) == os.path.normpath(root)
    rules.require(inside, f"{label}: link escapes the package")
    rules.require(os.path.commonpath([real_root, os.path.realpath(path)]) == real_root,
                  f"{label}: link chain escapes the package")


def copy_verified(source, destination, allow_links=False):
    """Copy one unpacked directory file by file and compare SHA-256 for every file."""
    inventory = check_tree(source, allow_links)
    rules.require(any(kind == "file" for kind, _ in inventory.values()), "nothing to copy from the unpacked directory")
    destination.mkdir(mode=0o700)  # Refuses an existing destination.
    for label in sorted(inventory):
        kind, mode = inventory[label]
        origin, target = source / label, destination / label
        if kind == "dir":
            target.mkdir()
        elif kind == "link":
            os.symlink(os.readlink(origin), target)
            continue
        else:
            expected = digest(origin)
            with origin.open("rb") as reader, target.open("xb") as writer:
                while block := reader.read(BLOCK):
                    writer.write(block)
            rules.require(digest(target) == expected, f"{label}: copied file differs from the unpacked file")
        target.chmod(stat.S_IMODE(mode))
    rules.require(check_tree(destination, allow_links) == inventory,
                  "copied payload differs from the unpacked directory")
    return len(inventory)


def check_deb_listing(text, package):
    """Refuse links leaving the package, special files and privilege bits in the member list."""
    lines = [line for line in text.splitlines() if line.strip()]
    rules.require(lines, f"{package.name}: empty package listing")
    for line in lines:
        match = DEB_LISTING.match(line)
        rules.require(match is not None, f"{package.name}: unreadable package listing line")
        mode, _, name = match.groups()
        name = name.rstrip("/")
        rules.require(mode[0] in "-dl" and not set(mode[1:]) & set("sStT"),
                      f"{package.name}: special, setuid, setgid or sticky member refused: {name[:DIAGNOSTIC_LIMIT]}")
        if mode[0] == "l":
            link, separator, target = name.partition(" -> ")
            rules.require(separator and target and not target.startswith("/"),
                          f"{package.name}: link to an absolute path or without a target refused: {name}")
            rules.require(stays_inside(PurePosixPath(link).parts, target),
                          f"{package.name}: link escapes the package: {link}")
            continue
        path = PurePosixPath(name)
        rules.require(not path.is_absolute() and ".." not in path.parts,
                      f"{package.name}: member outside the package root refused")


def check_deb_control(package):
    for field, expected in (("Package", DEB_PACKAGE), ("Architecture", DEB_ARCHITECTURE)):
        value = run_tool(["dpkg-deb", "-f", package, field]).decode("ascii").strip()
        rules.require(value == expected, f"{package.name}: control {field} is {value!r}, expected {expected!r}")


def msiexec_path():
    system_root = os.environ.get("SystemRoot")
    rules.require(bool(system_root), "Windows SystemRoot is missing")
    return collector.canonical(Path(system_root) / "System32" / "msiexec.exe", stat.S_ISREG)


def unpack_msi(package, payloads, scratch):
    """Lay out an MSI with an administrative image and copy the core's program directory."""
    require_hosted_runner()
    destination = fresh_destination(payloads, package)
    msiexec = msiexec_path()
    image = scratch / f"{package.name}.admin"
    image.mkdir(mode=0o700)
    run_tool([msiexec, "/a", package, "/qn", f"TARGETDIR={image}"])
    matches = [path for path in image.rglob("*") if path.name.casefold() == collector.CORE_PATHS["windows-2022-x64"].name]
    rules.require(len(matches) == 1, f"{package.name}: expected exactly one deskflow-core.exe in the administrative image")
    core = collector.canonical(matches[0], stat.S_ISREG)
    copy_verified(collector.canonical(core.parent, stat.S_ISDIR), destination)
    return destination


def unpack_deb(package, payloads, scratch):
    """Check control data and member list, then extract with dpkg-deb -x."""
    require_hosted_runner()
    destination = fresh_destination(payloads, package)
    check_deb_control(package)
    check_deb_listing(run_tool(["dpkg-deb", "-c", package]).decode("utf-8", errors="replace"), package)
    run_tool(["dpkg-deb", "-x", package, destination])
    check_tree(destination, allow_links=True)
    return destination


def unpack_dmg(package, payloads, scratch):
    """Attach read-only, copy the single app bundle with ditto, and always detach."""
    require_hosted_runner()
    destination = fresh_destination(payloads, package)
    mount = scratch / f"{package.name}.mount"
    mount.mkdir(mode=0o700)
    run_tool(["hdiutil", "attach", package, "-readonly", "-nobrowse", "-mountpoint", mount])
    failure = None
    try:
        apps = [item for item in mount.iterdir() if item.name == MAC_CORE]
        rules.require(len(apps) == 1 and stat.S_ISDIR(apps[0].lstat().st_mode),
                      f"{package.name}: expected exactly one Deskflow.app on the mounted volume")
        # ditto keeps bundle links, quarantine attributes and signatures intact.
        run_tool(["ditto", apps[0], destination / MAC_CORE])
        check_tree(destination, allow_links=True)
        compare_bundle(apps[0], destination / MAC_CORE)
    except BaseException as error:
        failure = error
    try:
        # No force detach: a busy volume must fail the step instead of being yanked.
        run_tool(["hdiutil", "detach", mount])
    except (OSError, ValueError) as error:
        raise ValueError(f"{package.name}: detach failed: {error}; copy result: {failure or 'ok'}") from error
    if failure is not None:
        raise failure
    return destination


def compare_bundle(source, target):
    """Compare every copied file by SHA-256 and every link by target."""
    for label, (kind, _) in check_tree(target, allow_links=True).items():
        if kind == "file":
            rules.require(digest(source / label) == digest(target / label), f"{label}: copied file differs from the volume")
        elif kind == "link":
            rules.require(os.readlink(source / label) == os.readlink(target / label), f"{label}: copied link differs")


UNPACKERS = {"msi": unpack_msi, "deb": unpack_deb, "dmg": unpack_dmg}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("package", "payloads", "scratch"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    parser.add_argument("--kind", choices=UNPACKERS, required=True)
    args = parser.parse_args()
    try:
        UNPACKERS[args.kind](args.package, args.payloads, args.scratch)
    except (OSError, ValueError) as error:
        sys.stderr.write(f"Package unpacking failed: {str(error)[:DIAGNOSTIC_LIMIT]}\n")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
