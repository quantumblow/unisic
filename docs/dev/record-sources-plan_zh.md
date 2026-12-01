# 屏幕录制修复与单源体验重构计划（修订版）

日期：2026-11-30
状态：M0（Windows 修复）已实现并通过构建/测试；M1 与 M2 的窗口部分已在 `feat/record-source-picker` 实现（2026-11-30），X11 路径已在本机 Xvfb + openbox 上实抓验证；Windows 单窗口源已用 Windows Graphics Capture 实现（2026-11-30，`WindowsWindowList` + `WindowsWindowGrabber`），Plasma/GNOME Wayland 的实机验证见第 5 节。
范围：Windows 录制 -22 的修复；Ubuntu 下屏幕/窗口选择；单窗口、单屏幕录制体验的修改与重构
不在本次范围：多屏幕/多窗口同时录制。未来最多做“单窗口 + 摄像头”两层录制，本文只预留接缝，不实现

已确认的边界（2026-11-30）：

- 本机 Ubuntu 是 X11，但功能必须同时兼容 Wayland。X11 走本地枚举和本地抓取，Wayland 按 2.2 的能力降级。
- 窗口录制包含该窗口自己的标题栏。X11 抓窗口管理器的顶层 frame，CSD 窗口的 headerbar 本身就在客户区里；Wayland 取决于合成器返回的窗口流是否包含装饰，按 2.4.4 和 2.4.5 实机验证。
- 音频设备缺失时静音继续录制，只提示一次。

> English summary: the Windows failure is confirmed by the log: `-thread_queue_size` is
> passed as an input option but the bundled ffmpeg 9 treats it as output-only, so the
> encoder exits with `EINVAL` before reading a single frame. Probe once whether the
> ffmpeg accepts it as an input option and pass it only when it does, make audio-source
> failures non-fatal, and add a real-ffmpeg argument test.
> Ubuntu source selection is scoped to one source at a time: direct monitor and window
> selection on X11 and KWin, monitor listing plus a remembered portal token on GNOME
> Wayland. Window recordings include the window's own title bar: on X11 the grabber
> captures the top-level WM frame, so both server-side decorations and client-side
> header bars are included; on Wayland the compositor's window stream decides, with CSD
> guaranteed and SSD to be verified. The recorder refactor extracts only the argument
> builder, the audio plan and a frame-composer seam, leaving room for a future camera
> layer without a big-bang split.

---

## 0. 结论摘要

| 事项 | 结论 | 优先级 | 规模 |
|---|---|---|---|
| Windows -22 | 根因已确认：`-thread_queue_size` 在打包的 ffmpeg 9 里是输出选项，却被放在四个输入的 `-i` 前面。编码器在解析参数时退出，返回 `EINVAL`，一帧都没读到。按 ffmpeg 是否支持输入侧用法条件传入即可 | P0 | 2.5-4.5 pd |
| Windows 音频 | 同一次测试里还有“Windows 音频服务无响应”，当前会直接终止录制。应降级为静音继续录，而不是让整条录制失败 | P0 | 含在上项 |
| Ubuntu 屏幕选择 | 当前 X11 路径固定“鼠标所在显示器”，没有 UI；门户路径每次弹系统对话框。可以做成显示器下拉，默认主显示器 | P1 | 含在下项 |
| Ubuntu 窗口选择 | X11 可以本地枚举 + XComposite 抓顶层 frame（含标题栏）；KWin 可以枚举 + uuid 直录；GNOME Wayland 只能“选择窗口...”走系统对话框 | P1 | 13-18 pd |
| 单源体验重构 | 只抽参数构建、音频计划、目标模型、合成器接缝，不拆大类 | P2 | 6-9 pd |
| 未来“窗口 + 摄像头” | 本次不做；预留 `FrameComposer` 的第二层接缝，单独 8-12 pd | 后续 | 不计入 |

合计约 23-32 pd。按 1000-2000 元/人日，约 2.3 万-6.4 万元；单人 6-8 周，双人 3-4 周。

---

## 1. Windows -22：根因与修复

### 1.1 日志证据

用户提供的 `unisic.log` 在 14:53:34 和 15:02:07 两次记录了同一件事：

```
Option thread_queue_size (set the maximum number of queued packets per stream on the muxer)
cannot be applied to input url - -- you are trying to apply an input option to an output file
or vice versa. Move this option before the file it belongs to.
Error parsing options for input file -.
Error opening input files: Invalid argument
GifRecorder: "录制编码器意外停止（代码 -22）"
```

同一份日志还有两条相关信息：

- 14:53:28 `AudioCapture: the Windows audio service did not answer`，随后 `GifRecorder: "Windows 音频服务无响应"`，这是第一次录制失败的原因。
- 15:25:17 `QWindowsPipeWriter: write failed. (管道已结束。)`，这是编码器已经退出后，应用还在往 stdin 写 Matroska 头，属于后果，不是独立原因。

结论：`-22` 不是抓屏失败，也不是 Matroska 封装失败，而是 ffmpeg 在解析命令行时就把 `-thread_queue_size` 判成了输出选项，输入文件 `-` 还没打开就退出。

### 1.2 为什么只有 Windows 失败

