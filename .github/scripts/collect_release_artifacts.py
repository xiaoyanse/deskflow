#!/usr/bin/env python3
# SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
# SPDX-License-Identifier: MIT

"""Convert already captured runner receipts to one verified platform manifest."""

import argparse
import importlib.util
import json
from pathlib import Path
import stat
import sys


def load_rules():
    source = Path(__file__).resolve().with_name("verify_release_artifacts.py")
    spec = importlib.util.spec_from_file_location("release_artifact_rules", source)
    if not source.is_file() or spec is None or spec.loader is None:
        raise SystemExit("Artifact collection requires the adjacent verify_release_artifacts.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


rules = load_rules()
CORE_PATHS = rules.CORE_PATHS


def canonical(path, mode):
    rules.require(path.is_absolute() and ".." not in path.parts, "expected an absolute path without traversal")
    rules.plain_path(path, mode)
    rules.require(path == path.resolve(strict=True), f"{path.name}: path crosses a link or redirects")
    return path


def check_roots(*paths):
    roots = tuple(canonical(path, stat.S_ISDIR) for path in paths)
    for index, root in enumerate(roots):
        for earlier in roots[:index]:
            rules.require(not (root.is_relative_to(earlier) or earlier.is_relative_to(root)),
                          "package, evidence and payload roots must be disjoint")
    return roots


def match_recorded_path(value, expected, mode):
    rules.require(isinstance(value, str) and Path(value) == expected,
                  f"{expected.name}: recorded path differs from the bound absolute path")
    canonical(expected, mode)


def load_receipt(path):
    canonical(path, stat.S_ISREG)
    with path.open("rb") as stream:
        data = stream.read(rules.MAX_MANIFEST_BYTES + 1)
    rules.require(len(data) <= rules.MAX_MANIFEST_BYTES, "runner receipt exceeds size limit")
    receipt = json.loads(data.decode("utf-8"), object_pairs_hook=rules.unique_pairs)
    return rules.fields(receipt, ("artifact", "commit", "size", "sha256", "argv", "stdout", "exit_code"), path.name)


def read_first_line(path):
    with path.open("rb") as stream:
        line = stream.readline(rules.MAX_MANIFEST_BYTES + 1)
    rules.require(len(line) <= rules.MAX_MANIFEST_BYTES and line.endswith(b"\n"),
                  "runner transcript is missing a complete stdout first line")
    return line.removesuffix(b"\n").removesuffix(b"\r").decode("utf-8")


def classify_packages(directory, group):
    packages = {}
    for path in directory.iterdir():
        kinds = [kind for kind in rules.GROUPS[group] if rules.matches(path.name, rules.NAMES[kind])]
        rules.require(len(kinds) == 1, f"{group}: unexpected file or artifact type")
        kind = kinds[0]
        rules.require(kind not in packages, f"{group}: duplicate artifact type")
        packages[kind] = canonical(path, stat.S_ISREG)
    rules.require(packages.keys() == set(rules.GROUPS[group]), f"{group}: missing artifact type")
    return packages


def collect_file(kind, path, evidence, payloads, group, version, commit, short_sha):
    name = path.name
    receipt = load_receipt(evidence / f"{name}.json")
    match_recorded_path(receipt["artifact"], path, stat.S_ISREG)
    rules.require(receipt["commit"] == commit, f"{name}: runner receipt does not match the full SHA")
    size, digest = receipt["size"], receipt["sha256"]
    rules.require(type(size) is int and size > 0, f"{name}: invalid pre-probe artifact size")
    rules.require(rules.matches(digest, r"[0-9a-f]{64}"), f"{name}: invalid pre-probe SHA-256")

    argv = receipt["argv"]
    rules.require(isinstance(argv, list) and len(argv) == 2 and argv[1] == "--version",
                  f"{name}: expected an absolute core path followed by --version")
    payload_root = canonical(payloads / name, stat.S_ISDIR)
    match_recorded_path(argv[0], payload_root / CORE_PATHS[group], stat.S_ISREG)
    transcript = evidence / f"{name}.stdout"
    match_recorded_path(receipt["stdout"], transcript, stat.S_ISREG)
    core = {"exit_code": receipt["exit_code"], "first_line": read_first_line(transcript)}
    rules.check_core(core, group, version, short_sha, name)
    rules.check_file(path, kind, size, digest)
    return {"name": name, "type": kind, "size": size, "sha256": digest, "core": core}


def collect(packages, evidence, payloads, group, version, commit, short_sha):
    rules.require(rules.matches(version, r"[0-9]+\.[0-9]+\.[0-9]+"), "invalid expected product version")
    rules.require(rules.matches(commit, r"[0-9a-f]{40}"), "invalid expected full Git SHA")
    rules.require(rules.matches(short_sha, r"[0-9a-f]{8,40}") and commit.startswith(short_sha),
                  "invalid expected runner short SHA")
    packages, evidence, payloads = check_roots(packages, evidence, payloads)
    by_kind = classify_packages(packages, group)
    expected = {f"{path.name}.{ext}" for path in by_kind.values() for ext in ("json", "stdout")}
    rules.require({item.name for item in evidence.iterdir()} == expected, "extra or missing runner evidence")
    entries = [collect_file(kind, by_kind[kind], evidence, payloads, group, version, commit, short_sha)
               for kind in rules.GROUPS[group]]
    return {"group": group, "commit": commit, "files": entries}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--packages", type=Path, required=True)
    parser.add_argument("--evidence", type=Path, required=True)
    parser.add_argument("--payloads", type=Path, required=True)
    parser.add_argument("--group", choices=rules.GROUPS, required=True)
    parser.add_argument("--version", required=True)
    parser.add_argument("--commit", required=True)
    parser.add_argument("--short-sha", required=True)
    try:
        manifest = collect(**vars(parser.parse_args()))
    except (OSError, ValueError, RecursionError) as error:
        sys.stderr.write(f"Artifact collection failed: {error}\n")
        return 1
    sys.stdout.write(json.dumps(manifest, indent=2) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
