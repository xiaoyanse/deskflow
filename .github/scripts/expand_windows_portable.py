#!/usr/bin/env python3
# SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
# SPDX-License-Identifier: MIT

"""Stage a Windows portable ZIP without running a packaged program."""

import argparse
import hashlib
import importlib.util
import os
from pathlib import Path
import re
import stat
import sys
import tempfile
import unicodedata
import zipfile
import zlib


GROUP = "windows-2022-x64"
KIND = "portable-zip"
BLOCK = 1024 * 1024
MAX_ARCHIVE = 256 * BLOCK
MAX_ZIP_READ = 4 * BLOCK
MAX_ENTRY = 192 * BLOCK
MAX_TOTAL = 512 * BLOCK
MAX_ENTRIES = 4096
MAX_PATH = 240
UNSAFE_DOS_ATTRIBUTES = 0x0008 | 0x0040 | 0x0400
DOS_RESERVED = r"(?i:con|prn|aux|nul|conin\$|conout\$|com[0-9¹²³]|lpt[0-9¹²³])"


def load_collector():
    source = Path(__file__).resolve().with_name("collect_release_artifacts.py")
    spec = importlib.util.spec_from_file_location("portable_zip_collector", source)
    if not source.is_file() or spec is None or spec.loader is None:
        raise SystemExit("Portable ZIP expansion requires the adjacent collect_release_artifacts.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


collector = load_collector()
rules = collector.rules


class BoundedZipReads:
    """Bound each read, including zipfile's eager central-directory read."""

    def __init__(self, source, size):
        self.source = source
        self.size = size

    def seek(self, offset, whence=0):
        return self.source.seek(offset, whence)

    def tell(self):
        return self.source.tell()

    def seekable(self):
        return True

    def read(self, length=-1):
        if length < 0:
            length = max(0, self.size - self.tell())
        rules.require(length <= MAX_ZIP_READ, "ZIP reader exceeded its per-read limit")
        return self.source.read(length)


def unique_zip(packages):
    files = list(packages.iterdir())
    rules.require(len(files) == 1 and rules.matches(files[0].name, rules.NAMES[KIND]),
                  "expected exactly one Windows portable ZIP and no other entries")
    return collector.canonical(files[0], stat.S_ISREG)


def verify_source(source, sha256):
    size = os.fstat(source.fileno()).st_size
    rules.require(0 < size <= MAX_ARCHIVE, "portable ZIP is empty or exceeds the archive size limit")
    offset, magic = rules.MAGIC[KIND]
    source.seek(offset)
    rules.require(source.read(len(magic)) == magic, "invalid portable ZIP header")
    source.seek(0)
    rules.require(hashlib.file_digest(source, "sha256").hexdigest() == sha256, "portable ZIP SHA-256 mismatch")
    source.seek(0)
    return size


def safe_parts(info):
    name = info.filename
    rules.require(len(name) <= MAX_PATH and name == info.orig_filename, "unsafe or normalized ZIP name")
    if info.is_dir():
        name = name.removesuffix("/")
    parts = tuple(name.split("/"))
    for part in parts:
        stem = part.partition(".")[0].rstrip(" ")
        rules.require(part not in ("", ".", "..") and part == part.rstrip(" .")
                      and not re.search(r'[\x00-\x1f\x7f<>:"\\|?*~]', part)
                      and not rules.matches(stem, DOS_RESERVED), "unsafe Windows ZIP path")
    return parts


def check_entry(info):
    rules.require(info.create_system in (0, 3, 10), "unsupported ZIP attribute origin")
    rules.require(not info.external_attr & UNSAFE_DOS_ATTRIBUTES, "ZIP reparse, device or volume attribute refused")
    expected = stat.S_IFDIR if info.is_dir() else stat.S_IFREG
    mode = info.external_attr >> 16
    rules.require(stat.S_IFMT(mode) in (0, expected), "ZIP link, special entry or mismatched type refused")
    rules.require(info.is_dir() or not (info.external_attr & 0x0010), "ZIP directory attribute conflicts with filename")
    rules.require(not info.flag_bits & 0x41 and info.compress_type in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED),
                  "encrypted or unsupported ZIP compression")
    rules.require(0 <= info.file_size <= MAX_ENTRY and (not info.is_dir() or info.file_size == 0),
                  "ZIP member exceeds its size limit or directory has data")
    return safe_parts(info)


