#!/usr/bin/env python3
# SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
# SPDX-License-Identifier: MIT

"""Validate trusted runner records against the downloaded release files."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import stat
import sys


GROUPS = {
    "windows-2022-x64": ("msi", "portable-zip"),
    "debian-x86_64": ("deb",),
    "macos-arm64": ("dmg",),
}
CORE_PATHS = {
    "windows-2022-x64": Path("deskflow-core.exe"),
    "debian-x86_64": Path("usr/bin/deskflow-core"),
    "macos-arm64": Path("Deskflow.app/Contents/MacOS/deskflow-core"),
}
NAMES = {
    "msi": r"deskflow-[0-9][a-z0-9.\-]*-win-x64\.msi",
    "portable-zip": r"deskflow-[0-9][a-z0-9.\-]*-win-x64-portable\.zip",
    "deb": r"deskflow-[0-9][a-z0-9.\-]*-debian-[a-z0-9.\-]+-x86_64\.deb",
    "dmg": r"deskflow-[0-9][a-z0-9.\-]*-macos-arm64\.dmg",
}
MAGIC = {
    "msi": (0, bytes.fromhex("d0cf11e0a1b11ae1")),
    "portable-zip": (0, b"PK\x03\x04"),
    "deb": (0, b"!<arch>\ndebian-binary"),
    "dmg": (-512, b"koly"),
}
MANIFEST = "manifest.json"
MAX_MANIFEST_BYTES = 65536
HASH_BLOCK_BYTES = 1024 * 1024


def require(condition, message):
    if not condition:
        raise ValueError(message)


def fields(value, names, context):
    require(isinstance(value, dict) and set(value) == set(names), f"{context}: unexpected fields")
    return value


def matches(value, pattern):
    return isinstance(value, str) and re.fullmatch(pattern, value) is not None


def unique_pairs(pairs):
    result = {}
    for key, value in pairs:
        require(key not in result, "manifest contains a duplicate JSON key")
        result[key] = value
    return result


def plain_path(path, mode):
    try:
        info = path.lstat()
    except FileNotFoundError as error:
        raise ValueError(f"{path.name}: required file or group is missing") from error
    reparse = getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT
    require(mode(info.st_mode) and not reparse, f"{path.name}: expected a regular path, not a link")


def load_manifest(path):
    plain_path(path, stat.S_ISREG)
    with path.open("rb") as source:
        data = source.read(MAX_MANIFEST_BYTES + 1)
    require(len(data) <= MAX_MANIFEST_BYTES, "manifest exceeds size limit")
    record = json.loads(data.decode("utf-8"), object_pairs_hook=unique_pairs)
    return fields(record, ("group", "commit", "files"), "manifest")


def check_core(core, group, version, short_sha, name):
    fields(core, ("exit_code", "first_line"), name)
    require(type(core["exit_code"]) is int and core["exit_code"] == 0, f"{name}: core did not exit 0")
    program = CORE_PATHS[group].name
    banner = re.escape(f"{program} v{version} ({short_sha}), protocol v") + r"[0-9]+\.[0-9]+"
    require(matches(core["first_line"], banner), f"{name}: core first line does not match version and short SHA")


def check_file(path, kind, size, sha256):
    plain_path(path, stat.S_ISREG)
    digest = hashlib.sha256()
    actual_size = 0
    with path.open("rb") as source:
        offset, magic = MAGIC[kind]
        source.seek(0, 2)
        length = source.tell()
        start = offset if offset >= 0 else length + offset
        require(start >= 0, f"{path.name}: invalid {kind} header or trailer")
        source.seek(start)
        require(source.read(len(magic)) == magic, f"{path.name}: invalid {kind} header or trailer")
        source.seek(0)
        for block in iter(lambda: source.read(HASH_BLOCK_BYTES), b""):
            actual_size += len(block)
            digest.update(block)
    require(actual_size == size, f"{path.name}: downloaded size differs from manifest")
    require(digest.hexdigest() == sha256, f"{path.name}: downloaded SHA-256 differs from manifest")


def check_group(directory, group, version, commit, short_sha):
    plain_path(directory, stat.S_ISDIR)
    manifest = load_manifest(directory / MANIFEST)
    require(manifest["group"] == group, f"{group}: manifest belongs to a different group")
    require(manifest["commit"] == commit, f"{group}: manifest commit does not match the expected full SHA")
    records = manifest["files"]
    expected = GROUPS[group]
    require(isinstance(records, list) and len(records) == len(expected), f"{group}: wrong number of files")
    names, kinds, verified = {MANIFEST}, set(), []
    for record in records:
        fields(record, ("name", "type", "size", "sha256", "core"), group)
        name, kind, size, digest = (record[key] for key in ("name", "type", "size", "sha256"))
        require(kind in expected and kind not in kinds, f"{group}: unexpected or duplicate artifact type")
        require(matches(name, NAMES[kind]) and name not in names, f"{group}: invalid or duplicate artifact name")
        require(type(size) is int and size > 0, f"{name}: invalid artifact size")
        require(matches(digest, r"[0-9a-f]{64}"), f"{name}: invalid SHA-256 field")
        check_core(record["core"], group, version, short_sha, name)
        check_file(directory / name, kind, size, digest)
        names.add(name)
        kinds.add(kind)
        verified.append({"group": group, "name": name, "type": kind, "size": size, "sha256": digest})
    require({item.name for item in directory.iterdir()} == names, f"{group}: unexpected files in download")
    return verified


def parse_short_shas(values, commit):
    result = {}
    for value in values:
        group, _, sha = value.partition("=")
        require(group in GROUPS and group not in result, "unexpected or duplicate short SHA group")
        require(matches(sha, r"[0-9a-f]{8,40}") and commit.startswith(sha), f"{group}: invalid short SHA")
        result[group] = sha
    require(result.keys() == GROUPS.keys(), "missing platform short SHA")
    return result


def verify(root, version, commit, short_sha_args):
    require(matches(version, r"[0-9]+\.[0-9]+\.[0-9]+"), "invalid expected product version")
    require(matches(commit, r"[0-9a-f]{40}"), "invalid expected full Git SHA")
    short_shas = parse_short_shas(short_sha_args, commit)
    plain_path(root, stat.S_ISDIR)
    require({item.name for item in root.iterdir()} == GROUPS.keys(), "unexpected or missing artifact groups")
    verified = []
    for group in GROUPS:
        verified.extend(check_group(root / group, group, version, commit, short_shas[group]))
    return {"version": version, "commit": commit, "count": len(verified), "files": verified}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("--version", required=True)
    parser.add_argument("--commit", required=True)
    parser.add_argument("--short-sha", action="append", required=True, metavar="GROUP=SHA")
    args = parser.parse_args()
    try:
        summary = verify(args.root, args.version, args.commit, args.short_sha)
    except (OSError, ValueError, RecursionError) as error:
        sys.stderr.write(f"Artifact verification failed: {error}\n")
        return 1
    sys.stdout.write(json.dumps(summary, indent=2) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
