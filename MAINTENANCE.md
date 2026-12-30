# 维护指南 / Maintenance Guide

中文：本仓库是 Deskflow 的本地长期维护分支，不向上游贡献。本文定义分支模型、日常工作流、版本与发布、持续集成和仓库规则。上一次修订：2026-12-30。

English: This repository is a locally maintained long-term fork of Deskflow; it does not contribute upstream. This document defines the branch model, day-to-day workflow, versioning and releases, continuous integration, and repository rules. Last revised: 2026-12-30.

## 1. 目的与决定 / Purpose and Decisions

中文：本仓库按独立维护口径运作（2026-12-30 决定）：代码历史保留；上游更新仍要能吸纳进开发线；对外发布经本仓库完成。

English: This repository operates as an independently maintained fork (decided 2026-12-30): history is preserved; upstream updates are still absorbed into the development line; releases are published from this repository.

## 2. 分支模型 / Branch Model

中文：`master` 只作上游镜像，禁提交；`dev` 是长期开发线；功能分支从 `dev` 切出、完成后合回；`origin` 是唯一推送目标；`upstream` 只拉不推；任何分支都不强推。

English: `master` mirrors upstream only and must not receive commits; `dev` is the long-term line; feature branches are cut from `dev` and merged back; `origin` is the only push target; `upstream` is pull-only; no branch is ever force-pushed.

中文：吸纳上游更新：`git fetch upstream`，`master` 快进到 `upstream/master` 并镜像到 `origin`，然后在 `dev` 上合并 `master`，冲突一次解决。

English: To absorb upstream updates: `git fetch upstream`, fast-forward `master` to `upstream/master` and mirror it to `origin`, then merge `master` into `dev` and resolve conflicts in one pass.

## 3. 日常工作流 / Day-to-day Workflow

中文：功能分支从 `dev` 切出，存活期间与 `dev` 同步一次；完成后普通合并回 `dev`；不 rebase `dev`。

English: Cut feature branches from `dev`, sync them with `dev` once while alive, merge them back into `dev` with a regular merge; never rebase `dev`.

中文：保持同步平滑：不重排、不重格式化上游既有代码；新逻辑放进新文件或新模块；按固定节奏同步上游。

English: Keep syncs smooth: never reflow or reformat existing upstream code; put new logic in new files or modules; sync upstream on a fixed rhythm.

## 4. 版本与发布 / Versioning and Releases

中文：版本号 = 上游基版本＋分叉发布号，发布号由仓库根的 `FORK_RELEASE` 文件给出（例如上游 1.27.0 加发布号 100 得到 1.27.100）。

English: The version is the upstream base version plus a fork release number taken from the `FORK_RELEASE` file at the repository root (upstream 1.27.0 plus release number 100 yields 1.27.100).

中文：打 `v<版本>` 标签触发打包流水线：正式版带完整安装包与 Release；预发布用 prerelease 标记。发布与打标签按仓库所有者 2026-12-30 的授权执行。下载地址一律写「本仓库的 Releases 页面」。

English: A `v<version>` tag triggers the packaging pipeline: releases ship full installers; pre-releases use the prerelease flag. Releases and tags follow the repository owner's authorization dated 2026-12-30. Download locations are referred to only as "the Releases page of this repository".

## 5. 持续集成 / Continuous Integration

中文：按 `.github/workflows/fork-ci.yml` 的目标设计：推送到 `dev` 与 `feature/**` 触发 Fork CI，环节为许可证检查、格式检查、构建与单元测试、打包（Windows x64、Debian x86_64、macOS arm64 三个目标）；推送到 `dev` 另行更新滚动预发布 `dev-preview`；推送 `v` 开头的标签在三个目标通过后自动创建正式 Release（创建前先校验标签与构建版本一致）；打包产物可从 Actions 页面下载；支持手工触发。

English: As designed in `.github/workflows/fork-ci.yml`: pushes to `dev` and `feature/**` trigger Fork CI, running the license check, format check, build and unit tests, and packaging across three targets (Windows x64, Debian x86_64, macOS arm64); a push to `dev` also refreshes the rolling `dev-preview` pre-release; a push of a `v` tag creates the formal Release automatically once the three targets pass (the tag is first verified against the built version); packages are downloadable from the Actions page; manual runs are supported.

