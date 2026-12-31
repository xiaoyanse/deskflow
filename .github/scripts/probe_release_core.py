#!/usr/bin/env python3
# SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
# SPDX-License-Identifier: MIT

"""Capture a non-interactive version transcript from already verified package payloads."""

import argparse
from dataclasses import dataclass
import hashlib
import importlib.util
import json
import os
from pathlib import Path
import platform
import stat
import subprocess
import sys


def load_collector():
    source = Path(__file__).resolve().with_name("collect_release_artifacts.py")
    spec = importlib.util.spec_from_file_location("release_artifact_collector", source)
    if not source.is_file() or spec is None or spec.loader is None:
        raise SystemExit("Core probe requires the adjacent collect_release_artifacts.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


collector = load_collector()
rules = collector.rules
HOSTS = {"windows-2022-x64": ("Windows", {"amd64", "x86_64"}),
         "debian-x86_64": ("Linux", {"x86_64"}), "macos-arm64": ("Darwin", {"arm64", "aarch64"})}
QT_DIRS = {"QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH"}
RUNTIME_VARS = {"Windows": QT_DIRS | {"PATH"}, "Linux": QT_DIRS | {"LD_LIBRARY_PATH"},
                "Darwin": QT_DIRS | {"DYLD_LIBRARY_PATH"}}
TIMEOUT_SECONDS = 5
TRANSCRIPT_LIMIT = 65536
DIAGNOSTIC_LIMIT = 512


@dataclass(frozen=True)
class Target:
    kind: str
    artifact: Path
    root: Path
    core: Path


class ProbeFailure(Exception):
    def __init__(self, reason, exit_code=None, stdout=b"", stderr=b""):
        super().__init__(reason)
        self.exit_code = exit_code
        self.stdout = stdout
        self.stderr = stderr


def runtime_settings(items, targets, host):
    paths = {kind: {} for kind in targets}
    for item in items:
        prefix, separator, value = item.partition("=")
        kind, delimiter, key = prefix.partition(":")
        rules.require(separator and delimiter and value and kind in paths and key in RUNTIME_VARS[host],
                      "invalid runtime rule; expected a permitted KIND:VARIABLE=ABSOLUTE_DIRECTORY")
        rules.require(os.pathsep not in value, "runtime rule must name one directory")
        path = Path(value)
        rules.require(path.is_relative_to(targets[kind].root), "runtime directory must be inside its own payload")
        path = collector.canonical(path, stat.S_ISDIR)
        values = paths[kind].setdefault(key, [])
        rules.require(str(path) not in values, "duplicate runtime directory")
        values.append(str(path))
    return {kind: {key: os.pathsep.join(values) for key, values in entries.items()}
            for kind, entries in paths.items()}


def system_environment(host):
    env = {"QT_QPA_PLATFORM": "offscreen", "LC_ALL": "C"}
    if host == "Windows":
        root = os.environ.get("SystemRoot")
        rules.require(bool(root), "Windows SystemRoot is missing")
        env["SystemRoot"] = str(collector.canonical(Path(root), stat.S_ISDIR))
    return env


def plan(packages, payloads, group):
    targets = {}
    for kind, artifact in collector.classify_packages(packages, group).items():
        root = collector.canonical(payloads / artifact.name, stat.S_ISDIR)
        core = collector.canonical(root / collector.CORE_PATHS[group], stat.S_ISREG)
        targets[kind] = Target(kind, artifact, root, core)
    return {kind: targets[kind] for kind in rules.GROUPS[group]}


def snapshot(target):
    path = collector.canonical(target.artifact, stat.S_ISREG)
    with path.open("rb") as source:
        size = os.fstat(source.fileno()).st_size
        offset, magic = rules.MAGIC[target.kind]
        start = offset if offset >= 0 else size + offset
        rules.require(start >= 0 and size > 0, f"{path.name}: invalid package format or size")
        source.seek(start)
        rules.require(source.read(len(magic)) == magic, f"{path.name}: invalid package format")
        source.seek(0)
        digest = hashlib.file_digest(source, "sha256").hexdigest()
    return size, digest


def run_core(core, env, host):
    collector.canonical(core, stat.S_ISREG)
    flags = subprocess.CREATE_NO_WINDOW if host == "Windows" else 0
    try:
        return subprocess.run([str(core), "--version"], cwd=core.parent, env=env,
                              stdin=subprocess.DEVNULL, capture_output=True, shell=False,
                              check=False, timeout=TIMEOUT_SECONDS, creationflags=flags)
    except subprocess.TimeoutExpired as error:
        raise ProbeFailure("core --version timed out", stdout=error.stdout or b"",
                           stderr=error.stderr or b"") from error


def validate_result(result, target, group, version, short_sha):
    output = result.stdout
    try:
        rules.require(len(output) <= TRANSCRIPT_LIMIT, "core stdout exceeded the transcript limit")
        line, newline, _ = output.partition(b"\n")
        rules.require(bool(newline), "core did not write a complete stdout first line")
        core = {"exit_code": result.returncode, "first_line": line.removesuffix(b"\r").decode("utf-8")}
        rules.check_core(core, group, version, short_sha, target.artifact.name)
    except ValueError as error:
        raise ProbeFailure(str(error), result.returncode, result.stdout, result.stderr) from error


def write_new(path, content):
    with path.open("xb") as stream:
        stream.write(content)


def encode_json(value):
    return (json.dumps(value, indent=2) + "\n").encode("utf-8")


def failure_record(evidence, target, error):
    def preview(value):
        return value[:DIAGNOSTIC_LIMIT].decode("utf-8", errors="replace")

    write_new(evidence / f"{target.artifact.name}.failure.json", encode_json({
        "artifact": target.artifact.name, "error": str(error)[:DIAGNOSTIC_LIMIT],
        "exit_code": getattr(error, "exit_code", None),
        "stdout_prefix": preview(getattr(error, "stdout", b"")),
        "stderr_prefix": preview(getattr(error, "stderr", b"")),
    }))


def probe_target(target, evidence, env, host, group, version, commit, short_sha):
    size, digest = snapshot(target)
    result = run_core(target.core, env, host)
    validate_result(result, target, group, version, short_sha)
    transcript = evidence / f"{target.artifact.name}.stdout"
    receipt = {"artifact": str(target.artifact), "commit": commit, "size": size, "sha256": digest,
               "argv": [str(target.core), "--version"], "stdout": str(transcript), "exit_code": result.returncode}
    return (target, receipt, result.stdout, result.stderr)


def probe(packages, evidence, payloads, group, version, commit, short_sha, runtime):
    host, architectures = HOSTS[group]
    rules.require(platform.system() == host and platform.machine().lower() in architectures,
                  "release group does not match the local operating system and architecture")
    rules.require(rules.matches(version, r"[0-9]+\.[0-9]+\.[0-9]+"), "invalid expected product version")
    rules.require(rules.matches(commit, r"[0-9a-f]{40}"), "invalid expected full Git SHA")
    rules.require(rules.matches(short_sha, r"[0-9a-f]{8,40}") and commit.startswith(short_sha),
                  "invalid expected runner short SHA")
    packages, evidence, payloads = collector.check_roots(packages, evidence, payloads)
    rules.require(not any(evidence.iterdir()), "probe requires a fresh, empty evidence directory")
    targets = plan(packages, payloads, group)
    runtime_by_kind = runtime_settings(runtime, targets, host)
    base_env = system_environment(host)
    captures = []
    for kind, target in targets.items():
        try:
            captures.append(probe_target(target, evidence, base_env | runtime_by_kind[kind], host,
                                         group, version, commit, short_sha))
        except (OSError, ValueError, ProbeFailure) as error:
            failure_record(evidence, target, error)
            raise
    rules.require(set(collector.classify_packages(packages, group).values()) == {t.artifact for t in targets.values()},
                  "package inventory changed during probe")
    for target, receipt, stdout, stderr in captures:
        try:
            rules.check_file(target.artifact, target.kind, receipt["size"], receipt["sha256"])
        except (OSError, ValueError) as error:
            failure_record(evidence, target, ProbeFailure(str(error), receipt["exit_code"], stdout, stderr))
            raise
    for target, receipt, stdout, _ in captures:
        write_new(evidence / f"{target.artifact.name}.stdout", stdout)
        write_new(evidence / f"{target.artifact.name}.json", encode_json(receipt))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("packages", "evidence", "payloads"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    parser.add_argument("--group", choices=rules.GROUPS, required=True)
    parser.add_argument("--version", required=True)
    parser.add_argument("--commit", required=True)
    parser.add_argument("--short-sha", required=True)
    parser.add_argument("--runtime", action="append", default=[], metavar="KIND:VARIABLE=ABSOLUTE_DIRECTORY")
    try:
        probe(**vars(parser.parse_args()))
    except (OSError, ValueError, ProbeFailure) as error:
        sys.stderr.write(f"Core version probe failed: {str(error)[:DIAGNOSTIC_LIMIT]}\n")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
