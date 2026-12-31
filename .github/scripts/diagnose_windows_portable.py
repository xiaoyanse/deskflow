#!/usr/bin/env python3
# SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
# SPDX-License-Identifier: MIT

"""Check one Windows ZIP produced by this CI job; never emit release inputs."""

import argparse
import hashlib
import os
from pathlib import Path
import platform
import re
import runpy
import shutil
import stat
import sys
import tempfile
import zipfile
import zlib


SCRIPTS = Path(__file__).resolve().parent
ZIP = runpy.run_path(str(SCRIPTS / "expand_windows_portable.py"))
PROBE = runpy.run_path(str(SCRIPTS / "probe_release_core.py"))
RULES = PROBE["rules"]
CANONICAL = PROBE["collector"].canonical
GROUP = ZIP["GROUP"]
KIND = ZIP["KIND"]


def inspect(build, scratch, version, label, commit, short_sha):
    RULES.require(RULES.matches(version, r"[0-9]+\.[0-9]+\.[0-9]+"), "invalid product version")
    RULES.require(RULES.matches(commit, r"[0-9a-f]{40}") and
                  RULES.matches(short_sha, r"[0-9a-f]{8,40}") and commit.startswith(short_sha),
                  "invalid build commit identity")
    preview = re.fullmatch(re.escape(version) + r"-preview\.([0-9a-f]{7,40})", label)
    RULES.require(label == version or (preview and commit.startswith(preview[1])), "invalid package label")
    build, scratch = PROBE["collector"].check_roots(build, scratch)
    expected = f"deskflow-{label}-win-x64-portable.zip"
    zips = [path for path in build.iterdir() if path.suffix.casefold() == ".zip"]
    RULES.require(len(zips) == 1 and zips[0].name == expected,
                  "expected exactly one ZIP in the build root, with the exact Windows portable name")
    source = CANONICAL(zips[0], stat.S_ISREG)
    with source.open("rb") as stream:
        size = os.fstat(stream.fileno()).st_size
        RULES.require(0 < size <= ZIP["MAX_ARCHIVE"], "portable ZIP is empty or exceeds the archive size limit")
        sha256 = hashlib.file_digest(stream, "sha256").hexdigest()

    with tempfile.TemporaryDirectory(prefix="windows-zip-diagnostic-", dir=scratch) as temporary:
        packages, payloads = (Path(temporary) / name for name in ("packages", "payloads"))
        packages.mkdir()
        payloads.mkdir()
        staged = packages / expected
        shutil.copyfile(source, staged)
        root = ZIP["expand"](packages, payloads, sha256)
        core = CANONICAL(root / RULES.CORE_PATHS[GROUP], stat.S_ISREG)
        target = PROBE["Target"](KIND, staged, root, core)
        result = PROBE["run_core"](core, PROBE["system_environment"]("Windows"), "Windows")
        PROBE["validate_result"](result, target, GROUP, version, short_sha)
        RULES.check_file(source, KIND, size, sha256)
    return {"purpose": "windows-portable-zip-diagnostic-only", "package": expected, "sha256": sha256,
            "expected_version": version, "expected_commit": commit, "core_exit_code": result.returncode,
            "core_first_line": result.stdout.split(b"\n", 1)[0].removesuffix(b"\r").decode("utf-8")}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("build", "scratch", "report"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    for name in ("version", "label", "commit", "short-sha"):
        parser.add_argument(f"--{name}", required=True)
    args = vars(parser.parse_args())
    report = args.pop("report")
    try:
        host, machines = PROBE["HOSTS"][GROUP]
        RULES.require(platform.system() == host and platform.machine().lower() in machines, "expected Windows x64")
        result = inspect(**args)
        PROBE["write_new"](report, PROBE["encode_json"](result))
    except (OSError, ValueError, EOFError, RuntimeError, zipfile.BadZipFile, zlib.error, PROBE["ProbeFailure"]) as error:
        sys.stderr.write(f"Windows ZIP diagnostic failed: {str(error)[:512]}\n")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
