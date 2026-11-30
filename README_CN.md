<div align="center">

<p>
  <a href="README.md">English</a> · <b>简体中文</b>
</p>

<img src="resources/icons/unisic.svg" width="160" height="160" alt="Unisic" />

# Unisic

### 大多数截图工具止步于一张截图。<br />Unisic 是截图之后应该发生的一切。

在按下快门前就在选区上标注 · 在编辑器中打磨 · 把同一区域录成 GIF 或视频 · 从像素中读出文字 · 粘贴链接。在 Wayland 上静默运行，零遥测。

**[unisic.app](https://unisic.app)** · **[文档](https://unisic.app/docs)** · **[Discord](https://discord.gg/U2Eyw6xQBz)**

[![下载最新版本](https://img.shields.io/badge/Download_Latest_Release-C8ACD6?style=for-the-badge&logo=linux&logoColor=17153B)](https://github.com/unisic/unisic/releases/latest)

<p>
  <img alt="Linux Wayland 和 X11" src="https://img.shields.io/badge/Linux-Wayland_%2B_X11-000?style=for-the-badge&color=433D8B">
  <a href="https://github.com/unisic/unisic/releases/latest"><img alt="最新版本" src="https://img.shields.io/github/v/release/unisic/unisic?include_prereleases&style=for-the-badge&label=release&color=433D8B"></a>
  <a href="https://github.com/unisic/unisic/releases"><img alt="下载量" src="https://img.shields.io/github/downloads/unisic/unisic/total?style=for-the-badge&color=433D8B"></a>
  <img alt="许可证" src="https://img.shields.io/badge/license-GPLv3-000?style=for-the-badge&color=433D8B">
  <a href="https://discord.gg/U2Eyw6xQBz"><img alt="Discord" src="https://img.shields.io/badge/Discord-join-000?style=for-the-badge&logo=discord&logoColor=C8ACD6&color=433D8B"></a>
</p>

[![ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/unisic)

<br />

<img src="docs/screenshots/editor.png" width="99%" alt="Unisic 截图后编辑器" />
<img src="docs/screenshots/capture.png" width="49%" alt="Unisic 截图页面" />
<img src="docs/screenshots/record.png" width="49%" alt="Unisic 屏幕录制页面" />
<img src="docs/screenshots/history.png" width="49%" alt="Unisic 历史记录页面" />
<img src="docs/screenshots/edit.png" width="49%" alt="Unisic 编辑页面" />

</div>

> 本文是英文 [README.md](README.md) 的简体中文版本。两者内容不一致时，以英文版为准。

## 一行命令安装

```sh
curl -fsSL https://unisic.app/install.sh | bash
```

会打开一个方向键菜单。推荐项会把可自动更新的 AppImage 安装到 `~/.local`，无需密码，无需编译。另一项安装发行版包（`.deb`、Fedora `.rpm`、Arch `.pkg.tar.zst`、openSUSE 仓库），会要求输入密码。同一个菜单可以更新、卸载、安装旧版本，并切换自动更新。每个下载都会对照随版本发布的 SHA-256 校验，不匹配的文件会被删除而不是安装。

运行前先读脚本：

```sh
curl -fsSLO https://unisic.app/install.sh
less install.sh && bash install.sh
```

手动安装：从**[最新版本](https://github.com/unisic/unisic/releases/latest)**获取 **AppImage** 或原生包。下载后请用 `sudo dnf install ./unisic-*.fedora.x86_64.rpm` 或 `sudo apt install ./unisic_*_amd64.deb` 安装，以便解析依赖。Windows 11 从同一页面获取 `unisic-<version>-windows-x64-experimental-setup.exe` 或 `Unisic-<version>-windows-x86_64-experimental.zip`（见下文 Windows 一节）。Fedora COPR、Debian/Ubuntu、openSUSE、Arch 和 Nix 的仓库片段：**[unisic.app → 下载](https://unisic.app/#download)** 或[安装文档](https://unisic.app/docs/installation)。

## 按一个快捷键，开始

| 按键 | 说明 |
| --- | --- |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>1</kbd> | 截取整个屏幕 |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>2</kbd> | 截取一个区域 |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>3</kbd> | 截取当前窗口 |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>G</kbd> | 录制 GIF（区域） |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>R</kbd> | 录制视频（区域） |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>T</kbd> | OCR（文字识别），复制区域中的文字 |
| <kbd>Ctrl</kbd> + <kbd>Esc</kbd> | 停止录制（固定应急键） |

每个快捷键都能在**设置 → 快捷键**中重新绑定。同样的动作也能从命令行运行（`unisic --region | --fullscreen | --window | --scroll | --gif`，见 `unisic --help`；bash 和 zsh 会在 Tab 时补全选项），这也是合成器快捷键应该调用它的方式。文档：[完整 CLI](https://unisic.app/docs/configuration#command-line-interface)、[文件位置](https://unisic.app/docs/configuration#file-locations)、[wlroots 配置](https://unisic.app/docs/compositors)。

## 它能做什么

- **截图** - 跨显示器截取整个屏幕、按名称截取一块显示器、带实时尺寸的交互式区域、当前窗口，或比屏幕更长的页面滚动截图；可选延迟和光标。
- **拍摄前标注** - 选区遮罩本身就是画布：箭头、形状、文字、模糊和编号步骤，按 <kbd>Enter</kbd> 时合成到裁剪图中。
- **拍摄后编辑** - 高亮、马赛克、橡皮擦、放大镜、聚光灯、标注气泡、裁剪、裁掉一条、贴纸（鼠标指针、emoji 或文件图片）、旋转、翻转、调整大小、移除背景（在本机运行，模型从设置中下载一次）、撤销/重做和视图缩放，然后打印。
- **录制** - 区域、全屏或窗口录成 GIF、MP4 或 WebM，可选系统和麦克风音频。
- **读取像素** - 对任意区域做 OCR 或扫描二维码/条码，并复制结果。同一套 OCR 也在选区遮罩的工具栏（复制文本），旁边就是翻译，编辑器里还有带标签的 OCR（文字识别）按钮，不必先截图就能读。PP-OCRv6 的 Tiny 模型已内置，所以全新安装即可用 PaddleOCR 读中文和拉丁文字；设置里的 Small（31 MB）增加日语和更高准确率，八个 8-13 MB 的 PP-OCRv5 模型增加韩语、阿拉伯语、西里尔文、泰语、天城文、泰米尔文、泰卢固文和希腊文。Tesseract 仍为其他语言内置。所有渠道的 OCR 都使用内置模型，Windows 预览版也一样；它需要的 ONNX Runtime 在 Flatpak、AppImage、便携压缩包以及 Windows 的 zip 和安装器中自带，系统没有时从设置下载一次（11 MB）。结果窗口会把未改动的截图放在可选文字旁边，带“复制全部”按钮和可点击的行框；图片本身可以按截图原始分辨率保存、复制或在编辑器中打开，并支持缩放、平移和记住位置的分隔条。
- **翻译它** - OCR 结果窗口可以用任何兼容 OpenAI 的服务翻译文字，包括本地 Ollama，并可在不离开窗口的情况下切换目标语言。结果窗口、遮罩上的翻译 chip 和编辑器的翻译按钮走同一条路径。译文可以逐行覆盖在图片上，颜色取自对应行；服务没有逐行回答时则留在文本面板中，原图不受影响。第一次向非本地服务发送请求时，窗口会说明目标主机并询问一次。
- **分享** - 截图、任意文件或剪贴板内容发送到自定义 HTTP 目的地、导入 ShareX `.sxcu`、FTP/SFTP、Amazon S3 和兼容 S3 的存储以及内置托管，也可以监视文件夹中的每个新文件；一个服务器失败时，列表中的下一个可以接手，链接自动复制（本地文件可以在上传后移入回收站），可选择缩短链接，复制的文字可以变成二维码。
- **记住** - 每次截图都会进入缩略图历史；删除会把文件移到回收站。
- **统计** - 每天截图数量记录在一个小小的 `unisic.stats` 文件中；把它拖到 [unisic.app/stats](https://unisic.app/stats)，就能在浏览器里看到活动图表和年度回顾。
- **按你的喜好调整** - 主题（其中一个跟随系统明暗和强调色），以及英语、波兰语、西班牙语、意大利语、法语、俄语、德语和简体中文界面。

为 **Linux Wayland** 打造，只使用官方支持的 API：xdg-desktop-portal、KWin ScreenShot2、PipeWire。KDE Plasma 走完全静默的原生路径；GNOME 和 wlroots 桌面走 portal（[合成器支持](https://unisic.app/docs/compositors)）。没有遥测、分析或账号：Unisic 唯一主动发起的请求是向 GitHub 检查新版本（[详情](https://unisic.app/docs/introduction#privacy)）。

<details>
<summary><b>X11 也能用（尽力支持的第二目标）</b></summary>

<br />

截图、遮罩、编辑器、OCR、历史和上传在 X11 上与 Wayland 相同。屏幕录制从 X 服务器抓帧（XShm），所以即使桌面没有 portal 后端也能工作；没有 KGlobalAccel 时，全局快捷键使用 `XGrabKey`。单**窗口**录制仍仅限 Wayland（需要 portal 的窗口选择器）；请改录全屏或区域。

X11 的小数缩放按原生像素处理：在 125%、150% 和其他比例下，无论一块还是多块屏幕，全屏、单屏和区域截图（包括区域遮罩）都能保留整块屏幕；大号文本也走同一条路径。某些小数比例可能让屏幕边缘产生 1 像素的取整差异。

日常使用在 Wayland 上进行，因此 X11 只在一个桌面上逐项验证过一次。如果遇到问题，请附上桌面和窗口管理器[提交 issue](https://github.com/unisic/unisic/issues)。

</details>

<details>
<summary><b>Windows（实验性）</b></summary>

<br />

Windows 移植完全由 AI 编写。作者不愿碰把 Unisic 移植到这个考虑得如此不周全的系统所需的代码，所以所有 Windows 相关部分，从截图和录制路径到安装器和测试它的 CI，都是 AI 模型编写并通过运行检查的，不是手写的。

Windows 11 上可用：截图（全屏、区域、当前窗口）、遮罩、编辑器、保存（包括通过构建自带 ffmpeg 的 GIF）、剪贴板、OCR、托盘和全局快捷键；那里的 OCR 与 Linux 相同，都是 PaddleOCR：Tiny 已内置，所以中文和拉丁文字开箱即可识别，设置 > 通用 > 文字识别（OCR）可以选择引擎并下载 Small、Medium 和 PP-OCRv5 模型；全屏或区域的 GIF/视频录制也可用，支持系统声音、麦克风和（Windows 10 2004 及以后）单个应用的声音，以及滚动截图。单窗口录制现在也可用：窗口按钮会列出打开的窗口及其标题、应用和图标，并通过 Windows Graphics Capture 录制所选窗口的可见画面，标题栏包含在内；其他窗口挡在前面时不会进入录制，窗口最小化时保持最后一帧并给出提示，关闭窗口会结束录制并保留文件。这需要 Windows 10 1903 或更高版本；编辑器仍然没有“移除背景”。从 0.8.8 起，每个[版本](https://github.com/unisic/unisic/releases)都带两个 Windows 文件，均标记为实验性，因为这个移植只是预览版，是在 Windows 11 上手工检查而不是像 Linux 版那样日常使用：`unisic-<version>-windows-x64-experimental-setup.exe` 是仅为当前用户安装的安装向导，向导与程序一样支持全部八种语言，带开始菜单项和卸载器；`Unisic-<version>-windows-x86_64-experimental.zip` 是同样的文件，可解压到任意位置并以 `bin\unisic.exe` 运行。两者都不需要管理员权限。两者都会自动更新：下载新版本的 zip，校验 sha256 后解压到 `%APPDATA%\Unisic\unisic\updates`，此后已安装或解压的 `unisic.exe` 会从该副本启动，所以不要把解压目录移走。要自己构建，请用 MSYS2（[构建说明](AGENTS.md#3-build-run-and-dependencies)）。

Windows 会把 <kbd>Win</kbd> + <kbd>Shift</kbd> 加数字和大多数字母留给自己，所以那里的默认快捷键落在 Print Screen 上：

| 按键 | 说明 |
| --- | --- |
| <kbd>Ctrl</kbd> + <kbd>Shift</kbd> + <kbd>Print</kbd> | 截取整个屏幕 |
| <kbd>Print</kbd> 或 <kbd>Ctrl</kbd> + <kbd>Print</kbd> | 截取一个区域 |
| <kbd>Alt</kbd> + <kbd>Print</kbd> | 截取当前窗口 |
| <kbd>Win</kbd> + <kbd>Shift</kbd> + <kbd>G</kbd> | 录制 GIF（区域） |
| <kbd>Shift</kbd> + <kbd>Print</kbd> | 录制视频（区域） |
| <kbd>Win</kbd> + <kbd>Shift</kbd> + <kbd>O</kbd> | OCR（文字识别），复制区域中的文字 |
| <kbd>Ctrl</kbd> + <kbd>Alt</kbd> + <kbd>Esc</kbd> | 停止录制（固定应急键；<kbd>Ctrl</kbd> + <kbd>Esc</kbd> 是开始菜单） |

在关闭**设置 → 辅助功能 → 键盘 → “使用 Print Screen 键打开屏幕截图”**之前，单独按 <kbd>Print</kbd> 会打开截图工具；<kbd>Ctrl</kbd> + <kbd>Print</kbd> 两种情况下都可用。

</details>

<details>
<summary><b>从源码构建</b></summary>

<br />

需要 **Qt 6.5+**（含 QtWayland、GUI 私有头文件和 Linguist 工具）、CMake、Ninja、PipeWire、Tesseract + Leptonica、zxing-cpp、LayerShellQt、KF6GuiAddons、libinput、plasma-wayland-protocols 和 X11 开发包。

```sh
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build && ./build/unisic
```

所有依赖都是必需的：配置会停下并指出缺少的包，而不是构建一个悄悄缺失功能的 Unisic。唯一例外是移除背景：ONNX Runtime 只在用到时加载，Flatpak、AppImage 和便携压缩包自带，其他环境从发行版或设置中的下载获取。Fedora、Debian/Ubuntu 和 Arch 的开发包列表在 [CONTRIBUTING.md](CONTRIBUTING.md#building)。

</details>

## 贡献

欢迎 issue 和 pull request。报告 bug 时，请附上桌面、合成器、GPU 和日志。[CONTRIBUTING.md](CONTRIBUTING.md) 有项目结构。Unisic 在 AI 代理协助下开发（[AGENTS.md](AGENTS.md)）；每个生成的改动都会逐行阅读，并由维护者在合并前审查。

**GNU GPL v3** 许可 - 见 [LICENSE](LICENSE) 以及[这意味着什么](https://unisic.app/docs/introduction#license)。由 [@DeBondor](https://github.com/DeBondor) 和 [@D3anDark](https://github.com/D3anDark) 构建，灵感来自 [ShareX](https://getsharex.com/) 和 [Spectacle](https://apps.kde.org/spectacle/)。

<div align="center">
<br />

<img src="docs/uni.png" width="230" alt="Uni，Unisic 的吉祥物，一只坐在窗口上的紫色猫娘" />

*Uni 认可这次截图。*

</div>