`-thread_queue_size` 历史上是输入选项，用来限制 demuxer 到 decoder 之间的包队列。ffmpeg 7.0 的线程重构后，输入侧的队列不再由这个选项控制；后续版本把它变成 muxer 队列选项，解析器只接受它出现在输出侧。打包的 Windows ffmpeg 是 9.x（`resources/CHANGELOG.md` 记录过 9.0.2），因此把它放在 `-i` 前会被拒绝。Linux 上当前开发机的 ffmpeg 7.1.1 仍接受，所以 Linux 一直正常，这个差异只在 Windows 暴露。

同一条错误还会影响音频：代码在四个地方把 `-thread_queue_size` 放在输入前：

| 位置 | 输入 | 现状 |
|---|---|---|
| `src/record/GifRecorder.cpp:803` | 屏幕流 `-f matroska -i -` | 本次 -22 的直接原因 |
| `src/record/GifRecorder.cpp:875` | 应用音频 FIFO | 开了应用音频才会触发 |
| `src/record/AudioCapture.cpp:34` | Linux 的 pulse 输入 | 开了系统声音/麦克风才会触发 |
| `src/record/AudioCapture_win.cpp:798` | Windows 命名管道输入 | 音频服务正常后才会走到这里 |

所以只删屏幕流那一处，用户关掉声音后能录，但一开声音还会以同样的方式失败。四个地方必须一起改。

### 1.3 修复内容

**P0-1 让输入队列参数按 ffmpeg 版本条件生效**

- 四个位置不能简单删掉就完事：Linux 上 ffmpeg 7.1.1 仍把它当输入选项，删掉会把视频队列从 2、音频队列从 1024 降到默认值，老版本 ffmpeg 的默认可能只有 1，属于无谓的行为变化。
- 在 `FfmpegUtil` 加一个一次性的 `supportsInputThreadQueueSize()` 探针，跑的是把选项放在 `-i` 之前的完整命令：

```sh
ffmpeg -hide_banner -loglevel error -thread_queue_size 2 \
  -f lavfi -i testsrc2=size=16x16:rate=1:duration=0.04 -f null -
```

退出码为 0 表示这个 ffmpeg 还接受输入侧用法；非 0 表示它已经把这个选项当输出选项。探针与应用启动时已有的 `encoders()` / `shortest_buf_duration` 预热放在同一个后台任务里，不增加启动阻塞。
- 四个位置改用 `FfmpegUtil::inputQueueArgs(n)`：支持就返回原来的 `-thread_queue_size n`，不支持就返回空。音频侧可以让 `AudioCapture::ffmpegInput()` 只返回音频格式和 `-i`，由调用方把 `inputQueueArgs(1024)` 拼在前面，避免在每个音频文件里复制版本判断。Linux 行为完全不变，Windows 的 ffmpeg 9 不再收到这个参数。
- 不改成输出侧：它不是一回事。输入队列的原始作用是吸收写入抖动，现在由 `QProcess` 的有界写缓冲和 Matroska 每帧时间戳承担；`sampleFrame` 已经在背压时主动丢帧并让下一帧的时间戳跨过空档。
- 加注释说明“这是输入选项时代的遗留，ffmpeg 9 已把它当输出选项，不要再无条件加回来”。

**P0-2 音频打不开时降级，不终止录制**

- `GifRecorder.cpp:833-839` 当前在 `AudioCapture::open` 失败时直接 `fail(error)`。改为：记录警告、跳过一个音轨、继续录视频，并只提示一次“系统声音不可用，已静音录制”。
- 麦克风和应用音频同理。用户要的是录屏，音频设备缺失不应该让整条录制作废。
- `AudioCapture::open` 的 3 秒超时保留，但超时后返回的空对象不再杀死录制。
- Linux 侧这次不改。Linux 的音频失败通常发生在 ffmpeg 打开 pulse 输入时，不在 `AudioCapture::open`，需要另一套“失败后去掉音频重试”的逻辑；等 Windows 修完再评估。

**P0-3 错误信息带原因**

- 编码器在 `Recording`/`Starting` 阶段退出时，toast 里追加 ffmpeg stderr 的最后一行（截断到合理长度），而不是只有 `code -22`。
- 日志里记录完整 argv（路径脱敏）、退出码、临时文件大小、是否收到过首帧。下次再有问题，用户截一张图就能定位。
- 这不是可选的“体验优化”。这次的 -22 本来一行 stderr 就能说清楚，用户却只能看到数字。

**P0-4 用真实 ffmpeg 做参数回归测试**

- 新增 `tests/RecordingArgsTest.cpp`，用 `MatroskaRawStream::header` 合成一段 320x240 的 `bgr0` 流，把录制器的输入参数交给真实 ffmpeg，输出用 `-f null -`（不依赖具体编码器），断言退出码为 0。这个测试专门抓“输入选项被当成输出选项”这一类错误；编码器是否存在由端到端 smoke 覆盖。
- 参数构建从 `GifRecorder::beginEncoding` 里抽成纯函数，测试和录制器共用同一份，避免测试通过而线上另一份参数又写错。
- Windows CI 的 `ctest` 已经会跑 QtTest，这个测试会自动在 Windows 上执行，正好覆盖“Linux 能过、Windows 不能过”的差异。
- 再加一个 2 秒真实录制 smoke（CI runner 有桌面会话，GDI 抓屏可用），校验文件非空、ffprobe 有视频帧。实现上用隐藏的 `--record-smoke <file>` CLI 或 tests 里直接驱动 `GifRecorder`，优先 CLI，因为它走的是用户真实路径。参数测试抓选项错误，端到端测试抓抓屏/管道/编码器的组合错误。