中文：按 `.github/workflows/continuous-integration.yml` 的目标设计：上游 CI 对标签的自动触发已移除，仅保留手工触发；macOS 签名公证与 Homebrew 发布跳过。

English: As designed in `.github/workflows/continuous-integration.yml`: the upstream CI's automatic tag trigger has been removed and only manual runs remain; macOS signing/notarization and the Homebrew tap are skipped.

## 6. 分叉专有文件 / Fork-specific Files

中文：MAINTENANCE.md、CONTRIBUTING.md、README.md、AGENTS.md、.github/project-workflow.md 与 .github 的模板只存在于 `dev` 与功能分支，不进入与上游同步的 `master`；与上游同步时的预期冲突限于分叉改过的文件（工作流、MAINTENANCE.md 与 README.md 等说明文档、与版本号相关的根 CMakeLists.txt 与 REUSE.toml）。

English: MAINTENANCE.md, CONTRIBUTING.md, README.md, AGENTS.md, .github/project-workflow.md and the .github templates exist only on `dev` and feature branches and never enter `master` in upstream syncs; expected sync conflicts are limited to files this fork has changed (workflows, documentation such as MAINTENANCE.md and README.md, and the version-related root CMakeLists.txt and REUSE.toml).

## 7. 仓库规则 / Repository Rules

中文：提交信息用中文方括号前缀加范围，八类：`[功能]` `[修复]` `[优化]` `[配置]` `[文档]` `[测试]` `[构建]` `[杂务]`（范围写在括号里，如 `（服务端）`）；不使用英文 conventional commits。合并同步上游用 `[杂务]` 并注明上游提交或日期。

English: Commit messages use a Chinese bracket prefix plus scope, in eight kinds: `[功能]` `[修复]` `[优化]` `[配置]` `[文档]` `[测试]` `[构建]` `[杂务]` (scope in parentheses, e.g. `（服务端）`); English conventional commits are not used. Upstream sync merges use `[杂务]` and note the upstream commit or date.

中文：任何产出（代码注释、提交信息、文档、页面）不得出现工具或模型的身份痕迹，不得出现可指向具体个人的信息；需要指代时用中性说法。引用授权必须带日期：仓库所有者 2026-12-30 授权本项目内的提交、推送、发布与清理。

English: No output (code comments, commit messages, documents, pages) may carry tool or model attribution, nor information pointing to specific individuals; use neutral wording where needed. Authorizations must carry dates: the repository owner authorized commits, pushes, releases and cleanups within this project on 2026-12-30.

中文：新源码文件带 SPDX 版权头，版权行写 `(C) <年份> Deskflow Developers`，许可证为 GPL-2.0-only WITH LicenseRef-OpenSSL-Exception；不适写头的文件在 REUSE.toml 声明。代码风格跟随上游 wiki 的 Code Style 页，格式由根 `.clang-format` 约束。

English: New source files carry an SPDX copyright header with the line `(C) <year> Deskflow Developers`, licensed GPL-2.0-only WITH LicenseRef-OpenSSL-Exception; files where a header is impractical are declared in REUSE.toml. Code style follows the upstream wiki Code Style page; formatting is governed by the root `.clang-format`.

## 8. 文档地图 / Documentation Map

中文：README.md 为入口页；CONTRIBUTING.md 说明问题反馈口径；.github/project-workflow.md 为工作项跟踪规范；docs/ 下五个文件是随安装包分发的最终用户文档；docs/dev/ 为默认关闭的开发者文档；本文与 AGENTS.md 面向在本仓库工作的工具与人员。

English: README.md is the landing page; CONTRIBUTING.md covers issue reporting; .github/project-workflow.md governs work tracking; the five files under docs/ are end-user documents shipped with packages; docs/dev/ holds developer documents behind a default-off option; this file and AGENTS.md address tools and people working in this repository.
