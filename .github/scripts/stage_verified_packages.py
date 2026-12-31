#!/usr/bin/env python3
# SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
# SPDX-License-Identifier: MIT

"""Build one verified platform artifact root: packages, unpacked cores, manifest.json.

The packages directory this script fills is the artifact root: it holds exactly
the group's package files and manifest.json, as verify_release_artifacts.py
expects. Receipts, payloads and scratch stay beside it and are never uploaded.
"""

import argparse
import hashlib
import importlib.util
from pathlib import Path
import platform
import shutil
import stat
import sys
import zipfile
import zlib


SCRIPTS = Path(__file__).resolve().parent


def load(name):
    """Load an adjacent script as the module called name, shared through sys.modules."""
    if name not in sys.modules:
        spec = importlib.util.spec_from_file_location(name, SCRIPTS / f"{name}.py")
        if spec is None or spec.loader is None:
            raise SystemExit(f"This script requires the adjacent {name}.py")
        sys.modules[name] = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(sys.modules[name])
    return sys.modules[name]


ZIP = load("expand_windows_portable")
PROBE = load("probe_release_core")
UNPACK = load("unpack_release_packages")
collector = PROBE.collector
rules = PROBE.rules
# The portable ZIP expansion needs an empty payload root, so it always goes first.
ORDER = ("portable-zip", "msi", "deb", "dmg")


def stage_package(build, packages, kind):
    """Copy the one package of a kind out of the build tree into the artifact root."""
    found = [path for path in build.iterdir() if rules.matches(path.name, rules.NAMES[kind])]
    rules.require(len(found) == 1, f"expected exactly one {kind} package in the build root")
    source = collector.canonical(found[0], stat.S_ISREG)
    staged = packages / source.name
    with source.open("rb") as reader, staged.open("xb") as writer:
        shutil.copyfileobj(reader, writer, ZIP.BLOCK)
    return staged


def unpack_package(package, payloads, scratch, kind, group):
    if kind == "portable-zip":
        with package.open("rb") as stream:
            sha256 = hashlib.file_digest(stream, "sha256").hexdigest()
        ZIP.expand(package.parent, payloads, sha256)
    else:
        UNPACK.UNPACKERS[kind](package, payloads, scratch)
    core = collector.canonical(payloads / package.name, stat.S_ISDIR) / collector.CORE_PATHS[group]
    collector.canonical(core, stat.S_ISREG)


def make_work(work):
    """Create a fresh work directory; an existing one is refused, never reused."""
    rules.require(work.name not in ("", ".", "..") and "/" not in work.name and "\\" not in work.name,
                  "work must be a new directory below an existing one")
    collector.canonical(work.parent, stat.S_ISDIR)
    work.mkdir(mode=0o700)
    collector.canonical(work, stat.S_ISDIR)
    for name in ("packages", "payloads", "evidence", "scratch"):
        (work / name).mkdir(mode=0o700)
    return work


def stage(build, work, group, version, commit, short_sha, runtime):
    host, architectures = PROBE.HOSTS[group]
    rules.require(platform.system() == host and platform.machine().lower() in architectures,
                  "release group does not match the local operating system and architecture")
    rules.require(rules.matches(version, r"[0-9]+\.[0-9]+\.[0-9]+"), "invalid expected product version")
    rules.require(rules.matches(commit, r"[0-9a-f]{40}"), "invalid expected full Git SHA")
    rules.require(rules.matches(short_sha, r"[0-9a-f]{8,40}") and commit.startswith(short_sha),
                  "invalid expected runner short SHA")
    build = collector.canonical(build, stat.S_ISDIR)
    work = make_work(work)
    packages, payloads, evidence, scratch = (work / name for name in ("packages", "payloads", "evidence", "scratch"))
    collector.check_roots(packages, evidence, payloads)
    collector.canonical(scratch, stat.S_ISDIR)
    staged = {}
    for kind in (kind for kind in ORDER if kind in rules.GROUPS[group]):
        staged[kind] = stage_package(build, packages, kind)
        unpack_package(staged[kind], payloads, scratch, kind, group)
    PROBE.probe(packages, evidence, payloads, group, version, commit, short_sha, runtime)
    manifest = collector.collect(packages, evidence, payloads, group, version, commit, short_sha)
    PROBE.write_new(packages / rules.MANIFEST, PROBE.encode_json(manifest))
    return {"group": group, "artifact_root": str(packages), "files": [path.name for path in sorted(staged.values())]}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("build", "work"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    parser.add_argument("--group", choices=rules.GROUPS, required=True)
    for name in ("version", "commit", "short-sha"):
        parser.add_argument(f"--{name}", required=True)
    parser.add_argument("--runtime", action="append", default=[], metavar="KIND:VARIABLE=ABSOLUTE_DIRECTORY")
    args = vars(parser.parse_args(argv))
    try:
        result = stage(**args)
    except (OSError, ValueError, EOFError, RecursionError, RuntimeError, zipfile.BadZipFile, zlib.error,
            PROBE.ProbeFailure) as error:
        sys.stderr.write(f"Package verification failed: {str(error)[:PROBE.DIAGNOSTIC_LIMIT]}\n")
        return 1
    sys.stdout.write(PROBE.encode_json(result).decode("utf-8"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