### 1.4 实施顺序与工期

| 步骤 | 内容 | 工期 |
|---|---|---|
| W1 | 加输入队列探针 + 四处改条件参数 | 0.4 pd |
| W2 | 音频打开失败降级 + 一次提示 | 0.5 pd |
| W3 | 错误信息带 stderr 尾行 + 启动日志记录 argv/首帧状态 | 0.5 pd |
| W4 | 抽参数构建纯函数 + `RecordingArgsTest` | 1-1.5 pd |
| W5 | Windows CI 2 秒真实录制 smoke | 1-1.5 pd |
| W6 | Windows 真机复验（视频、GIF、区域、音频开/关）+ CHANGELOG | 0.5 pd |

合计 3.4-4.4 pd，按 3-5 pd 计（含参数抽取和音频计划）。

### 1.5 验收标准

- Windows 11 上，全屏 MP4、全屏 GIF、区域 MP4 各录 10 秒成功，ffprobe 帧数和时长正确。
- 系统声音开、关各一次成功；麦克风开、关各一次成功。
- 没有音频设备时，录制继续，文件正常，界面只提示一次。
- 故意把参数改回错误写法，`RecordingArgsTest` 在 Windows CI 上变红。
- Windows CI 的真实录制 smoke 在 PR 阶段运行。

---

## 2. Ubuntu 下选择屏幕和窗口

### 2.1 当前行为与约束

- 这台开发机是 Ubuntu GNOME + X11（`XDG_SESSION_TYPE=x11`）。`X11ShmGrabber::isAvailable()` 为真，`openX11Session` 取“鼠标所在显示器”，所以屏幕录制永远是光标那块屏，没有选择。
- 窗口录制走门户 `types=WINDOW`，GNOME 的系统对话框里选窗口；应用侧没有列表，也不能按名字筛选。
- KWin 原生路径可以点名输出和窗口，但当前全屏录制不传目标，窗口录制用交互点选。
- GNOME Wayland 不向客户端暴露其他窗口的列表，这是协议限制，不是缺功能。窗口选择在 Wayland 上只能继续用系统对话框。
- 既有设计明确写过“系统共享对话框是屏幕选择器，不要在前面再加一个应用侧选择器”（`docs/dev/pipelines.md:6`）。这条对“门户路径”仍然成立；本次只在**应用能真正定向**的平台上加下拉，门户路径只增加“记住上次选择”的 token，不改变授权流程。

### 2.2 单源能力矩阵

| 平台 | 选显示器 | 选窗口 | 默认最近活动窗口 |
|---|---|---|---|
| Ubuntu X11 | 可以，直接抓指定屏幕 | 可以，本地枚举 + XComposite 抓顶层 frame（含标题栏） | 可以，EWMH `_NET_ACTIVE_WINDOW` |
| KDE Plasma Wayland | 可以，KWin `createOutputStream` | 可以，KWin 脚本枚举 + `createWindowStream(uuid)` | 可以，`workspace.activeWindow` |
| GNOME Wayland | 可以列出显示器；首次仍需系统对话框，之后用 token 记住 | 只能“选择窗口...”走系统对话框，不能枚举 | 不可以 |
| Windows | 可以，DXGI 按显示器 | 当前没有窗口源，本次不做 | 未来可做 `GetForegroundWindow` |
| wlroots | 取决于 `xdg-desktop-portal-wlr`，一般只能系统选择器 | 不可以 | 不可以 |

本次优先做 X11 和 KWin。Windows 的窗口录制不在本次范围，等未来“窗口 + 摄像头”时一起评估。GNOME Wayland 只做显示器和 token 记忆。

标题栏的取法按平台不同：

- X11：从客户窗口沿父链找到顶层 frame。SSD 窗口的标题栏在 frame 里，抓 frame；CSD 窗口没有 reparent，顶层就是客户窗口，headerbar 已经在客户区里。两种情况都能拿到完整标题栏。
- KWin Wayland：`stream_window(uuid)` 由合成器渲染，CSD 的 headerbar 属于 surface，一定包含；SSD 的装饰是否包含要在 Plasma 6 上验证。
- GNOME Wayland：窗口流由 GNOME Shell 渲染，CSD 包含；SSD 是否包含要在 GNOME 上验证。如果某个合成器不返回装饰，Wayland 下没有合法办法由应用补上，只能在该平台接受客户区，并在 UI 写清楚。

### 2.3 交互

把 Record 页的 Screen 和 Window 两个按钮改成“分裂按钮”：

```
[ 显示器  ▾ ]   [ 区域 ]   [ 窗口  ▾ ]   [ 暂停 ] [ 停止 ]
   主按钮：用默认或上次的源直接开始
   下拉：  动态列表 + 筛选 + “选择窗口...”
```

显示器列表：

- 每项显示 `名称  分辨率  缩放`，主显示器带标记。
- 第一项固定“主显示器（默认）”。
- 屏幕增删用 `QGuiApplication::screenAdded/screenRemoved` 实时刷新，下拉打开时再刷新一次。
- 选择后只影响下一次点主按钮；不改变系统的“主显示器”。

