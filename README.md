<div align="center">

<a href="README_EN.md">English</a> · <b>简体中文</b>

<img src="resources/icons/unisic.svg" width="128" height="128" alt="Unisic" />

# Unisic 中文增强分支

### 上游 Unisic 的社区 fork：完整中文界面、PaddleOCR、翻译，以及更强的录屏。

[![Fork of unisic/unisic](https://img.shields.io/badge/fork-unisic%2Funisic-433D8B?style=for-the-badge)](https://github.com/unisic/unisic)
[![Latest release](https://img.shields.io/github/v/release/quantumblow/unisic?include_prereleases&style=for-the-badge&label=release&color=433D8B)](https://github.com/quantumblow/unisic/releases/latest)
[![License: GPLv3](https://img.shields.io/badge/license-GPLv3-433D8B?style=for-the-badge)](LICENSE)

**[下载最新版本](https://github.com/quantumblow/unisic/releases/latest)** · **[版本历史](#版本历史)** · **[上游仓库](https://github.com/unisic/unisic)** · **[English](README_EN.md)**

</div>

> **本仓库不是官方仓库。** 它是 [unisic/unisic](https://github.com/unisic/unisic) 的社区 fork，与上游项目没有隶属关系。官方项目由 [@DeBondor](https://github.com/DeBondor) 和 [@D3anDark](https://github.com/D3anDark) 创建和维护。上游是这一切的基础；通用问题请优先参考上游文档和 issue，只有本分支特有的问题才在这里反馈。

> 当前最新发布：**v0.9.6**（2026-12-03）。

## 来源与致谢

本仓库 fork 自 **[unisic/unisic](https://github.com/unisic/unisic)**，一个优秀的 Linux 截图与录屏工具。感谢原作者 [@DeBondor](https://github.com/DeBondor) 和 [@D3anDark](https://github.com/D3anDark)，感谢所有上游贡献者、翻译者和测试者。没有他们的工作，就没有这个分支。

本仓库沿用上游的名称和图标，仅用于说明来源；项目名称、图标和原始代码的版权仍归上游作者所有。本分支的修改同样以 **GNU GPL v3** 发布。

上游的 [文档](https://unisic.app/docs) 和 [网站](https://unisic.app) 描述官方版本。OCR、翻译、录屏增强和本分支的安装方式，以本 README 为准。

## 这个分支为什么存在

Unisic 本身已经是一个完成度很高的工具：Wayland 优先，同时支持 X11，提供 Windows 预览版，截图、标注、编辑、上传和录制都在一个应用里。这个 fork 不是为了另起炉灶，而是补上中文用户和重度录屏用户最需要的几块能力，同时尽量保持上游的架构、功能和更新节奏。本分支保留上游的全部功能，只在其上叠加改动。

具体来说：

- **让中文用户开箱即用。** 我们完成了完整的简体中文界面，并把这份翻译提交给官方仓库（[PR #144](https://github.com/unisic/unisic/pull/144)，已合入官方仓库，将随官方 0.8.10 发布）。本分支继续维护中文文案，包括 OCR、翻译、录屏源选择等新增界面。
- **把 OCR 做成真正可用的功能。** 上游主要使用 Tesseract；本分支接入 PP-OCRv6 与 PP-OCRv5，内置 Tiny 模型，增加结果窗口、行框选择、二维码/条码识别，以及保存、复制、在编辑器中打开。
- **让 OCR 结果可以直接翻译。** 支持任何 OpenAI 兼容接口，包括本地 Ollama；译文可以逐行覆盖回图片，支持流式输出、选中行翻译、单词翻译、连接测试和隐私提示。
- **把录屏做得更可靠、更高效。** 增加屏幕和窗口源选择，完善 Auto 硬件编码器选择（实测 NVENC、QSV、AMF、Media Foundation、VAAPI 和软件编码器），增加 H.265、后台保存、保存进度，以及实验性的“录完即存”。
- **在真实系统上验证。** 主要验证环境是 Ubuntu 24.04（AppImage，100%、125%、150% 缩放）和 Windows 11；同时保留 Wayland 与 X11 的完整路径。

一句话：**上游提供通用能力，这个分支补充中文体验、OCR/翻译和录屏增强。**

本分支保留上游的全部功能：全屏、显示器、区域、窗口和滚动截图，截图前标注，截图后编辑，历史记录，上传，以及 GIF 和视频录制。截图可保存为 PNG、JPG 或 WebP；录制可保存为 MP4（H.264/H.265）、WebM 或 GIF。

<div align="center">
<img src="docs/screenshots/editor.png" width="49%" alt="截图后编辑器" />
<img src="docs/screenshots/record.png" width="49%" alt="录屏页面" />
<br />
<sub>界面截图来自上游版本；本分支的中文界面和新增功能以实际运行效果为准。</sub>
</div>

## 相对官方仓库的主要增强

### 1. 完整简体中文

- 简体中文是应用的第八种界面语言，覆盖主窗口、设置、首次启动、通知、编辑器、OCR 和录屏页面。
- 目前提供英语、波兰语、西班牙语、意大利语、法语、俄语、德语和简体中文八种界面语言。
- 跟随系统语言自动选择；`zh_CN` 桌面直接进入中文，`zh_TW`、`zh_HK` 等繁体环境暂时回退英文，因为目前只提供简体中文目录。
- 中文 OCR 标签、Windows 中文安装向导、中文快捷键说明都已补齐。
- 点击左下角版本号打开的更新日志也提供中文，可在 中文 / EN / PL 之间切换；0.9.0 为中文重点摘要，0.9.1 及以后为全文翻译。
- 中文界面在 100%、125%、150% 缩放下检查过裁切和重叠。

### 2. OCR（PaddleOCR）

- **引擎**：PP-OCRv6 检测与识别，Tesseract 保留作为兜底，Auto 模式按语言和模型状态自动路由。
- **模型**：Tiny（约 6 MB）直接内置在二进制里，安装后无需下载即可识别中文和拉丁文字；Small（约 31 MB）增加日文和更高准确率；Medium（约 139 MB）最准确。八个 PP-OCRv5 模型分别增加韩文、阿拉伯文、西里尔文、泰文、天城文、泰米尔文、泰卢固文和希腊文，每个约 8 到 13 MB。
- **结果窗口**：保留原始截图，文字可选中、复制，行框可点击；支持缩放、平移、拖动分隔条、保存图片、复制图片、在编辑器中打开。保存和复制始终使用截图原始分辨率，而不是窗口里缩放后的视图。
- **入口**：截图遮罩上的“复制文本”按钮、编辑器工具栏的 OCR 按钮、默认快捷键 `Meta+Shift+T`（Windows 为 `Win+Shift+O`），以及区域 OCR。
- **二维码/条码**：OCR 流程会先扫描二维码和条码，结果在同一窗口中打开。
- **本地运行**：模型和 ONNX Runtime 都在本机运行，不上传图片。AppImage、Flatpak 和 Windows 包自带 ONNX Runtime；deb、rpm、Arch 可以在设置中下载一次。

### 3. 翻译

- **内置离线翻译**：中英互译完全在本机完成，不配置端点也能用；模型在设置里按方向下载一次（约 79 MB），支持续传和校验。需要更高翻译质量时，仍可接入 OpenAI 兼容端点或本地 Ollama / llama.cpp。
- 兼容任何 OpenAI 风格的 `/chat/completions` 接口，包括 OpenAI、DeepSeek 和本地 Ollama。
- 在设置中填写 Base URL、可选的 API Key、模型名称和目标语言；结果窗口里可以直接切换目标语言。
- 译文可以逐行覆盖在图片上，颜色从对应行采样；文字过长会换行并缩小到行框内。服务没有逐行回答时，译文会留在文本面板，并明确说明。
- 支持流式输出、只翻译选中行、选中单词或半行、取消请求、失败分块重试、保留已经成功的分块。
- 第一次向非本地服务发送内容时，会说明目标主机并询问一次；API Key 保存在本地配置文件中，默认不写入设置导出文件。
- 只有按下翻译按钮才会发送请求，不会在后台自动上传。

### 4. 录屏

- **录制源**：全屏、指定显示器、区域、单个窗口。窗口列表在 X11 上来自 EWMH，在 KDE Wayland 上来自 KWin，在 GNOME Wayland 上受系统限制时会明确说明。选择的显示器会按连接器名称记住。
- **平台后端**：Wayland 使用 xdg-desktop-portal 与 KWin ScreenCast，X11 使用 XShm（显示器）和 XComposite（窗口），Windows 使用 DXGI 与 Windows Graphics Capture。
- **格式**：MP4（H.264 或 H.265/HEVC）、WebM、GIF。
- **硬件编码**：支持 NVIDIA NVENC、Intel QSV、AMD AMF、Windows Media Foundation、Linux VAAPI。Auto 模式会在当前录制上实际测速，只有硬件编码器明显更快时才使用，并把候选从 NVENC 扩展到 QSV、AMF 和 Media Foundation，避免“有硬件编码器但比软件还慢”的情况。WebM 在支持的 NVIDIA 显卡上可以使用 AV1 NVENC。
- **H.265/HEVC**：MP4 可选 H.265，在硬件编码器上通常比 H.264 小约 30%；文件带 `hvc1` 标签以兼容 Apple 播放器；没有可用的 HEVC 编码器时自动回退 H.264 并给出提示。
- **后台保存**：停止录制后立即返回，保存进入队列，可以马上开始下一次录制；录制胶囊显示编码进度和预计剩余时间。
- **实验性“录完即存”**：在设置 > 录制 > 视频加速中开启后，录制过程中就用实时硬件编码器直接编码，停止时只需要收尾。该功能默认关闭，依赖显卡驱动；暂停过的录制会在结束时重编码一次，以剪掉暂停段。
- **音频**：系统声音、麦克风；Windows 10 2004 及以上还支持单个应用的声音。
- **转写与字幕**：录像可以转写成文字（本机 whisper.cpp 或任意 OpenAI 兼容服务，多音轨可分别转写），结果写成录像旁的 SRT、WebVTT 和纯文本；字幕能翻译成另一种语言，并以原文、译文或双语两行显示，同时写出只含译文的文件和原文加译文的双语文件；字幕可以烧进画面副本，支持本音轨、全部音轨、原文 + 译文、仅译文和双音轨配对，预览与成品共用同一份 ASS。
- **稳定性**：源在启动后一直没有出帧会立即失败并说明原因；保存或录制进行中退出应用会被拒绝，避免丢失临时文件和半成品。

### 5. 平台验证与稳定性

- **Linux**：Wayland（KDE Plasma/KWin 原生路径，GNOME 和 wlroots 走 portal）与 X11 都保留完整功能。Ubuntu 24.04 使用 AppImage 验证了中文界面、语言切换、125% 与 150% 缩放，以及缺少 CJK 字体时的表现。Debian 13 使用 `.deb`，Fedora、Arch、Flatpak、Nix 各有对应包。
- **Windows 11**：截图、区域截图、窗口截图、编辑器、剪贴板、OCR、翻译、托盘、全局快捷键、全屏/区域/单窗口录制、系统声音和安装器都已实际验证。窗口录制通过 Windows Graphics Capture，标题栏包含在画面里，其他窗口挡在前面时不会进入录制。
- **X11 细节**：主屏下方的显示器在小数缩放下保留完整高度；单窗口录制包含窗口管理器绘制的标题栏。
- **发布前检查**：Linux 与 Windows CI 构建、单元测试、F8 自检和主要手工路径都会在发布前过一遍。0.9.1 修复了 Windows 录制 `-22`、ONNX Runtime/abseil 加载失败和 X11 副屏高度；0.9.2 进一步修复了冷启动编码器探测失败；0.9.3 加入本地/远端转写、字幕烧录和模型下载回退，并在 Linux 和 Windows 11 上验证；0.9.4 加入双语字幕、只含译文与双语文件、仅译文烧录和句子级翻译；0.9.5 统一了语言顺序、OCR 运行时依赖和转写选项的用词；0.9.6 加入内置离线翻译、中英模型下载和本地服务预设。

## 下载与安装

> 请只从 **[本仓库 Releases](https://github.com/quantumblow/unisic/releases)** 下载。官方 `install.sh` 安装的是上游版本，不包含本分支的 OCR、翻译和录屏增强。

最新发布是 **v0.9.6**。文件名中的 `<version>` 替换为实际版本号。

| 平台 | 文件 | 说明 |
| --- | --- | --- |
| Ubuntu 24.04 / 大多数 Linux | `Unisic-<version>-x86_64.AppImage` | 推荐，免安装，自带 OCR 运行时 |
| Debian 13 | `unisic_<version>_amd64.deb` | 依赖 Qt 6.8；Ubuntu 24.04 请改用 AppImage |
| Fedora | `unisic-<version>-1.fedora.x86_64.rpm` | 使用 `dnf install ./文件` 解析依赖 |
| Arch Linux | `unisic-<version>-1-x86_64.pkg.tar.zst` | 使用 `pacman -U` 安装 |
| Flatpak | `unisic-<version>-x86_64.flatpak` | 沙箱内自带运行库 |
| 便携版 | `unisic-<version>-x86_64.tar.gz` | 解压后运行 |
| Windows 10/11 | `unisic-<version>-windows-x64-experimental-setup.exe` 或 `Unisic-<version>-windows-x86_64-experimental.zip` | 实验性预览；安装器或解压后运行 `bin\unisic.exe` |

```sh
# AppImage
chmod +x Unisic-<version>-x86_64.AppImage
./Unisic-<version>-x86_64.AppImage

# Debian 13
sudo apt install ./unisic_<version>_amd64.deb

# Fedora
sudo dnf install ./unisic-<version>-1.fedora.x86_64.rpm

# Arch Linux
sudo pacman -U ./unisic-<version>-1-x86_64.pkg.tar.zst

# Flatpak
flatpak install --user ./unisic-<version>-x86_64.flatpak
```

Windows 安装器和 zip 都不需要管理员权限；安装器只为当前用户安装，并带开始菜单项和卸载器。

## 默认快捷键

Linux 默认使用 `Meta+Shift` 组合：

| 快捷键 | 动作 |
| --- | --- |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>1</kbd> | 全屏截图 |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>2</kbd> | 区域截图 |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>3</kbd> | 当前窗口截图 |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>G</kbd> | 录制 GIF（区域） |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>R</kbd> | 录制视频（区域） |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>T</kbd> | OCR 区域 |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>C</kbd> | 复制上一次截图 |
| <kbd>Ctrl</kbd> + <kbd>Esc</kbd> | 停止录制（固定应急键） |

Windows 会占用大部分 `Win+Shift` 组合，因此默认快捷键落在 Print Screen 上：

| 快捷键 | 动作 |
| --- | --- |
| <kbd>Ctrl</kbd> + <kbd>Shift</kbd> + <kbd>Print</kbd> | 全屏截图 |
| <kbd>Print</kbd> 或 <kbd>Ctrl</kbd> + <kbd>Print</kbd> | 区域截图 |
| <kbd>Alt</kbd> + <kbd>Print</kbd> | 当前窗口截图 |
| <kbd>Win</kbd> + <kbd>Shift</kbd> + <kbd>G</kbd> | 录制 GIF（区域） |
| <kbd>Shift</kbd> + <kbd>Print</kbd> | 录制视频（区域） |
| <kbd>Win</kbd> + <kbd>Shift</kbd> + <kbd>O</kbd> | OCR 区域 |
| <kbd>Win</kbd> + <kbd>Shift</kbd> + <kbd>L</kbd> | 复制上一次截图 |
| <kbd>Ctrl</kbd> + <kbd>Alt</kbd> + <kbd>Esc</kbd> | 停止录制（固定应急键） |

除固定的应急停止键外，所有快捷键都可以在 **设置 > 快捷键** 中重新绑定。命令行参数和上游一致，例如 `unisic --region`、`--fullscreen`、`--window`、`--scroll`、`--gif`，见 `unisic --help`。

## 版本历史

### 0.9.6（2026-12-03）

重点是不联网也能翻译。

- **内置离线翻译**：设置 > 通用 > 文本翻译新增“引擎”，可选自动、内置（离线）和 OpenAI 兼容端点。内置引擎用 Opus-MT + CTranslate2 做中英互译，文本不离开本机；自动优先用已安装的内置模型，没有模型时回落到端点。
- **模型按需下载**：每个方向一个约 79 MB 的 zip，可在设置里下载、取消、删除和续传；先校验 zip 的 SHA-256，再逐个文件校验，全部通过才替换旧模型。
- **缺模型有出口**：OCR 结果窗口点名缺少的方向和大小，并给下载入口；下载完成后，之前挂起的翻译会自动重新开始。
- **字幕翻译跟随引擎**：转写窗口的内置翻译按句子翻译后分配到覆盖的每条字幕，时间戳不动，侧车记为 `built-in`。
- **本地服务预设**：翻译设置新增 Ollama 和 llama.cpp，本机端点不触发首次发送提示。

相关 commit：[`0a663a9`](https://github.com/quantumblow/unisic/commit/0a663a9)（引擎缝与本地后端）、[`c3662fe`](https://github.com/quantumblow/unisic/commit/c3662fe)（模型下载）、[`9d1b8d7`](https://github.com/quantumblow/unisic/commit/9d1b8d7)（每个方向一个 zip）、[`7cd763b`](https://github.com/quantumblow/unisic/commit/7cd763b)（字幕逐条覆盖）、[`96c02ce`](https://github.com/quantumblow/unisic/commit/96c02ce)（模型语言 ID）。对比：[`v0.9.5...v0.9.6`](https://github.com/quantumblow/unisic/compare/v0.9.5...v0.9.6)。版本标签：[`v0.9.6`](https://github.com/quantumblow/unisic/releases/tag/v0.9.6)。

### 0.9.5（2026-12-03）

重点是让设置里的语言、OCR 和转写用词保持一致。

- **语言顺序**：通用 > 语言现在依次是系统、English、简体中文，再是其余语言；PP-OCRv5 运行时依赖里的文字名称会跟随界面语言实时刷新，不再停留在切换前的语言。
- **转写引擎与服务商**：引擎选项改为 Whisper（内置）、OpenAI 兼容（本地/远程）、自动（优先内置）；服务商把 FunASR/SenseVoice（本地）排在 SiliconFlow 之前，长选项完整显示。
- **历史记录菜单**：卡片“更多”里去掉了重复的“打开 ASR 转写”，卡片上的转写按钮仍然保留。
- **翻译目标语言共用一份列表**：转写窗口和 OCR 结果窗口现在从同一份列表生成目标语言，预设从 9 种扩展到 19 种，新增繁体中文、韩语、葡萄牙语、乌克兰语、土耳其语、越南语、泰语、印尼语、阿拉伯语和印地语；输入框仍可手输其他语言名。
- **烧录样式可调**：烧录对话框新增原文/译文颜色（取色器，另有一键琥珀色预设）、两行间距（下行字号的 100-250%，默认 135%）和行顺序；预览和成品共用同一份 ASS，改完立刻生效，重置恢复默认。

相关 commit：[`5322c84`](https://github.com/quantumblow/unisic/commit/5322c84)（语言顺序、OCR 跟随语言、转写选项与历史菜单）、[`24abef1`](https://github.com/quantumblow/unisic/commit/24abef1)（翻译目标语言共用列表）、[`241e4aa`](https://github.com/quantumblow/unisic/commit/241e4aa)（烧录样式）。对比：[`v0.9.4...v0.9.5`](https://github.com/quantumblow/unisic/compare/v0.9.4...v0.9.5)。版本标签：[`v0.9.5`](https://github.com/quantumblow/unisic/releases/tag/v0.9.5)。

### 0.9.4（2026-12-03）

重点是让字幕带上译文。

- **双语字幕**：转写窗口新增“翻译”，目标语言默认取“设置 > 通用 > 文本翻译”的 Target language，也可以在对话框里换一种，只对本次生效；译文和原文一起写成 `talk.<语言>.bilingual.srt` / `.vtt`，源 `talk.transcript.json` 和 `talk.srt` 不被改写。
- **原文 / 译文 / 双语查看**：转写窗口可以在三种视图之间切换，双语模式一条字幕显示原文和译文两行，顺序由新增的“字幕行顺序”决定（默认原文在上）；查看和切换顺序不会改写侧车或已有的双语文件。
- **只含译文与双语文件**：翻译会写三种可移植字幕，原文 `talk.srt`、只含译文的 `talk.<语言>.translated.srt` / `.vtt`，以及原文加译文两行的 `talk.<语言>.bilingual.srt` / `.vtt`。“两者”是一个文件里的两行，不是一个文件一套；没翻译成功的行在只含译文文件里回退成原文。
- **仅译文烧录与双音轨配对**：烧录对话框新增“仅译文”来源；双语烧录可以把两条有字幕的音轨按时间重叠或 500 ms 内相邻配对，缺失一侧保留单行。预览和成品共用同一份 ASS，可以只烧选中音轨，并优先 NVENC / VAAPI / QSV，被驱动拒绝时退回 libx264。
- **句子级翻译**：请求单位从 cue 改成句子，本地 Ollama 把断句 cue 并成一段时不再整批失败，译文按各 cue 原文所占比例切回原时间戳，只在标点或词边界处切。
- **烧录失败提示更准确**：失败时显示 ffmpeg 给出的真实原因（例如缺少解码器），而不是笼统的 `Invalid argument`。
- **Tesseract 支持中文并跟随界面语言**：简体中文语言包随 AppImage、Flatpak 和 Windows 包发布，OCR 语言默认跟随界面语言；Tesseract 设置并入 OCR 分区，PP-OCRv5 下载区更紧凑。
- 顺带修复：AppImage 构建会安装缺失的 OCR 数据包。

相关 commit：[`59ba84a`](https://github.com/quantumblow/unisic/commit/59ba84a)（双语字幕翻译）、[`aa32714`](https://github.com/quantumblow/unisic/commit/aa32714)（原文 / 译文 / 双语查看）、[`28554da`](https://github.com/quantumblow/unisic/commit/28554da)（双语 ASS 烧录）、[`5fd9a1a`](https://github.com/quantumblow/unisic/commit/5fd9a1a)（只含译文文件与仅译文烧录）、[`d848f2b`](https://github.com/quantumblow/unisic/commit/d848f2b)（句子级翻译）、[`118224f`](https://github.com/quantumblow/unisic/commit/118224f)（烧录预览、单音轨与硬件加速）、[`ad30430`](https://github.com/quantumblow/unisic/commit/ad30430)（Tesseract 跟随界面语言）、[`ce71e7f`](https://github.com/quantumblow/unisic/commit/ce71e7f)（AppImage OCR 数据包）、[`6c07b3e`](https://github.com/quantumblow/unisic/commit/6c07b3e)（烧录失败原因）。对比：[`v0.9.3...v0.9.4`](https://github.com/quantumblow/unisic/compare/v0.9.3...v0.9.4)。版本标签：[`v0.9.4`](https://github.com/quantumblow/unisic/releases/tag/v0.9.4)。

### 0.9.3（2026-12-02）

重点是让录屏变成可编辑、可发布的文字。

- **本地和远端转写**：历史记录里的视频、以及录制完成的通知卡上，都有“ASR 转写”。本地用 whisper.cpp（Base 默认，Small 更准），远端可接任意 OpenAI 兼容服务（SiliconFlow、本机 FunASR、OpenAI、Groq）；支持多音轨选择、后台运行、真实进度和取消，结果写成录像旁边的 SRT、WebVTT、纯文本和内部 JSON。
- **把字幕烧录进视频**：转写生成的 SRT 可以直接画进画面副本，输出 `<名字>.subtitled.mp4`，原录像不动，有进度也可取消；多音轨录像的音轨原样保留。
- **模型下载能走通**：先问 Hugging Face，失败自动换 hf-mirror，并记住上次成功的源；两个都不通时，设置和转写窗口都会给出文件名、下载页、镜像页和模型文件夹，可以手动放进去，加载前仍校验大小和 SHA-256。
- **转写跟着录像走**：从历史删除录像时，旁边的 SRT/VTT/TXT/JSON 一起移入回收站。
- **通知卡和命名**：录屏保存后的卡片写“录屏已就绪”并带“ASR 转写”按钮；中文界面把这个功能统一叫“ASR 转写”。
- 顺带修复：中文长文本按全角标点切分、MP4 分轨名称读取、多音轨选择界面的“取消”。

相关 commit：[`4cb3f73`](https://github.com/quantumblow/unisic/commit/4cb3f73)（录制后自动转写与长文本切句）、[`c4cc61c`](https://github.com/quantumblow/unisic/commit/c4cc61c)（烧录字幕与 ASR 收尾）、[`598a09e`](https://github.com/quantumblow/unisic/commit/598a09e)（转写附件与上传时长）、[`83c059e`](https://github.com/quantumblow/unisic/commit/83c059e)（卡片标题与按钮）、[`afc74b4`](https://github.com/quantumblow/unisic/commit/afc74b4)（helper 卡片点击）。对比：[`v0.9.2...v0.9.3`](https://github.com/quantumblow/unisic/compare/v0.9.2...v0.9.3)。版本标签：[`v0.9.3`](https://github.com/quantumblow/unisic/releases/tag/v0.9.3)。

### 0.9.2（2026-12-01）

重点是把“录完之后等编码”这件事做得更高效。

- **硬件编码器实测选择**：Auto 不再只看“有没有硬件编码器”，而是在当前这段录制上实测 NVENC、QSV、AMF、Media Foundation 和软件编码器的速度，只有硬件明显更快时才使用；手动选择保持不变。
- **H.265/HEVC**：MP4 新增编码格式选择，默认关闭。H.265 在硬件编码器上通常小约 30%，文件带 `hvc1` 标签；没有可用 HEVC 编码器时回退 H.264 并说明原因。
- **后台保存**：停止录制后立即返回，保存进入队列；可以马上开始下一次录制，录制胶囊显示编码进度和预计剩余时间。
- **实验性“录完即存”**：设置 > 录制 > 视频加速，开启后在录制过程中用实时硬件编码器编码，停止时只需收尾。默认关闭，依赖显卡驱动；暂停过的录制会重编码一次。
- **退出保护**：保存或录制进行中，托盘退出会被拒绝，不再丢失临时文件和半成品。
- **更新源指向本仓库**：应用内更新检查和版本历史链接改为本分支 Releases；0.9.1 及更早版本需要手动安装一次 0.9.2。
- **更新日志三语**：版本号入口的更新日志支持中文、EN、PL 三种语言，中文排在首位；0.9.0 为摘要，0.9.1 及以后为全文。
- **Windows 冷启动修复**：首次运行时 ffmpeg 编码器探测不再失败。

相关 commit：[`fb0d73e`](https://github.com/quantumblow/unisic/commit/fb0d73e)（测速编码器、HEVC、后台保存）、[`64bc982`](https://github.com/quantumblow/unisic/commit/64bc982)（Windows 冷启动编码器探测）、[`9f2061a`](https://github.com/quantumblow/unisic/commit/9f2061a)（更新源指向本仓库）、[`5b110d2`](https://github.com/quantumblow/unisic/commit/5b110d2)（更新日志三语）。对比：[`v0.9.1...v0.9.2`](https://github.com/quantumblow/unisic/compare/v0.9.1...v0.9.2)。版本标签：[`v0.9.2`](https://github.com/quantumblow/unisic/releases/tag/v0.9.2)。

### 0.9.1（2026-12-01）

重点是录屏源选择和 Windows 预览版补齐。

- **选择要录制的屏幕**：屏幕按钮变成拆分按钮，列出每个显示器的分辨率和缩放比例，主屏优先并标记；选择按连接器名称记住，重启后仍然有效。
- **选择要录制的窗口**：X11 从 EWMH 读取窗口列表并通过 XComposite 直接录制，包含窗口管理器绘制的标题栏；KDE Wayland 从 KWin 获取窗口；GNOME Wayland 无法列出其他窗口时会明确提示，而不是猜测。
- **统一录制目标**：倒计时、录制边框、托盘菜单、全局快捷键和录制页面使用同一个解析后的目标，快捷键不会再录到另一块屏幕。
- **Windows 单窗口录制**：窗口按钮列出标题、应用和图标，通过 Windows Graphics Capture 录制可见画面；其他窗口挡在前面时不会进入录制，最小化时保持最后一帧并提示，关闭窗口会结束录制并保留文件。
- **Windows 中文化与 OCR**：安装向导支持简体中文；Windows 包内置 PaddleOCR Tiny 模型和 ONNX Runtime，中文 OCR 与翻译开箱可用。
- **修复**：Windows 录制的 ffmpeg `-thread_queue_size` 兼容问题（`-22`）、PaddleOCR 的 abseil DLL 加载、主屏下方显示器在小数缩放下的录制高度、源一直没有出帧时的空文件问题。

相关 commit：[`2d7a920`](https://github.com/quantumblow/unisic/commit/2d7a920)（统一录制目标）、[`690462f`](https://github.com/quantumblow/unisic/commit/690462f)（屏幕列表）、[`633f99e`](https://github.com/quantumblow/unisic/commit/633f99e)（X11 单窗口）、[`c43c79b`](https://github.com/quantumblow/unisic/commit/c43c79b)（Windows 单窗口）、[`c51e31d`](https://github.com/quantumblow/unisic/commit/c51e31d)（Windows 中文与 OCR）、[`a56314b`](https://github.com/quantumblow/unisic/commit/a56314b)（Windows ffmpeg 修复）、[`ad89ba7`](https://github.com/quantumblow/unisic/commit/ad89ba7)（X11 副屏高度）。发布准备：[`2dc851a`](https://github.com/quantumblow/unisic/commit/2dc851a)。版本标签：[`v0.9.1`](https://github.com/quantumblow/unisic/releases/tag/v0.9.1)。

### 0.9.0（2026-11-30）

本分支的第一个正式版本，主题是中文、OCR 和翻译。

- **简体中文界面**：作为第八种语言加入，覆盖全部界面字符串，支持系统语言检测和运行时切换。
- **PP-OCRv6 引擎**：接入 PaddleOCR，Tesseract 保留兜底；Tiny 模型内置，Small 和 Medium 可下载。
- **PP-OCRv5 多文字模型**：韩文、阿拉伯文、西里尔文、泰文、天城文、泰米尔文、泰卢固文和希腊文。
- **OCR 结果窗口**：原始截图与可选文字并排，行框联动，支持复制、保存、复制图片、在编辑器中打开、缩放和平移。
- **翻译**：OpenAI 兼容接口、本地 Ollama、逐行覆盖回图片、流式输出、选中行和单词翻译、连接测试、隐私提示、导出时排除密钥。
- **截图入口**：截图遮罩上的“复制文本”和“翻译”按钮，编辑器里的 OCR 和翻译按钮。
- **打包**：AppImage、便携包和 Windows 包自带 ONNX Runtime；模型下载支持断点续传和 SHA-256 校验。

相关 commit：[`ce27784`](https://github.com/quantumblow/unisic/commit/ce27784)（简体中文界面）、[`6c5abd0`](https://github.com/quantumblow/unisic/commit/6c5abd0)（PP-OCRv6 与结果窗口）、[`b691427`](https://github.com/quantumblow/unisic/commit/b691427)（内置 Tiny 模型）、[`37f1d2e`](https://github.com/quantumblow/unisic/commit/37f1d2e)（PP-OCRv5 多文字模型）、[`b7a2081`](https://github.com/quantumblow/unisic/commit/b7a2081)（结果窗口编辑能力）、[`0622a7e`](https://github.com/quantumblow/unisic/commit/0622a7e)（译文覆盖到图片）、[`47e6c76`](https://github.com/quantumblow/unisic/commit/47e6c76)（流式翻译）、[`cf93fa9`](https://github.com/quantumblow/unisic/commit/cf93fa9)（选中行与单词翻译）、[`ce3a786`](https://github.com/quantumblow/unisic/commit/ce3a786)（连接测试、隐私提示、密钥导出）、[`ea1bbf8`](https://github.com/quantumblow/unisic/commit/ea1bbf8)（截图与编辑器入口）。版本提交：[`ff061d3`](https://github.com/quantumblow/unisic/commit/ff061d3)。版本标签：[`v0.9.0`](https://github.com/quantumblow/unisic/releases/tag/v0.9.0)。

### 上游基线

本仓库从官方 0.8.9 系列分叉，基线 commit 为 `82d70b8`。将随上游 0.8.10 发布的简体中文支持由本仓库通过 [PR #144](https://github.com/unisic/unisic/pull/144) 提交并合入。0.8.9 及更早版本的功能属于上游，这里不再重复列出。

## 从源码构建

需要 **Qt 6.5+**（含 QtWayland、GUI 私有头文件和 Linguist 工具）、CMake、Ninja、PipeWire、Tesseract + Leptonica、zxing-cpp、LayerShellQt、KF6GuiAddons、libinput、plasma-wayland-protocols 和 X11 开发包。`external/unisic-kit` 是 git submodule，必须一起初始化。

```sh
git clone --recurse-submodules https://github.com/quantumblow/unisic.git
cd unisic
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/unisic
```

如果已经克隆但没初始化 submodule：

```sh
git submodule update --init --recursive
```

所有依赖都是必需的：配置阶段会停下并指出缺少的包，而不是静默构建一个功能缺失的版本。唯一的例外是背景移除使用的 ONNX Runtime，它在运行时按需加载。Fedora、Debian/Ubuntu、Arch 的开发包列表见 [CONTRIBUTING.md](CONTRIBUTING.md)。

运行测试：

```sh
ctest --test-dir build
```

## 已知限制

- **Windows 仍是实验性预览。** 主要路径已在 Windows 11 上手工验证，但没有像 Linux 版本那样日常使用；Windows 预览版不提供“移除背景”。单窗口录制需要 Windows 10 1903 或更高版本。
- **Ubuntu 24.04 请使用 AppImage。** `.deb` 面向 Debian 13 / Qt 6.8 构建，和 Ubuntu 24.04 的 Qt 6.4 私有 ABI 不兼容。
- **0.9.1 及更早版本的应用内更新仍指向上游。** 请手动下载一次 0.9.2；从 0.9.2 起，后续版本可以在应用内更新。
- **原生包的“Install now”仍使用上游安装脚本。** 应用内更新检查已指向本仓库 Releases，AppImage 和 Windows 包会从本仓库更新；deb、rpm、Arch 的原生包更新仍会调用上游 `install.sh`，升级这类安装时请从 [本仓库 Releases](https://github.com/quantumblow/unisic/releases) 手动下载。
- **OCR 模型和翻译需要一次性配置。** Tiny 模型已内置，Small、Medium 和 PP-OCRv5 模型需要联网下载一次；内置离线翻译首次使用时需要下载一次中英模型（每个方向约 79 MB），其他语言对需要一个可访问的 OpenAI 兼容端点。

## 参与贡献

欢迎在本仓库提交 issue 和 pull request。提交前请先确认问题是否也存在于上游：通用问题请到 [unisic/unisic](https://github.com/unisic/unisic/issues) 反馈，本分支特有的问题（中文、OCR、翻译、录屏增强）请在这里反馈。

提交代码前请阅读 [CONTRIBUTING.md](CONTRIBUTING.md) 和 [AGENTS.md](AGENTS.md)，并保持与上游架构一致。所有用户可见的字符串都需要同时更新八种语言目录；所有用户可见的改动都需要更新 `resources/CHANGELOG.md`。

## 致谢与许可

- 感谢 [unisic/unisic](https://github.com/unisic/unisic) 的作者 [@DeBondor](https://github.com/DeBondor) 和 [@D3anDark](https://github.com/D3anDark)，以及所有上游贡献者。
- 感谢 PaddleOCR、ONNX Runtime、Tesseract、Leptonica、zxing-cpp、ffmpeg、Qt、KDE、PipeWire 等开源项目。
- 感谢所有提交 issue、测试中文界面和帮助验证 Windows 录制的用户。

本仓库以 **GNU GPL v3** 发布，见 [LICENSE](LICENSE)。上游代码的版权归其原作者所有。

<div align="center">
<br />
<img src="docs/uni.png" width="160" alt="Uni，Unisic 的吉祥物" />
<br />
<sub>Uni 认可这次截图。</sub>
</div>
