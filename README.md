<div align="center">

<p>
  <b>English</b> · <a href="README_CN.md">简体中文</a>
</p>

<img src="resources/icons/unisic.svg" width="160" height="160" alt="Unisic" />

# Unisic

### Most snipping tools stop at a screenshot.<br />Unisic is everything that should happen after.

Draw on the selection before the shot is taken · polish it in the editor · record the same region as a GIF or video · read the text out of the pixels · paste the link. On Wayland, silently, with zero telemetry.

**[unisic.app](https://unisic.app)** · **[Documentation](https://unisic.app/docs)** · **[Discord](https://discord.gg/U2Eyw6xQBz)**

[![Download latest release](https://img.shields.io/badge/Download_Latest_Release-C8ACD6?style=for-the-badge&logo=linux&logoColor=17153B)](https://github.com/unisic/unisic/releases/latest)

<p>
  <img alt="Linux Wayland and X11" src="https://img.shields.io/badge/Linux-Wayland_%2B_X11-000?style=for-the-badge&color=433D8B">
  <a href="https://github.com/unisic/unisic/releases/latest"><img alt="Latest release" src="https://img.shields.io/github/v/release/unisic/unisic?include_prereleases&style=for-the-badge&label=release&color=433D8B"></a>
  <a href="https://github.com/unisic/unisic/releases"><img alt="Downloads" src="https://img.shields.io/github/downloads/unisic/unisic/total?style=for-the-badge&color=433D8B"></a>
  <img alt="License" src="https://img.shields.io/badge/license-GPLv3-000?style=for-the-badge&color=433D8B">
  <a href="https://discord.gg/U2Eyw6xQBz"><img alt="Discord" src="https://img.shields.io/badge/Discord-join-000?style=for-the-badge&logo=discord&logoColor=C8ACD6&color=433D8B"></a>
</p>

[![ko-fi](https://ko-fi.com/img/githubbutton_sm.svg)](https://ko-fi.com/unisic)

<br />

<img src="docs/screenshots/editor.png" width="99%" alt="Unisic post-capture editor" />
<img src="docs/screenshots/capture.png" width="49%" alt="Unisic capture page" />
<img src="docs/screenshots/record.png" width="49%" alt="Unisic screen recording page" />
<img src="docs/screenshots/history.png" width="49%" alt="Unisic history page" />
<img src="docs/screenshots/edit.png" width="49%" alt="Unisic edit page" />

</div>

## Install in one line

```sh
curl -fsSL https://unisic.app/install.sh | bash
```

An arrow-key menu opens. The recommended entry installs the self-updating AppImage in `~/.local` - no password, no build. The other installs your distro's package (`.deb`, Fedora `.rpm`, Arch `.pkg.tar.zst`, the openSUSE repo) and asks for your password. The same menu updates, uninstalls, installs an older version and toggles automatic updates. Every download is checked against the SHA-256 published with the release, and a mismatch is deleted instead of installed.

To read the script before running it: `curl -fsSLO https://unisic.app/install.sh`, then `less install.sh && bash install.sh`.

By hand: grab the **AppImage** or a native package from the **[latest release](https://github.com/unisic/unisic/releases/latest)**. Install downloaded packages with `sudo dnf install ./unisic-*.fedora.x86_64.rpm` or `sudo apt install ./unisic_*_amd64.deb` so dependencies get resolved. Windows 11 takes `unisic-<version>-windows-x64-experimental-setup.exe` or `Unisic-<version>-windows-x86_64-experimental.zip` from the same page (see Windows below). Repo snippets for Fedora COPR, Debian/Ubuntu, openSUSE, Arch and Nix: **[unisic.app → Download](https://unisic.app/#download)** or the [installation docs](https://unisic.app/docs/installation).

## Press a hotkey, go

| Keys | Description |
| --- | --- |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>1</kbd> | Capture the full screen |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>2</kbd> | Capture a region |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>3</kbd> | Capture the active window |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>G</kbd> | Record a GIF (region) |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>R</kbd> | Record video (region) |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>T</kbd> | OCR - copy text out of a region |
| <kbd>Ctrl</kbd> + <kbd>Esc</kbd> | Stop recording (fixed emergency stop) |

Every hotkey is rebindable in Settings → Hotkeys. The same actions run from the command line (`unisic --region | --fullscreen | --window | --scroll | --gif`, see `unisic --help`; bash and zsh complete the options on Tab), which is how a compositor keybind should call it. Docs: [full CLI](https://unisic.app/docs/configuration#command-line-interface), [file locations](https://unisic.app/docs/configuration#file-locations), [wlroots setup](https://unisic.app/docs/compositors).

## What it does

- **Capture** - full screen across monitors, one named monitor, an interactive region with live dimensions, the active window, or a scrolling capture of a page taller than the screen; optional delay and cursor.
- **Annotate before the shot** - the selection overlay is already a canvas: arrows, shapes, text, blur and numbered steps, burned into the crop on <kbd>Enter</kbd>.
- **Edit after it** - highlight, pixelate, eraser, magnifier, spotlight, callout, crop, cut out a strip, stickers (a mouse pointer, emoji or a picture from a file), rotate, flip, resize, remove the background (on your computer, with a model downloaded once from Settings), undo/redo and zoom, then print it.
- **Record** - region, full screen or window to GIF, MP4 or WebM, with optional system and microphone audio.
- **Read pixels** - OCR any region or scan a QR/barcode, and copy the result. The same OCR sits on the capture overlay's toolbar (Copy text) and in the editor's labelled OCR button, so you can read without taking a shot first. PP-OCRv6's Tiny model is included, so a fresh install reads Chinese and Latin-script text with PaddleOCR straight away; Small (31 MB) in Settings adds Japanese and better accuracy, and eight 8-13 MB PP-OCRv5 models add Korean, Arabic, Cyrillic, Thai, Devanagari, Tamil, Telugu and Greek. Tesseract stays built in for everything else. OCR runs on the bundled model on every channel, the Windows preview included; the ONNX Runtime it needs is bundled in the Flatpak, the AppImage, the portable tarball and the Windows zip and installer, and where the system has none it is downloaded once from Settings (11 MB). The result opens with the untouched screenshot beside selectable text, a Copy all button, and clickable line boxes; the picture itself can be saved, copied or opened in the editor at the capture's own resolution, with zoom, pan and a split that stays where you put it.
- **Translate it** - the OCR result window translates the text with any OpenAI-compatible endpoint, including a local Ollama, and switches the target language without leaving the window. The result window, the overlay's Translate chip and the editor's Translate button all use the same path. The translation can cover the picture line by line, in the colour sampled from each line, or stay in the text pane when the service did not answer line by line; the original picture is untouched. The first request to a non-local service names the host and asks once.
- **Share** - captures, any file or the clipboard to custom HTTP destinations, ShareX `.sxcu` import, FTP/SFTP, Amazon S3 and S3-compatible storage and built-in hosts, plus every new file in a watched folder; when a server fails, the next one on your list can take the file, the link auto-copies (the local file can go to the trash after it), a link can be shortened, and copied text turns into a QR code.
- **Remember** - thumbnail history of every capture; deleting moves the file to the trash.
- **Count** - screenshots per day in a small `unisic.stats` file; drop it on [unisic.app/stats](https://unisic.app/stats/) for an activity chart and a review of your year, drawn in your browser.
- **Make it yours** - themes (one follows your system light/dark scheme and accent color) and an interface translated into English, Polish, Spanish, Italian, French, Russian, German and Simplified Chinese.

Built for **Linux Wayland** on legitimate APIs only - xdg-desktop-portal, KWin ScreenShot2, PipeWire. KDE Plasma gets the fully silent native path; GNOME and wlroots desktops go through portals ([compositor support](https://unisic.app/docs/compositors)). No telemetry, no analytics, no account: the only request Unisic makes on its own is a release check against GitHub ([details](https://unisic.app/docs/introduction#privacy)).

<details>
<summary><b>X11 also works (best-effort second target)</b></summary>

<br />

Screenshots, the overlay, the editor, OCR, history and uploads work the same as on Wayland. Recording grabs frames from the X server itself: a monitor through XShm and a single **window** through XComposite, so both work even on desktops with no portal backend, and a window recording includes the window's own title bar. The Record page lists the monitors and the open windows there, so no system dialog gets in the way. Global hotkeys use `XGrabKey` where KGlobalAccel is absent.

Fractional scaling is handled in native pixels: at 125%, 150% and other ratios, with one monitor or several, full-screen, one-monitor and region captures (including the region overlay) keep the whole screen, and large-text setups follow the same path. Some fractional ratios can round a monitor edge by one pixel.

Daily use happens on Wayland, so X11 was verified by walking through the features once, on one desktop. If something breaks, [file an issue](https://github.com/unisic/unisic/issues) with your desktop and window manager.

</details>

<details>
<summary><b>Windows (experimental)</b></summary>

<br />

The Windows port is written entirely by AI. The author will not touch the code it takes to port Unisic to a system this poorly thought out, so everything Windows-specific, from the capture and recording paths to the installer and the CI that tests it, was written by an AI model and checked by running it, not written by hand.

Screenshots (full screen, region, active window), the overlay, the editor, saving (GIF included, through the ffmpeg the build carries), the clipboard, OCR, the tray and global hotkeys work on Windows 11, and so does recording a GIF or video of the full screen or a region, with system sound, a microphone and (Windows 10 version 2004 or later) single applications' sound, plus the scrolling capture. OCR there is the same PaddleOCR as on Linux: Tiny is included, so Chinese and Latin text read out of the box, and Settings > General > Text recognition picks the engine and downloads Small, Medium and the PP-OCRv5 models. Recording a single window works there too: the Window button lists the open windows with their title, application and icon, and records the chosen one through Windows Graphics Capture with its title bar. Another window in front is not part of the recording; a minimized window holds its last frame and says so, and closing it ends the recording with the file kept. This needs Windows 10 version 1903 or later, and the editor still has no "Remove background" there. From 0.8.8 on, every [release](https://github.com/unisic/unisic/releases) carries two Windows files, both marked experimental because the port is a preview, checked by hand on Windows 11 rather than used every day like the Linux build: `unisic-<version>-windows-x64-experimental-setup.exe`, a setup wizard that installs Unisic for your user only, in the same eight languages as the app, with a Start menu entry and an uninstaller, and `Unisic-<version>-windows-x86_64-experimental.zip`, the same files to unpack anywhere and run as `bin\unisic.exe`. Neither needs administrator rights. Both update themselves: a newer release's zip is downloaded, checked against its sha256 and unpacked under `%APPDATA%\Unisic\unisic\updates`, and the installed or unpacked `unisic.exe` starts that copy from then on, so keep an unpacked folder where it is. To build it yourself, use MSYS2 ([build notes](AGENTS.md#3-build-run-and-dependencies)).

Windows keeps <kbd>Win</kbd> + <kbd>Shift</kbd> with digits and most letters for itself, so the default hotkeys there sit on Print Screen:

| Keys | Description |
| --- | --- |
| <kbd>Ctrl</kbd> + <kbd>Shift</kbd> + <kbd>Print</kbd> | Capture the full screen |
| <kbd>Print</kbd> or <kbd>Ctrl</kbd> + <kbd>Print</kbd> | Capture a region |
| <kbd>Alt</kbd> + <kbd>Print</kbd> | Capture the active window |
| <kbd>Win</kbd> + <kbd>Shift</kbd> + <kbd>G</kbd> | Record a GIF (region) |
| <kbd>Shift</kbd> + <kbd>Print</kbd> | Record video (region) |
| <kbd>Win</kbd> + <kbd>Shift</kbd> + <kbd>O</kbd> | OCR - copy text out of a region |
| <kbd>Ctrl</kbd> + <kbd>Alt</kbd> + <kbd>Esc</kbd> | Stop recording (fixed emergency stop; <kbd>Ctrl</kbd> + <kbd>Esc</kbd> is the Start menu) |

A bare <kbd>Print</kbd> opens the Snipping Tool until you turn off Settings → Accessibility → Keyboard → "Use the Print screen key to open screen capture"; <kbd>Ctrl</kbd> + <kbd>Print</kbd> works either way.

</details>

<details>
<summary><b>Build from source</b></summary>

<br />

Needs **Qt 6.5+** (with QtWayland, the GUI private headers and Linguist tools), CMake, Ninja, PipeWire, Tesseract + Leptonica, zxing-cpp, LayerShellQt, KF6GuiAddons, libinput, plasma-wayland-protocols and the X11 development packages.

```sh
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build && ./build/unisic
```

Every dependency is required: configure stops and names the missing package instead of building a Unisic with a feature quietly absent. The one exception is background removal: ONNX Runtime is loaded only when it is used, bundled in the Flatpak, the AppImage and the portable tarball, and elsewhere comes from your distribution or a download in Settings. Dev-package lines for Fedora, Debian/Ubuntu and Arch are in [CONTRIBUTING.md](CONTRIBUTING.md#building).

</details>

## Contributing

Issues and pull requests welcome. For a bug, [file an issue](https://github.com/unisic/unisic/issues) with your desktop, compositor, GPU and logs. [CONTRIBUTING.md](CONTRIBUTING.md) has the project layout. Unisic is developed with agentic AI assistance ([AGENTS.md](AGENTS.md)); every generated change is read line by line and reviewed by the maintainer before it lands.

Licensed **GNU GPL v3** - see [LICENSE](LICENSE) and [what that means](https://unisic.app/docs/introduction#license). Built by [@DeBondor](https://github.com/DeBondor) & [@D3anDark](https://github.com/D3anDark), inspired by [ShareX](https://getsharex.com/) and [Spectacle](https://apps.kde.org/spectacle/).

<div align="center">
<br />

<img src="docs/uni.png" width="230" alt="Uni, the Unisic mascot - a purple cat-girl sitting on a window" />

*Uni approves this capture.*

</div>