窗口列表：

- 每项显示 `应用名  标题  尺寸`，支持按标题和应用名筛选。
- 第一项“最近活动窗口”，仅 X11/KWin 显示；GNOME Wayland 不显示。
- 最后一项“选择窗口...”，X11/KWin 也保留，作为兜底。
- 列表为空时把按钮恢复成普通按钮，并用提示说明原因，不显示空下拉。

默认规则：

1. 上次明确选过且目标还在：用它。
2. 否则屏幕用主显示器；窗口用最近活动窗口（仅 X11/KWin），拿不到就打开系统选择器。
3. 全局快捷键启动时，最近活动窗口是快捷键触发瞬间的前台窗口；应用内按钮启动时前台是 Unisic 自己，需要“最近一个非 Unisic 的活动窗口”作为兜底。

持久化：

- 屏幕存 `record/screenName`（连接器名，跨重启相对稳定），启动时按名字找，找不到回退主显示器并提示。
- 窗口不存不稳定的 id 作为长期默认：X11 window id 和 KWin uuid 都只在本次会话有效。存 `record/windowLabel` 只用于显示，下次启动重新按标题/应用匹配，匹配不到就要求重选。
- 不要放进 `general`/`General` 组。

### 2.4 实现

#### 2.4.1 目标模型

新增 `src/record/RecordingTarget.h`：

```cpp
struct RecordingTarget {
    GifRecorder::SourceType source = GifRecorder::Screen;
    QScreen *screen = nullptr;   // Screen / Region
    QRect region;                // Region，物理像素
    QString windowId;            // X11 window id 或 KWin uuid
    QString windowLabel;         // 仅用于显示和错误信息
};
```

- `GifRecorder::start(Output, const RecordingTarget &, bool hold, qreal scale)` 替换现在散落的 `crop/screen` 参数。
- `AppContext` 增加 `startVideoScreenOn(QScreen*)`、`startVideoWindowOn(QString id)`，现有的 `startVideoScreen()`/`startVideoWindow()` 走默认目标。
- 托盘、热键、录制页、CLI 全部走同一个目标解析函数，避免“界面选了副屏、热键还是录光标屏”。

#### 2.4.2 屏幕定向

- X11：`openX11Session` 已经读 `m_targetScreen`，只要把目标传进来。
- KWin：`tryOpenKWinStream` 的全屏分支已经读 `m_targetScreen`（`GifRecorder.cpp:421`），同样只差传参。
- 门户：按显示器保存 restore token，键为 `record/portalRestoreTokenScreen@<name>@<W>x<H>`。用户首次选某台显示器时还是要过系统对话框，拿到流后用 `StreamGeometry::streamMatchesScreen` 校验 position/size；匹配就保存新 token，下次静默复用，不匹配就清 token 并报错重试。token 是一次性的，现有 `restoreTokenChanged` 已经会写回。
- 多显示器时不再一律清空 token（现有 `GifRecorder.cpp:543`），只在“用户没有明确选择”时清空。

#### 2.4.3 X11 窗口枚举与抓取

- 枚举：`XQueryTree` + EWMH `_NET_CLIENT_LIST`、`_NET_WM_NAME`（UTF-8）、`_NET_WM_PID`、`_NET_WM_WINDOW_TYPE`、`_NET_WM_STATE`、`_NET_ACTIVE_WINDOW`；过滤不可见、跳过任务栏、自身窗口。
- 抓取：新增 `X11WindowGrabber`，与 `X11ShmGrabber` 同一套 `IScreenGrabber` 契约：
  - `XCompositeRedirectWindow` + `XCompositeNameWindowPixmap` 拿到窗口内容，避免被其他窗口遮挡。
  - `XShmGetImage` 读取 pixmap；如果该 drawable 不支持 SHM，退回 `XGetImage`。
  - 监听 `ConfigureNotify`/`DestroyNotify`：窗口移动不影响 pixmap，窗口缩放时重新取 pixmap；窗口关闭时结束录制并给出“窗口已关闭”。
  - 标题栏：抓的是窗口管理器的顶层 frame，不是客户区。用 `XQueryTree` 从客户窗口沿父链往上，直到父窗口是 root；SSD 窗口的顶层是 WM frame，`XCompositeNameWindowPixmap(frame)` 的像素包含标题栏和边框；CSD 窗口没有 reparent，顶层就是客户窗口，GTK 的 headerbar 本来就在客户区里。两种情况都不需要再去拼标题栏。
  - 如果 compositor 没有 redirect 这个 frame，先 `XCompositeNameWindowPixmap` 直接取；失败或 `BadAccess` 再尝试 `XCompositeRedirectWindow(frame, CompositeRedirectAutomatic)`。已经被合成器 redirect 的窗口通常可以直接取到 pixmap，不要因为重复 redirect 失败就放弃。
  - 兜底：frame pixmap 取不到时，退到“按 frame 几何抓 root 矩形”。这样标题栏仍然在，但会被其他窗口遮挡；日志里要记录用了兜底，不能静默。
  - 窗口列表里显示 frame 的尺寸（含标题栏），不是客户区尺寸；用户看到的尺寸和录出来的尺寸要一致。`_NET_FRAME_EXTENTS` 只用于需要从客户区反推 frame 几何的场合，优先用顶层 frame 自己的几何。
  - 光标不在窗口 pixmap 里，复用 XFixes 的全局光标位置，映射到 frame 坐标；标题栏上的光标也要画进去。