def validate_inventory(archive):
    infos = archive.infolist()
    rules.require(0 < len(infos) <= MAX_ENTRIES, "ZIP member count is empty or exceeds the limit")
    entries, spellings = {}, {}
    total = 0
    for info in infos:
        parts = check_entry(info)
        rules.require(parts not in entries, "duplicate ZIP path")
        for index in range(1, len(parts) + 1):
            prefix = parts[:index]
            normalized = tuple(unicodedata.normalize("NFC", part).casefold() for part in prefix)
            rules.require(spellings.setdefault(normalized, prefix) == prefix, "ZIP path spelling conflict")
        total += info.file_size
        rules.require(total <= MAX_TOTAL, "ZIP payload exceeds the total expanded size limit")
        entries[parts] = info
    for parts in entries:
        for index in range(1, len(parts)):
            ancestor = entries.get(parts[:index])
            rules.require(ancestor is None or ancestor.is_dir(), "ZIP file conflicts with an ancestor path")
    return entries


def strip_wrapper(entries, stem):
    payload = {}
    for parts, info in entries.items():
        rules.require(parts[0] == stem, "ZIP member is outside the exact filename-stem wrapper")
        relative = parts[1:]
        rules.require(bool(relative) or info.is_dir(), "ZIP wrapper must be a directory, not a file")
        payload[relative] = info
    expected = collector.CORE_PATHS[GROUP].parts
    matches = [parts for parts in payload if parts and parts[-1].casefold() == expected[-1].casefold()]
    rules.require(matches == [expected], "ZIP must contain one exact wrapped deskflow-core.exe, with no other same-name entry")
    core = payload[expected]
    rules.require(not core.is_dir() and core.file_size > 0, "ZIP wrapped deskflow-core.exe must be a non-empty regular file")
    return payload


def write_entry(archive, info, output):
    written = 0
    with archive.open(info) as source, output.open("xb") as target:
        for block in iter(lambda: source.read(BLOCK), b""):
            written += len(block)
            rules.require(written <= info.file_size, "ZIP member exceeded its declared size")
            target.write(block)
    rules.require(written == info.file_size, "ZIP member size differs from its declaration")


def stage_files(archive, entries, stage):
    for parts, info in entries.items():
        output = stage.joinpath(*parts)
        if info.is_dir():
            # Opening the directory entry also lets zipfile verify its local header.
            with archive.open(info) as directory_entry:
                rules.require(not directory_entry.read(1), "unexpected ZIP directory data")
            output.mkdir(parents=True, exist_ok=True, mode=0o700)
        else:
            output.parent.mkdir(parents=True, exist_ok=True, mode=0o700)
            write_entry(archive, info, output)


def expand_open_zip(source, package, payloads, size, sha256):
    with zipfile.ZipFile(BoundedZipReads(source, size), "r") as archive:
        entries = strip_wrapper(validate_inventory(archive), package.stem)
        with tempfile.TemporaryDirectory(prefix="zip-stage-", dir=payloads) as temporary:
            stage = Path(temporary) / "payload"
            stage.mkdir(mode=0o700)
            stage_files(archive, entries, stage)
            # Check the named source again before making the staged payload visible.
            rules.require(unique_zip(package.parent) == package, "portable ZIP inventory changed during staging")
            rules.check_file(package, KIND, size, sha256)
            collector.canonical(stage / collector.CORE_PATHS[GROUP], stat.S_ISREG)
            rules.require(set(payloads.iterdir()) == {stage.parent}, "portable ZIP destination changed during staging")
            destination = payloads / package.name
            rules.require(not destination.exists() and not destination.is_symlink(), "ZIP payload destination already exists")
            stage.rename(destination)
    return destination


def expand(packages, payloads, sha256):
    rules.require(rules.matches(sha256, r"[0-9a-f]{64}"), "expected an independent lowercase portable ZIP SHA-256")
    packages, payloads = collector.check_roots(packages, payloads)
    rules.require(not any(payloads.iterdir()), "portable ZIP expansion requires an empty destination root")
    package = unique_zip(packages)
    with package.open("rb") as source:
        size = verify_source(source, sha256)
        return expand_open_zip(source, package, payloads, size, sha256)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--packages", type=Path, required=True)
    parser.add_argument("--payloads", type=Path, required=True)
    parser.add_argument("--sha256", required=True)
    try:
        result = expand(**vars(parser.parse_args(argv)))
    except (OSError, ValueError, EOFError, zipfile.BadZipFile, RuntimeError, zlib.error) as error:
        sys.stderr.write(f"Portable ZIP expansion failed: {str(error)[:512]}\n")
        return 1
    sys.stdout.write(str(result) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
