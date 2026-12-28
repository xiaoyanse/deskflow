# Contributing to this fork

This repository is a locally maintained fork of
[Deskflow](https://github.com/deskflow/deskflow). It does not contribute
upstream. Work here follows the fork's own maintenance rules.

## Read first

- [MAINTENANCE.md](MAINTENANCE.md): branch model, remotes, day-to-day
  workflow, upstream sync rules, and this repository's own rules.
- [.github/project-workflow.md](.github/project-workflow.md): the project
  development workflow specification (versioned) that governs how work items
  are tracked and verified.

## Branches

- The default working branch is `dev`: the fork's long-term line
  (upstream mainline plus the fork's own changes).
- The repository default branch `master` is only a read-only mirror of the
  upstream mainline. Never commit to it.

## Tracking work

- The fork's Project board is the single place where dynamic progress is
  recorded.
- Create one Issue per independently acceptable piece of work.
- Issues are not assigned to individuals.

## Verification

Verification runs on this repository's GitHub Actions; no local build
environment is required. See [MAINTENANCE.md](MAINTENANCE.md) for the CI
entry points.

## Public scope

The repository and its Issues are public. Never put customer data or
credentials in Issues, attachments, or CI logs.

## Authorization

Commits and pushes require the repository owner's consent.

## Fork exception

Do not create or edit Pull Requests, Issues, or comments on the upstream
repository. This fork maintains its own line locally.

## Local entry file

`CLAUDE.md` is a local entry file for tools and is not committed (it is
excluded by the upstream `.gitignore`). In a fresh clone, create it manually
with the single line `@AGENTS.md`.