- 已在本机 GNOME X11 验证了两种窗口形态：`xclock` 这类 SSD 窗口的客户窗口父窗口是 WM frame（`_NET_FRAME_EXTENTS` 上边 37 px），Vivaldi、GNOME Terminal 这类 CSD 窗口是 root 的直接子窗口且没有 frame extents。抓“顶层祖先”的方案两种都能覆盖，不需要按应用类型分支。
- 新依赖 `libXcomposite`。按仓库“没有可选依赖”的规则，加进 `pkg_check_modules(X11 ...)`、所有发行版打包配方、`assert-gates`、CI 依赖和 `AGENTS.md`。配置阶段找不到就失败，不能静默降级。
- 输出尺寸固定为开始录制时的窗口尺寸。窗口中途缩放时，把新内容缩放/加边到固定画布，避免编码器中途换尺寸。这个限制写进 UI 提示和文档。

#### 2.4.4 KWin 窗口枚举

- 复用 `KWinWindowGeometry` 的脚本加载机制，脚本返回 JSON 数组：`internalId`（或 `uuid`）、`caption`、`resourceClass`、`frameGeometry`、`active`、`normalWindow`。
- 用 `internalId` 转成 uuid 传给 `createWindowStream`；`queryWindowInfo` 的交互点选保留为“选择窗口...”。
- 需要在一台 Plasma 6 上确认脚本属性名（`internalId` 与 `uuid` 的差异）。
- 同时用两个窗口验证 `createWindowStream` 的标题栏：一个 GTK CSD 窗口（headerbar 在 surface 里），一个 xterm 这类 SSD 窗口（标题栏由 KWin 绘制）。如果 SSD 的装饰不在流里，记录为平台限制，不要用 region stream 去补，因为 region 会带进遮挡窗口。

#### 2.4.5 GNOME Wayland

- 显示器：`QScreen` 列表可用；首次选择走系统对话框，之后按 2.4.2 的 token 方案记忆。
- 窗口：不枚举。下拉只有“选择窗口...”和“上次选择的窗口”（如果存了 token）。不要尝试用截图或 OCR 猜窗口，那是绕过安全模型。
- 标题栏：用 GNOME Terminal 这类 CSD 窗口和 xterm 这类 SSD 窗口各录一次，确认门户返回的窗口流是否包含装饰。CSD 一定包含；SSD 如果不包含，只能在该平台接受客户区，并在 UI 里说明“此桌面返回的窗口流不含标题栏”。
- 产品文案直接说明“这台桌面不允许应用列出其他窗口，请在系统对话框里选择”。

#### 2.4.6 下拉控件

- 新增 `qml/components/USourcePicker.qml`，用一个锚在按钮上的 Popup，不用新窗口。
- 复用 kit 的 `UButton`、`UComboBox`、`UMenuButton` 的视觉和键盘行为；不新造设计语言。
- 选项多时显示筛选框；窗口列表按“最近使用/活动”优先排序。
- 空状态、禁用原因、加载中状态都要有；读屏名称跟按钮一致。
- 8 个 `.ts` 文件补齐翻译，不留 `unfinished`。

### 2.5 “最近活动窗口”的取法

- X11：读 `_NET_ACTIVE_WINDOW`；如果就是 Unisic，按 `_NET_CLIENT_LIST_STACKING` 从栈顶往下找第一个非 Unisic 的普通窗口。
- KWin：脚本读 `workspace.activeWindow`；是 Unisic 时取 `workspace.windowList` 里第一个非 Unisic 的普通窗口，文案写“最近窗口”而不是“活动窗口”。
- GNOME Wayland：不可用，直接打开系统选择器。
- 不做常驻轮询，只在下拉打开和开始录制时查询，符合仓库的空闲成本约束。

### 2.6 工期

| 任务 | 内容 | 工期 |
|---|---|---|
| S1 | `RecordingTarget` + 目标解析 + 屏幕直传 + 倒计时跟着目标屏 | 1.5 pd |
| S2 | 门户按显示器 token + 几何校验 + 自愈 | 2 pd |
| S3 | X11 窗口枚举（EWMH） | 1.5 pd |
| S4 | `X11WindowGrabber`（XComposite 顶层 frame + 标题栏 + 缩放/关闭处理） | 4-5 pd |
| S5 | `libXcomposite` 依赖、打包、CI、文档 | 1-1.5 pd |
| S6 | KWin 窗口枚举 + uuid 直录 | 2 pd |
| S7 | `USourcePicker` + 默认值 + 持久化 + 空状态 | 2-2.5 pd |
| S8 | i18n、F8、开发者按钮、文档、CHANGELOG | 1.5 pd |
| S9 | 回归：X11、Plasma Wayland、GNOME Wayland，含 CSD/SSD 标题栏验证 | 2-3 pd |

合计 18.5-23 pd。按 13-17 pd 计的乐观情况是“不做 X11 窗口抓取，只做屏幕 + KWin 窗口 + GNOME token”；要把 Ubuntu X11 的窗口下拉和标题栏做完整，按 18-23 pd 排。S 清单是任务总和，第 5 节的 M1/M2 是交付批次，两者有交叉，总额以第 5 节为准。

