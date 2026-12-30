# 工具工作守则 / Working Rules for Tools

中文：在本仓库工作的工具与人，先读 [MAINTENANCE.md](MAINTENANCE.md)；它定义分支模型、远端与工作流。

English: Tools and people working in this repository read [MAINTENANCE.md](MAINTENANCE.md) first; it defines the branch model, remotes and workflow.

中文：功能分支从 `dev` 切出；`master` 只作上游镜像，禁提交；`origin` 是唯一推送目标；`upstream` 只拉不推；任何地方都不强推。

English: Cut feature branches from `dev`; `master` mirrors upstream only and takes no commits; `origin` is the only push target; `upstream` is pull-only; never force-push anywhere.

中文：不重排或重格式化上游既有代码；新源码文件带 SPDX 版权头（见 MAINTENANCE.md 第 7 节）；不安装未被要求的依赖。

English: Never reflow or reformat existing upstream code; new source files carry an SPDX copyright header (see MAINTENANCE.md §7); do not install dependencies that were not requested.

中文：提交信息用中文方括号前缀加范围（八类，见 MAINTENANCE.md 第 7 节）；提交信息与任何产出不得含工具或模型署名痕迹，不得含可指向具体个人的信息。

English: Commit messages use a Chinese bracket prefix plus scope (eight kinds, see MAINTENANCE.md §7); commit messages and any output must not carry tool or model attribution, nor information pointing to specific individuals.

中文：合并请求与议题的处理由仓库所有者另行决定。

English: How merge requests and issues are handled is decided separately by the repository owner.

中文：引用授权必须带日期：仓库所有者 2026-12-30 授权本项目内的提交、推送、发布与清理。

English: Authorizations must carry dates: the repository owner authorized commits, pushes, releases and cleanups within this project on 2026-12-30.
