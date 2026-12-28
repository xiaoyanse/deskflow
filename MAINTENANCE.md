# Fork Maintenance Guide

This repository is a fork of [Deskflow](https://github.com/deskflow/deskflow).
This guide defines how the fork is maintained: as a locally maintained
long-term line, not as a contribution channel to the upstream project. It is
written for both humans and tools working in this repository; `AGENTS.md`
points tools here.

## 1. Purpose and Decisions

Decisions below were made on 2026-12-29.

- **Goal**: maintain a long-term, locally owned line based on Deskflow.
  Contributing changes back to upstream is out of scope. The fork must stay
  able to absorb the latest upstream updates at any time.
- **Branch model**:
  - `master` follows `upstream/master` only. It is a read-only mirror:
    never commit to it.
  - `dev` is the fork's long-term line: upstream mainline plus the fork's
    own changes.
  - `feature/<topic>` branches are cut from `dev` and merged back into
    `dev` when done.
- **Remotes**:
  - `origin` = the fork on GitHub: the backup and collaboration location
    for `dev`. All pushes go here and nowhere else.
  - `upstream` = the official repository. Pull only, never push.

## 2. Day-to-day Workflow

Replace `<fork-url>` with this fork's clone URL.

### First-time remote setup

```sh
git remote rename origin upstream
git remote add origin <fork-url>
git fetch origin
git branch --set-upstream-to=upstream/master master
```

### Feature branches

```sh
# start a feature branch from the fork's line
git switch -c feature/<topic> dev

# absorb the latest dev changes while working
git merge dev

# when done, merge back into dev
git switch dev
git merge feature/<topic>
```

### Syncing upstream updates

```sh
git fetch upstream
git switch master
git merge --ff-only upstream/master
git push origin master   # keep the fork's read-only mirror in sync with upstream
git switch dev
git merge -m "[杂务] sync upstream <upstream-sha-or-date>" master
```

Conflicts are resolved here, on `dev`, in one pass. Then build and test;
push `dev` only after they pass:

```sh
git push origin dev
```

### Keeping syncs smooth

- Keep own changes small and focused.
- Never reflow or reformat upstream's existing code; wholesale reformatting
  makes every future sync conflict.
- Put new logic in new files or new modules where possible.
- Sync on a fixed rhythm (upstream releases or weekly).
- `dev` is merge-only: never rebase it. Never force-push.
- While a feature branch is alive, sync it with `dev` once; never point
  individual feature branches at upstream.

### Releases

Tag from `dev`, using the fork's own tag prefix `<prefix>` so fork tags stay
distinguishable from official ones:

```sh
git tag <prefix><version> dev
```

### Fork-specific files

`MAINTENANCE.md` and the fork-specific section appended to `AGENTS.md` exist
only on `dev` and on feature branches cut from it; they are never part of a
sync into `master`. `CLAUDE.md` is a local entry file and is not committed:
the upstream `.gitignore` excludes it, so every freshly cloned working copy
must create it manually, containing the single line `@AGENTS.md`.

## 3. This Repository's Own Rules

- **Commit messages** carry a Chinese bracket type prefix; the type is one
  of `[功能]` `[修复]` `[优化]` `[配置]` `[文档]` `[测试]` `[构建]`
  `[杂务]`, followed by the scope in parentheses. Ordinary commits never carry a
  version number. Merge commits that sync upstream use `[杂务]` and note
  the upstream commit or date synced to.
- **Identity**: outputs (code comments, commit messages, documents) must not
  contain names or information pointing to specific individuals; use neutral
  wording where attribution is needed. No AI tool attribution or co-author
  trailers.
- **Code style** follows the upstream style so diffs stay clean and syncs
  conflict rarely: see the official wiki
  [Code Style](https://github.com/deskflow/deskflow/wiki/Code-Style) page;
  formatting is governed by the repository-root `.clang-format`.
- **License**: GPL-2.0-only WITH LicenseRef-OpenSSL-exception. Internal use
  is unrestricted; distributing the modified program to others requires
  releasing the source of the modifications under the same license. New
  source files need an SPDX copyright header; use
  `(C) <YEAR> Deskflow Developers` as the copyright holder line. The
  upstream license check is part of the build: missing headers fail the
  build. Files where a comment header is impractical are declared in
  `REUSE.toml`.
- **Boundaries**: never push to `upstream`; never create or edit Pull
  Requests, Issues, or comments on the official repository (explicit rule
  in the upstream repository's root `AGENTS.md`; honored even though this
  fork does not contribute upstream).
- **This fork is a public repository** (forks of a public repository cannot
  be made private): anything pushed here is publicly visible.
- **Authorization**: commits and pushes require the repository owner's
  approval. Do not install dependencies that were not requested.

## 4. Open Items

- Local build and test commands have **not been verified** in this working
  copy yet. Until the first successful local build, refer to the official
  wiki [Building](https://github.com/deskflow/deskflow/wiki/Building) page;
  replace this section with verified commands afterwards.