建议分两批：

- 第一批 8-10 pd：S1、S2、S7、S8 的一部分，先解决“屏幕能选、默认主显示器”。
- 第二批 8-10 pd：S3、S4、S5、S6，解决“X11/KWin 窗口能选”。

### 2.7 边界与风险

- X11 窗口被最小化时 pixmap 可能失效，录制应提示“窗口已最小化”并等待恢复，而不是录黑屏。
- X11 的 frame pixmap 可能因 compositor 的 redirect 策略取不到；兜底是 root 矩形，会重新引入遮挡问题，必须在日志和 UI 里说明，不能假装没有。
- Wayland 的 SSD 标题栏取决于合成器。CSD 一定包含，SSD 要实机验证；不包含时应用没有合法补法，只能记录平台限制。
- 窗口缩放时输出尺寸固定，内容会缩放/加边；这是首版的明确限制。
- 窗口关闭时结束录制并尽量保留已录内容，不丢文件。
- 门户 token 在显示器拔插、分辨率变化、权限撤销后失效，必须能重新弹系统对话框。
- GNOME Wayland 的窗口列表是协议不允许，不是工期问题。
- 不要为了窗口下拉引入“截屏找窗口”或“猜标题”的启发式。

---

## 3. 单源录制的修改与重构

### 3.1 原则

`GifRecorder` 有 2140 行，但它是一个内聚的状态机：门户/KWin/X11 选择、采样、光标、音频、编码、暂停、回放、转换都在里面。不要为了“看起来整洁”把它拆成五六个类。只抽三类东西：

1. **容易写错、可以用真实 ffmpeg 测试的参数构建**。
2. **会因设备缺失而杀死录制的音频计划**。
3. **未来摄像头需要的帧合成接缝**。

其余保持现状，按 bug 修。

### 3.2 抽取项

**R1 参数构建（`src/record/RecordingArgs.{h,cpp}`）**

- 把 `beginEncoding` 里的视频输入、无损编码器选择、音频输入、输出封装参数抽成纯函数。
- 输入：尺寸、像素格式、fps、音频输入组、输出格式、质量、暂停区间等。
- 输出：`QStringList`，录制器和 `RecordingArgsTest` 共用。
- 先只抽视频输入和音频输入两组，避免一次搬太多。
- 工期 1-1.5 pd，和 P0-4 合并做。

**R2 音频计划（`src/record/AudioPlan.{h,cpp}`）**

- 输入：`Settings` 里的系统声音/麦克风/应用音频开关。
- 输出：成功打开的 `AudioCapture` 列表、每个的 ffmpeg 输入参数、跳过的源和原因。
- 打不开的源只记录、不抛错；调用方决定是否提示。
- 这是 P0-2 的落地位置。
- 工期 0.5 pd。

**R3 帧合成接缝（`src/record/FrameComposer.{h,cpp}`）**

- 现在 `sampleFrame` 里做三件事：裁剪/缩放、光标叠加、键盘徽标叠加。把它们搬进 `FrameComposer::compose(frame, nowNs)`。
- 输入是一帧原始像素、编码尺寸、时间；输出是同一缓冲区或复用缓冲。
- 单层时行为与现在完全一致，加单元测试固定裁剪和叠加顺序。
- 未来摄像头作为第二个 layer 加进来，不需要再改 `sampleFrame` 的时间戳/编码逻辑。
- 工期 1.5-2 pd。

**R4 目标模型**

- 2.4.1 的 `RecordingTarget`，与源选择共用。
- 目标解析函数负责：上次选择 → 默认值 → 校验目标还在 → 给出可操作的错误。
- 工期 0.5 pd。

**R5 首帧超时与错误文案**

- 当前如果抓屏线程一直不出帧，录制会停在 Starting，用户只看到“正在录制”的错觉。
- 加 3 秒首帧超时：明确提示“抓屏没有出帧”，并清理临时文件。
- 编码器退出时带上 stderr 尾行（P0-3）。
- 工期 0.5 pd。

**R6 倒计时/边框/热键跟随目标**

- `runRecordCountdownVisuals` 的全屏分支现在用 `screenAt(QCursor::pos())`，选了副屏也会在主屏/光标屏显示倒计时。改为用 `m_pendingRecordScreen`。
- 全屏录制不再清空 `m_pendingRecordScreen`，让边框和倒计时落在目标屏。
- 热键和托盘走保存的默认目标，而不是永远“光标所在屏”。
- 工期 1-1.5 pd。

### 3.3 不做的事

- 不拆 `GifRecorder` 的门户/KWin/X11 分支，除非某个分支超过两屏。
- 不引入通用采集后端插件框架。
- 不为多源预留列表、布局、画布；这次的目标是单源稳定。
- 不把摄像头逻辑先写进 `GifRecorder`；只留 `FrameComposer` 的一层接口。
- 不改现有的暂停、instant replay、音频混音、trim 路径。

### 3.4 工期

R1-R6 合计 5.5-7 pd。加上测试、F8、开发者按钮、i18n 和文档，按 6-9 pd 计。

---

## 4. 未来：单窗口 + 摄像头的两层录制（本次不做）

用户提到的目标形态：选一个窗口，再选一个摄像头，把摄像头作为圆形/圆角小窗叠在画面角落，输出一个文件。这不是多窗口录制，`FrameComposer` 加一层即可。

