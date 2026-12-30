# Deskflow

中文：Deskflow 是一套自由开源的键盘与鼠标共享软件：用一台电脑的键盘、鼠标和触控板，直接控制旁边的其他电脑，像一台没有视频切换功能的 KVM。默认启用 TLS 加密，支持剪贴板共享，支持 Wayland。

English: Deskflow is a free and open source keyboard and mouse sharing app: control nearby computers with the keyboard, mouse or trackpad of one computer, like a KVM without the video. TLS encryption is enabled by default, with clipboard sharing and Wayland supported.

中文：本分支在共享控制的基础上新增两项能力。反向控制（实验性）：被控电脑把鼠标推到屏幕边缘即可接管服务端，服务端的物理输入随时收回控制。跨电脑传文件（预览版/测试中）：在不同电脑之间直接传输文件。

English: This fork adds two capabilities on top of shared control. Reverse control (experimental): a secondary computer takes over by pushing its pointer against a screen edge; physical input on the server takes control back at once. Cross-computer file transfer (preview, under test): move files directly between computers.

## 下载 / Download

中文：安装包与校验文件请到本仓库的 Releases 页面下载。

English: Packages and checksum files are available on the Releases page of this repository.

## 系统支持 / System support

中文：Windows（x64）与 macOS（Apple 芯片）。服务模式、加密连接与旧版本互通在部分新能力下尚未完整验证。

English: Windows (x64) and macOS (Apple silicon). Service mode, TLS connections and interoperability with older versions are not fully verified for the newer capabilities.

## 最简上手 / Quick start

中文：选一台电脑作服务端，在它的屏幕布局里排好各电脑的位置；其余电脑作客户端，填入服务端地址后连接。反向控制：在服务端的设置里勾选「允许客户端控制本机（实验性）」，默认关闭。该选项在界面上的名称是 Allow clients to control this computer (experimental)。

English: Choose one computer as the server and arrange the computers in its screen layout; the remaining computers act as clients and connect using the server address. Reverse control: on the server, enable "Allow clients to control this computer (experimental)" in its settings; it is off by default.

## 许可证 / License

中文：本软件基于 GPL-2.0-only（带 OpenSSL 例外）授权，详见 LICENSE。

English: This software is licensed GPL-2.0-only (with the OpenSSL exception); see LICENSE.