两种实现路线：

| 路线 | 做法 | 优点 | 缺点 | 估价 |
|---|---|---|---|---|
| A C++ 合成 | QtMultimedia `QMediaCaptureSession` + `QVideoSink` 取摄像头帧，`FrameComposer` 用 QPainter 画圆形/圆角小窗 | 形状、位置、镜像、预览都好控制；一层编码不变 | 新增 `Qt6::Multimedia` C++ 依赖；每帧一次拷贝/绘制 | 8-12 pd |
| B ffmpeg 叠加 | 摄像头作为第二个 ffmpeg 输入（Windows `dshow`，Linux `v4l2`），`overlay`/`crop` 滤镜合成 | 不引入 QtMultimedia C++ 链接；在 ffmpeg 内完成 | 设备枚举仍需平台代码；圆形遮罩滤镜复杂；预览难做 | 7-10 pd |

建议 A。理由：这个功能的价值在“所见即所得”的预览和形状控制，ffmpeg 滤镜在圆形遮罩和实时预览上会反复折腾；`Qt6::Multimedia` 在 Linux 和 Windows 都是现有运行时依赖（trim 预览已经需要 QML 的 QtMultimedia），只是从 QML 导入变成 C++ 链接，打包成本可控。

未来范围（不在本次）：

- 摄像头设备枚举与选择、分辨率/帧率。
- 画中画位置（四角或自由拖动）、大小、圆形/圆角/方形、镜像。
- 录制页实时预览。
- 摄像头音频作为麦克风源，或与系统声音混音。
- 持久化设置。
- 明确的失败降级：摄像头拔掉时继续录屏幕，不杀死录制。

这部分单独排期，8-12 pd，不放进本次 P0/P1/P2。

---

## 5. 路线图与成本

### M0：Windows 止血（已完成，2026-11-30）

- 已实现：`FfmpegUtil::supportsInputThreadQueueSize()` 探针 + `inputQueueArgs()`；四个输入位置改为条件参数；音频打开失败降级为静音 + 一次提示；编码器失败 toast 带 stderr 尾行；启动日志记录 argv；`tests/RecordingArgsTest`（真实 ffmpeg，含模拟 ffmpeg 9 的拒收路径）；隐藏 `--record-smoke` 和 Windows CI 的 2 秒真实录制步骤。
- 本地验证：容器内全量构建通过，`unisic_recording_args_test` 通过；Xvfb 下 `--record-smoke` 产出 GIF 并以 0 退出；再用一个模拟 ffmpeg 9（拒收输入侧 `-thread_queue_size`）的包装器跑同一条 smoke，录制参数自动省略该选项并成功出片，验证了 Windows 路径。未在 Windows 真机复验，留给发布前的手工验证。
- 交付：Windows 视频/GIF/区域可录，音频开或关都可录，CI 有参数测试和真实录制 smoke。

### M1：屏幕选择 + 录制体验基础（约 2 周）

- S1、S2、R4、R5、R6、S7 的屏幕部分（R1/R2 已放在 M0）。
- 交付：X11/KWin 上能选显示器；GNOME Wayland 上能记住显示器；默认主显示器；倒计时/边框/热键跟随目标；失败提示带原因。
- 这一阶段就能解决“Ubuntu 不能选屏幕”的主要抱怨。

### M2：窗口选择与单源打磨（约 2-3 周）

- S3、S4、S5、S6、S7 的窗口部分、R3、S8、S9。
- 交付：X11 和 KWin 上能选窗口并直接录，录出的窗口包含标题栏；GNOME Wayland 上窗口仍走系统对话框；单源录制路径有测试和文档。
- 完成后，单窗口、单屏幕的录制体验达到可日常使用的状态。

**实施记录（2026-11-30，feat/record-source-picker）**

- 已交付：`RecordingTarget` 与统一解析（屏幕按连接器名记住、窗口按标题匹配、失效回退带提示）；屏幕与窗口两个分裂按钮；倒计时跟随目标屏；门户按显示器、按分辨率的 token 与几何校验；X11 EWMH 枚举与 `X11WindowGrabber`（XComposite 顶层 frame，标题栏在内，缩放/最小化/关闭处理，兜底根矩形）；KWin 脚本枚举与 `createWindowStream(uuid)`；GNOME Wayland 只保留“选择窗口...”；首帧 3 秒看门狗；`libXcomposite` 已进 kit 探针与全部打包配方；F8 两步、开发者面板两个按钮、八语言、CHANGELOG 与文档。
- 已实机验证（Xvfb + openbox）：642x427 的窗口抓取包含 openbox 标题栏与 1 px 边框；窗口缩放到 400x300 后按固定画布加黑边；最小化给出警告并保持末帧，关闭触发 `sourceClosed`；录制页选择窗口后实际录到 `QSize(642, 426)`，从 ffmpeg 中间文件抽帧可见标题栏；屏幕/窗口下拉、筛选、勾选与“最近一次选择”均按预期工作。
- 仍需在真实合成器上确认：Plasma 6 的 `uuid` 属性与 `stackingOrder` 行为，以及 SSD 窗口的装饰是否包含在 `createWindowStream` 的流里；GNOME Wayland 的按屏 token 复用，以及 SSD 窗口流是否包含装饰。这两项是平台行为验证，代码路径已就绪，未验证结论见第 2.4.4、2.4.5 节。
- 实机反馈修复（20:12）：副屏 HDMI-0（2560x1600，位于主屏下方 +558+2160，系统大号文本使 Xft.dpi=120）录出 2560x1060。Qt 在 X11 分数缩放下 `QScreen::geometry()` 的左上角是原生坐标、尺寸是逻辑坐标，`X11ShmGrabber::screenRect` 把位置也乘了 DPR，y 从 2160 变成 2700，再被 3760 高的 root 裁掉 540 行。现在只缩放尺寸（kit `X11ScreenRect.h`），`tests/X11ScreenRectTest` 用这组数字锁定回归；同一矩形还用于光标映射和"窗口在哪个屏"，一并修正。
- 未做（按约定）：GIF 窗口源、多源/画布、`FrameComposer` 摄像头接缝。Windows 单窗口源已实现（见下方补充）。

### M3：未来摄像头两层（后续）

- 第 4 节，8-12 pd。

### 总成本

| 包 | 人日 | 金额（1000-2000 元/人日） |
|---|---|---|
| M0 Windows | 3-5 | 0.3 万-1.0 万 |
| M1 屏幕 + 基础体验 | 6-8 | 0.6 万-1.6 万 |
| M2 窗口 + 重构 | 14-19 | 1.4 万-3.8 万 |
| 合计（不含摄像头） | 23-32 | 2.3 万-6.4 万 |

单人 6-8 周，双人 3-4 周。如果只做 M0 + M1，约 9-13 pd，1.5-2 周，能先把 Windows 和“屏幕能选”解决。

---

## 6. 总验收清单

- Windows：全屏/区域、MP4/GIF、音频开/关全部成功；无音频设备时静默降级；错误信息能直接看到 ffmpeg 原因。
- Windows CI：`RecordingArgsTest` 和 2 秒真实录制 smoke 都运行，参数回退会变红。
- Ubuntu X11：显示器下拉列出全部屏幕，默认主屏；窗口下拉列出可见窗口，能直接录，录出的画面包含该窗口的标题栏；窗口关闭/缩放有明确行为。
- Plasma Wayland：显示器下拉和窗口下拉都直接生效，无系统对话框（KWin 原生路径）；CSD 和 SSD 窗口各录一次，标题栏结果记录在案。
- GNOME Wayland：显示器可列、首次系统授权、后续 token 记忆；窗口仍由系统对话框选择，CSD 标题栏必须包含，SSD 的结果按实机验证记录，文案说清楚平台限制。
- 倒计时、录制边框、热键、托盘、录制页五处使用同一个目标，不会出现“界面选副屏、热键录主屏”。
- i18n 八语言无 `unfinished`；F8 和开发者面板有对应步骤/按钮；CHANGELOG 和 `docs/dev/pipelines.md` 已更新。

---

## 7. 待确认

已确认（2026-11-30）：

- 本机 Ubuntu 是 X11，但功能要兼容 Wayland。
- 窗口录制包含该窗口自己的标题栏。
- 音频设备缺失时静音继续录制，只提示一次。

仍需确认：

1. 未来的摄像头是 USB 摄像头还是采集卡？两者在 QtMultimedia 下都是 `QMediaDevices::videoInputs()`，但分辨率/格式差异会影响合成性能。
2. Windows 的窗口录制是否要一起做？本次计划只修 Windows 屏幕录制，窗口录制留到摄像头两层功能时评估。
3. 如果某个 Wayland 合成器的窗口流确实不含 SSD 标题栏，是否接受“该平台只保证 CSD 标题栏，SSD 以客户区为准”？这是平台限制，应用侧没有合法补法。

---

## 8. 参考

- 本次日志：`unisic.log`，14:53:34、15:02:07 的 `thread_queue_size` 错误和 `code -22`。
- ffmpeg 选项语义变化：https://trac.ffmpeg.org/ticket/11184
- 门户 ScreenCast 规范（`multiple`、`restore_token`、流属性）：https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.ScreenCast.html
- 仓库说明：`docs/dev/pipelines.md:5-6`、`AGENTS.md` 第 3 节“Windows port”
- 关键代码：`src/record/GifRecorder.cpp`、`src/record/AudioCapture_win.cpp`、`src/record/MatroskaRawStream.h`、`external/unisic-kit/src/capture/ScreenCastSession.cpp`、`src/record/StreamGeometry.h`、`qml/pages/RecordPage.qml`

- 补充（2026-11-30）：Windows 单窗口源走 Windows Graphics Capture，`WindowsWindowList` 用 EnumWindows 给标题、进程名、图标和 DWM 可见外框，`WindowsWindowGrabber` 的 item 就是可见外框（含标题栏、不含其他窗口）。100% DPI 和真窗口（Notepad/Explorer/Chrome/Settings）已验证；缩放时 `ContentSize` 变化后重建 frame pool，旧尺寸帧丢弃；最小化保持末帧并提示一次，关闭触发 `sourceClosed`。WGC 需要 Windows 10 1903+。Windows 真机复验（2026-12-01）：多屏幕、多窗口、缩放和选定区域录制均正常。Windows 打包只新增构建期 `cppwinrt` 头文件，不新增运行时 DLL。
