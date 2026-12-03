<div align="center">

<a href="README.md">简体中文</a> · <b>English</b>

<img src="resources/icons/unisic.svg" width="128" height="128" alt="Unisic" />

# Unisic: Chinese-enhanced fork

### A community fork of Unisic with a full Chinese interface, PaddleOCR, translation, and stronger recording.

[![Fork of unisic/unisic](https://img.shields.io/badge/fork-unisic%2Funisic-433D8B?style=for-the-badge)](https://github.com/unisic/unisic)
[![Latest release](https://img.shields.io/github/v/release/quantumblow/unisic?include_prereleases&style=for-the-badge&label=release&color=433D8B)](https://github.com/quantumblow/unisic/releases/latest)
[![License: GPLv3](https://img.shields.io/badge/license-GPLv3-433D8B?style=for-the-badge)](LICENSE)

**[Download the latest release](https://github.com/quantumblow/unisic/releases/latest)** · **[Version history](#version-history)** · **[Upstream](https://github.com/unisic/unisic)** · **[简体中文](README.md)**

</div>

> **This is not the official repository.** It is a community fork of [unisic/unisic](https://github.com/unisic/unisic), with no affiliation to the upstream project. The official project is created and maintained by [@DeBondor](https://github.com/DeBondor) and [@D3anDark](https://github.com/D3anDark). Upstream is the foundation of everything here; for general issues, please use the upstream docs and issue tracker first, and report only this fork's own issues here.

> Latest release: **v0.9.6** (2026-12-03).

## Origin and thanks

This repository is forked from **[unisic/unisic](https://github.com/unisic/unisic)**, an excellent screenshot and screen-recording tool for Linux. Thanks to the original authors [@DeBondor](https://github.com/DeBondor) and [@D3anDark](https://github.com/D3anDark), and to every upstream contributor, translator, and tester. This fork would not exist without their work.

This fork keeps the upstream name and icon only to identify its origin; the project name, icon, and original code remain the property of the upstream authors. The changes in this fork are released under the **GNU GPL v3** as well.

The upstream [documentation](https://unisic.app/docs) and [website](https://unisic.app) describe the official version. For OCR, translation, recording enhancements, and this fork's installation, use this README instead.

## Why this fork exists

Unisic is already a mature tool: Wayland first, X11 as a supported second target, a Windows preview, and screenshots, annotation, editing, uploads, and recording in one application. This fork does not try to replace it. It fills the gaps that Chinese-speaking users and heavy recording users care about, while staying close to the upstream architecture, features, and release rhythm. It keeps every upstream feature and only layers changes on top.

In practice:

- **Make the app usable in Chinese out of the box.** We completed the Simplified Chinese interface and submitted the translation upstream ([PR #144](https://github.com/unisic/unisic/pull/144), merged into the upstream 0.8.10 development line). This fork keeps the Chinese text current, including the new OCR, translation, and recording-source screens.
- **Turn OCR into a feature worth using.** Upstream mainly uses Tesseract. This fork adds PP-OCRv6 and PP-OCRv5, embeds the Tiny model, and adds a result window, line selection, QR/barcode reading, and save, copy, and open-in-editor actions.
- **Translate the OCR result directly.** Any OpenAI-compatible endpoint works, including a local Ollama. Translations can be laid back over the picture line by line, with streaming, selected-line translation, word translation, a connection test, and a privacy prompt.
- **Make recording more reliable and more efficient.** Add screen and window source selection, improve Auto hardware encoder choice (measuring NVENC, QSV, AMF, Media Foundation, VAAPI, and software encoders), add H.265, background saving, save progress, and the experimental "encode while recording" mode.
- **Verify on real systems.** The main test environments are Ubuntu 24.04 (AppImage at 100%, 125%, and 150% scale) and Windows 11, while the full Wayland and X11 paths are kept.

In one sentence: **upstream provides the general tool, and this fork adds the Chinese experience, OCR and translation, and recording enhancements.**

This fork keeps every upstream feature: full-screen, monitor, region, window, and scrolling capture; annotation before the shot; the post-capture editor; history; uploads; and GIF and video recording. Screenshots save as PNG, JPG, or WebP; recordings save as MP4 (H.264/H.265), WebM, or GIF.

<div align="center">
<img src="docs/screenshots/editor.png" width="49%" alt="Unisic post-capture editor" />
<img src="docs/screenshots/record.png" width="49%" alt="Unisic recording page" />
<br />
<sub>Screenshots come from the upstream version. The Chinese interface and the new features in this fork are best checked in the running build.</sub>
</div>

## What this fork adds

### 1. Complete Simplified Chinese

- Simplified Chinese is the eighth interface language and covers the main window, settings, first-run wizard, notifications, editor, OCR, and recording pages.
- The app ships in English, Polish, Spanish, Italian, French, Russian, German, and Simplified Chinese.
- The app follows the system language automatically. A `zh_CN` desktop starts in Chinese; `zh_TW`, `zh_HK`, and other Traditional Chinese locales stay in English for now because only a Simplified Chinese catalog exists.
- Chinese OCR labels, the Windows setup wizard, and the Chinese shortcut descriptions are included.
- The release notes opened from the version label also ship in Chinese, with a Chinese / EN / PL switch; 0.9.0 is a Chinese summary and 0.9.1 and later are translated in full.
- The Chinese interface was checked at 100%, 125%, and 150% scale for clipping and overlap.

### 2. OCR (PaddleOCR)

- **Engines:** PP-OCRv6 detection and recognition, with Tesseract kept as a fallback. Auto mode routes by language and model state.
- **Models:** Tiny (about 6 MB) is embedded in the binary, so Chinese and Latin-script text work right after installation with no download. Small (about 31 MB) adds Japanese and better accuracy; Medium (about 139 MB) is the most accurate. Eight PP-OCRv5 models add Korean, Arabic, Cyrillic, Thai, Devanagari, Tamil, Telugu, and Greek, each about 8 to 13 MB.
- **Result window:** Keeps the untouched screenshot beside selectable text, with clickable line boxes, zoom, pan, a draggable divider, Save image, Copy image, and Edit in editor. Saving and copying always use the capture's own resolution, never the scaled view in the window.
- **Entry points:** The Copy text button on the capture overlay, the OCR button in the editor toolbar, the default `Meta+Shift+T` shortcut (Windows: `Win+Shift+O`), and OCR on a region.
- **QR and barcode:** The OCR path scans QR codes and barcodes first and opens the payload in the same result window.
- **Local only:** Models and ONNX Runtime run on the machine; the picture is not uploaded. The AppImage, Flatpak, and Windows packages carry ONNX Runtime; deb, rpm, and Arch can download it once from Settings.

### 3. Translation

- **Built-in offline translation:** Chinese and English translate entirely on the machine with no endpoint configured; download the model for each direction once from Settings (about 79 MB), with resume and verification. An OpenAI-compatible endpoint or a local Ollama / llama.cpp server remains available for higher quality.
- Works with any OpenAI-style `/chat/completions` endpoint, including OpenAI, DeepSeek, and a local Ollama.
- Base URL, optional API key, model, and target language are configured in Settings; the target language can be changed in the result window.
- The translation can be laid over the picture line by line, with the colour sampled from each line. Long text wraps and shrinks to fit its box. When the service does not answer line by line, the text stays in the text pane and the window says so.
- Streaming, selected-line translation, word or partial-line translation, cancellation, per-chunk retry, and keeping the chunks that succeeded are supported.
- The first request to a non-local host names the host and asks for confirmation once. The API key stays in the local config file and is left out of settings exports by default.
- Nothing is sent until the Translate button is pressed; there is no background upload.

### 4. Screen recording

- **Sources:** Full screen, a specific monitor, a region, or a single window. The window list comes from EWMH on X11 and KWin on KDE Wayland; on GNOME Wayland, where the platform does not allow listing other windows, the app says so instead of guessing. The chosen monitor is remembered by connector name.
- **Platform backends:** xdg-desktop-portal and KWin ScreenCast on Wayland, XShm for monitors and XComposite for windows on X11, and DXGI plus Windows Graphics Capture on Windows.
- **Formats:** MP4 (H.264 or H.265/HEVC), WebM, and GIF.
- **Hardware encoding:** NVIDIA NVENC, Intel QSV, AMD AMF, Windows Media Foundation, and Linux VAAPI. Auto mode measures the encoders on the recording being saved and keeps a hardware encoder only when it is clearly faster, and its candidates now include QSV, AMF, and Media Foundation, where upstream considered only NVENC. WebM can use AV1 NVENC on supported NVIDIA cards.
- **H.265/HEVC:** MP4 can opt into H.265, which is about 30% smaller on hardware encoders. The file is tagged `hvc1` for Apple players, and a machine with no HEVC encoder falls back to H.264 with an explanation.
- **Background saving:** Stop returns immediately and the save moves to a queue, so the next recording can start at once. The recording pill shows encoding progress and an estimated time left.
- **Experimental "encode while recording":** Settings > Recording > Video acceleration encodes the final MP4 with a realtime hardware encoder during the recording, so Stop only finishes the file. It is off by default because it depends on the graphics driver. A recording that was paused is re-encoded once at the end to cut the pause out.
- **Audio:** System sound and microphone; Windows 10 version 2004 and later also support a single application's sound.
- **Transcription and subtitles:** a recording can become text (local whisper.cpp or any OpenAI-compatible service, with a picker for multi-track recordings), written beside the video as SRT, WebVTT and plain text. Subtitles can be translated into another language and shown as the original, the translation, or both on two lines, with a translation-only file and a bilingual file written alongside; a burn can draw them into a copy from this track, all tracks, original + translation, translation only, or a paired two-track source, and the preview and the finished copy share one ASS.
- **Stability:** A source that never produces a frame fails at once with a reason. Quitting while recording or saving is refused, so temp files and half-written movies are not lost.

### 5. Platform testing and stability

- **Linux:** Wayland (the native KDE Plasma/KWin path, with GNOME and wlroots through portals) and X11 both keep the full feature set. Ubuntu 24.04 was verified with the AppImage, including the Chinese interface, live language switching, 125% and 150% scaling, and the behaviour when CJK fonts are missing. Debian 13 uses the `.deb`; Fedora, Arch, Flatpak, and Nix each have their package.
- **Windows 11:** Screenshots, region and window capture, the editor, the clipboard, OCR, translation, the tray, global hotkeys, full-screen, region and single-window recording, system sound, and the installer were all checked on real hardware. Window recording uses Windows Graphics Capture, includes the title bar, and leaves other windows in front out of the recording.
- **X11 details:** A monitor below the primary screen keeps its full height under fractional scaling, and single-window recording includes the window manager's title bar.
- **Before a release:** Linux and Windows CI builds, unit tests, the F8 self-check, and the main manual paths are run before publishing. 0.9.1 fixed Windows recording `-22`, ONNX Runtime/abseil loading, and the X11 secondary-monitor height; 0.9.2 further fixed the cold-start encoder probe, and 0.9.3 adds local and remote transcription, subtitle burn-in and the model-download fallback, checked on Linux and Windows 11; 0.9.4 adds bilingual subtitles, translation-only and bilingual files, translation-only burn-in and sentence-level translation; 0.9.5 aligns the language order, the OCR runtime dependencies and the transcription choices, and 0.9.6 adds built-in offline translation, the Chinese-English model downloads and local server presets.

## Download and install

> Download only from **[this fork's Releases](https://github.com/quantumblow/unisic/releases)**. The official `install.sh` installs the upstream build, without this fork's OCR, translation, or recording enhancements.

The latest release is **v0.9.6**. Replace `<version>` in the file names with the actual version.

| Platform | File | Notes |
| --- | --- | --- |
| Ubuntu 24.04 and most Linux | `Unisic-<version>-x86_64.AppImage` | Recommended, no install, carries the OCR runtime |
| Debian 13 | `unisic_<version>_amd64.deb` | Built against Qt 6.8; Ubuntu 24.04 should use the AppImage |
| Fedora | `unisic-<version>-1.fedora.x86_64.rpm` | Install with `dnf install ./file` so dependencies resolve |
| Arch Linux | `unisic-<version>-1-x86_64.pkg.tar.zst` | Install with `pacman -U` |
| Flatpak | `unisic-<version>-x86_64.flatpak` | Carries its own runtime inside the sandbox |
| Portable | `unisic-<version>-x86_64.tar.gz` | Unpack and run |
| Windows 10/11 | `unisic-<version>-windows-x64-experimental-setup.exe` or `Unisic-<version>-windows-x86_64-experimental.zip` | Experimental preview; run the installer, or unpack and run `bin\unisic.exe` |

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

The Windows installer and zip need no administrator rights. The installer is per-user and includes a Start menu entry and an uninstaller.

## Default hotkeys

Linux uses `Meta+Shift` by default:

| Keys | Action |
| --- | --- |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>1</kbd> | Capture the full screen |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>2</kbd> | Capture a region |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>3</kbd> | Capture the active window |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>G</kbd> | Record a GIF (region) |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>R</kbd> | Record video (region) |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>T</kbd> | OCR a region |
| <kbd>Meta</kbd> + <kbd>Shift</kbd> + <kbd>C</kbd> | Copy the last capture |
| <kbd>Ctrl</kbd> + <kbd>Esc</kbd> | Stop recording (fixed emergency stop) |

Windows keeps most `Win+Shift` chords for itself, so its defaults sit on Print Screen:

| Keys | Action |
| --- | --- |
| <kbd>Ctrl</kbd> + <kbd>Shift</kbd> + <kbd>Print</kbd> | Capture the full screen |
| <kbd>Print</kbd> or <kbd>Ctrl</kbd> + <kbd>Print</kbd> | Capture a region |
| <kbd>Alt</kbd> + <kbd>Print</kbd> | Capture the active window |
| <kbd>Win</kbd> + <kbd>Shift</kbd> + <kbd>G</kbd> | Record a GIF (region) |
| <kbd>Shift</kbd> + <kbd>Print</kbd> | Record video (region) |
| <kbd>Win</kbd> + <kbd>Shift</kbd> + <kbd>O</kbd> | OCR a region |
| <kbd>Win</kbd> + <kbd>Shift</kbd> + <kbd>L</kbd> | Copy the last capture |
| <kbd>Ctrl</kbd> + <kbd>Alt</kbd> + <kbd>Esc</kbd> | Stop recording (fixed emergency stop) |

Every hotkey except the fixed emergency stop can be rebound in **Settings > Hotkeys**. The command line matches upstream, for example `unisic --region`, `--fullscreen`, `--window`, `--scroll`, and `--gif`; see `unisic --help`.

## Version history

### 0.9.6 (2026-12-03)

The focus is translation that works without a network.

- **Built-in offline translation:** Settings > General > Translation gains an Engine choice: Automatic, Built-in (offline), or an OpenAI-compatible endpoint. The built-in engine runs Opus-MT on CTranslate2 for Chinese and English, and the text never leaves the machine; Automatic prefers an installed pack and falls back to the endpoint when there is none.
- **Models downloaded on demand:** one zip of about 79 MB per direction, with Download, Cancel, Delete and resume in Settings; the zip's SHA-256 is checked, then every file, and only a fully verified pack replaces the old one.
- **A missing model has a way forward:** the OCR result window names the missing direction and its size and offers the download; the held translation starts again by itself when the download finishes.
- **Subtitle translation follows the engine:** the built-in engine translates sentence units and spreads them over the cues they cover without touching the timestamps, recorded as `built-in` in the sidecar.
- **Local server presets:** Ollama and llama.cpp presets for the endpoint, and a localhost endpoint does not trigger the first-send notice.

Related commits: [`0a663a9`](https://github.com/quantumblow/unisic/commit/0a663a9) (engine seam and local backend), [`c3662fe`](https://github.com/quantumblow/unisic/commit/c3662fe) (model downloads), [`9d1b8d7`](https://github.com/quantumblow/unisic/commit/9d1b8d7) (one zip per direction), [`7cd763b`](https://github.com/quantumblow/unisic/commit/7cd763b) (every cue covered), [`96c02ce`](https://github.com/quantumblow/unisic/commit/96c02ce) (model language ids). Compare: [`v0.9.5...v0.9.6`](https://github.com/quantumblow/unisic/compare/v0.9.5...v0.9.6). Tag: [`v0.9.6`](https://github.com/quantumblow/unisic/releases/tag/v0.9.6).

### 0.9.5 (2026-12-03)

The release keeps the language, OCR and transcription wording in Settings consistent.

- **Language order:** the Language picker now reads System, English, Simplified Chinese, then the other languages; the PP-OCRv5 runtime dependencies follow a live language switch instead of keeping the names from the language they were first drawn in.
- **Transcription choices:** the engine reads Whisper (built in), OpenAI-compatible (local/remote) and Auto (built in first), and Provider lists FunASR/SenseVoice (local) above SiliconFlow with the full label visible.
- **History menu:** the card's More menu no longer repeats Open transcript; the card's own transcription button keeps that action.
- **One shared translation target list:** the transcript window and the OCR result window build their presets from one list, expanded from 9 to 19 languages with Traditional Chinese, Korean, Portuguese, Ukrainian, Turkish, Vietnamese, Thai, Indonesian, Arabic and Hindi; the field still accepts any other language name by hand.
- **Burn style controls:** the burn dialog gains original and translation colours (a picker plus a one-click amber preset), the gap between the two lines (100-250% of the lower line's size, 135% by default) and the line order; the preview and the finished file share one ASS, so a change shows up at once, and Reset restores the defaults.

Related commits: [`5322c84`](https://github.com/quantumblow/unisic/commit/5322c84) (language order, OCR following the language, transcription choices and the History menu), [`24abef1`](https://github.com/quantumblow/unisic/commit/24abef1) (one shared translation target list), [`241e4aa`](https://github.com/quantumblow/unisic/commit/241e4aa) (burn style). Compare: [`v0.9.4...v0.9.5`](https://github.com/quantumblow/unisic/compare/v0.9.4...v0.9.5). Tag: [`v0.9.5`](https://github.com/quantumblow/unisic/releases/tag/v0.9.5).

### 0.9.4 (2026-12-03)

The focus is subtitles that carry a translation.

- **Bilingual subtitles:** the transcript window gains Translate. The target starts at Settings > General > Translation's Target language and can be changed in the dialog for that run only; the translation is written beside the recording as `talk.<language>.bilingual.srt` / `.vtt`, and the source `talk.transcript.json` and `talk.srt` are never rewritten.
- **Original, translation, or both:** the transcript window switches between the three views. Both draws the original and its translation on two lines in the new Subtitle line order (original first by default), and viewing or changing the order never rewrites the sidecar or an existing bilingual file.
- **Translation-only and bilingual files:** a translation writes three portable subtitle files: the original `talk.srt`, the translation alone as `talk.<language>.translated.srt` / `.vtt`, and both lines in one `talk.<language>.bilingual.srt` / `.vtt`. "Both" is two lines inside one file, not a second file per language; a cue that did not translate falls back to the original in the translation-only file.
- **Burn the translation only, and pair two tracks:** the burn dialog gains a Translation only source, and a bilingual burn can pair two tracks with subtitles by overlap or a gap of at most 500 ms, leaving a cue without a counterpart on one line. The preview and the finished copy share one ASS, the burn can target only the track you picked, and it prefers NVENC, VAAPI or QSV with a libx264 fallback when the driver refuses.
- **Sentence-level translation:** a request is sent per sentence instead of per cue, so a local Ollama that merges mid-sentence cues no longer fails the whole job; the translated sentence is split back over the cues by their share of the source text, cutting only at punctuation or word boundaries.
- **Clearer burn failures:** a failed burn names the real ffmpeg cause (a missing decoder, for example) instead of only `Invalid argument`.
- **Tesseract reads Chinese and follows the interface language:** the Simplified Chinese pack ships in the AppImage, the Flatpak and the Windows bundle, the OCR language follows the interface language by default, the Tesseract settings move under OCR, and the PP-OCRv5 download area is more compact.
- Fixes along the way: the AppImage build installs a missing OCR data pack.

Related commits: [`59ba84a`](https://github.com/quantumblow/unisic/commit/59ba84a) (bilingual subtitle translation), [`aa32714`](https://github.com/quantumblow/unisic/commit/aa32714) (original, translation or both), [`28554da`](https://github.com/quantumblow/unisic/commit/28554da) (bilingual ASS burn), [`5fd9a1a`](https://github.com/quantumblow/unisic/commit/5fd9a1a) (translation-only files and burn), [`d848f2b`](https://github.com/quantumblow/unisic/commit/d848f2b) (sentence-level translation), [`118224f`](https://github.com/quantumblow/unisic/commit/118224f) (burn preview, per-track, hardware), [`ad30430`](https://github.com/quantumblow/unisic/commit/ad30430) (Tesseract follows the UI language), [`ce71e7f`](https://github.com/quantumblow/unisic/commit/ce71e7f) (AppImage OCR data pack), [`6c07b3e`](https://github.com/quantumblow/unisic/commit/6c07b3e) (real burn cause). Compare: [`v0.9.3...v0.9.4`](https://github.com/quantumblow/unisic/compare/v0.9.3...v0.9.4). Tag: [`v0.9.4`](https://github.com/quantumblow/unisic/releases/tag/v0.9.4).

### 0.9.3 (2026-12-02)

The focus is turning a recording into text you can edit and publish.

- **Transcription, local or remote:** video entries in History and the recording card both offer ASR transcription. Local runs whisper.cpp (Base by default, Small for accuracy); remote talks to any OpenAI-compatible service (SiliconFlow, a local FunASR server, OpenAI, Groq). A multi-track recording gets a track picker, the job runs in the background with real progress and Cancel, and the result lands beside the video as SRT, WebVTT, plain text and an internal JSON.
- **Burn the subtitles into the video:** the transcript's SRT can be drawn into a copy, written as `<name>.subtitled.mp4`; the recording is never modified, the job shows progress and cancels cleanly, and every audio track is kept.
- **Model downloads that get through:** Hugging Face is asked first, hf-mirror is used when it is unreachable, and the host that worked is remembered. When neither is reachable, Settings and the transcript window name the file and offer the download page, the mirror page and the model folder for a manual download; the size and SHA-256 are still checked before use.
- **A transcript follows its recording:** deleting a video from History moves its SRT/VTT/TXT/JSON to the trash too.
- **Cards and naming:** a finished recording's card says "Recording ready" and carries the ASR action; the Chinese interface calls the feature ASR 转写 throughout.
- Fixes along the way: Chinese cues split at full-width punctuation, MP4 track names read back correctly, and Cancel leaves the track picker.

Related commits: [`4cb3f73`](https://github.com/quantumblow/unisic/commit/4cb3f73) (transcribe after recording, cue splitting), [`c4cc61c`](https://github.com/quantumblow/unisic/commit/c4cc61c) (subtitle burn-in and the ASR round), [`598a09e`](https://github.com/quantumblow/unisic/commit/598a09e) (transcript attachments, upload time), [`83c059e`](https://github.com/quantumblow/unisic/commit/83c059e) (card label and action), [`afc74b4`](https://github.com/quantumblow/unisic/commit/afc74b4) (helper card click). Compare: [`v0.9.2...v0.9.3`](https://github.com/quantumblow/unisic/compare/v0.9.2...v0.9.3). Tag: [`v0.9.3`](https://github.com/quantumblow/unisic/releases/tag/v0.9.3).

### 0.9.2 (2026-12-01)

The focus is making the wait after recording shorter and the save more efficient.

- **Measured hardware encoder choice:** Auto no longer stops at "a hardware encoder exists". It measures NVENC, QSV, AMF, Media Foundation, and the software encoder on the recording being saved, and keeps a hardware encoder only when it is clearly faster. A manual choice is used exactly as picked.
- **H.265/HEVC:** MP4 gains a codec choice, off by default. H.265 is about 30% smaller on hardware encoders, is tagged `hvc1`, and falls back to H.264 with an explanation when no HEVC encoder is available.
- **Background saving:** Stop returns immediately and the save joins a queue. The next recording can start at once, and the recording pill shows encoding progress and an estimated time left.
- **Experimental "encode while recording":** Settings > Recording > Video acceleration uses a realtime hardware encoder during the recording, so Stop only finishes the file. It is off by default and depends on the graphics driver. A recording that was paused is re-encoded once at the end.
- **Quit protection:** Quitting from the tray while recording or saving is refused, so temp files and half-written movies are kept.
- **Updates come from this fork:** the in-app update check and the release-history link now use this fork's Releases; 0.9.1 and older need one manual install of 0.9.2.
- **Release notes in three languages:** the version-label sheet offers Chinese, English, and Polish, Chinese first; 0.9.0 is a summary and 0.9.1 and later are full translations.
- **Windows cold start:** The first ffmpeg encoder probe no longer fails.

Related commits: [`fb0d73e`](https://github.com/quantumblow/unisic/commit/fb0d73e) (measured encoders, HEVC, background saves), [`64bc982`](https://github.com/quantumblow/unisic/commit/64bc982) (Windows cold-start encoder probe), [`9f2061a`](https://github.com/quantumblow/unisic/commit/9f2061a) (fork release feed), [`5b110d2`](https://github.com/quantumblow/unisic/commit/5b110d2) (three-language release notes). Compare: [`v0.9.1...v0.9.2`](https://github.com/quantumblow/unisic/compare/v0.9.1...v0.9.2). Tag: [`v0.9.2`](https://github.com/quantumblow/unisic/releases/tag/v0.9.2).

### 0.9.1 (2026-12-01)

The focus is recording-source selection and bringing the Windows preview in line with Linux.

- **Choose the screen to record:** The Screen button is a split button that lists every monitor with its resolution and scale, marks the primary one, and remembers the choice by connector name across restarts.
- **Choose the window to record:** X11 reads the window list from EWMH and records the chosen window directly through XComposite, including the window manager's title bar. KDE Wayland gets the list from KWin. GNOME Wayland cannot list other windows, and the app says so instead of guessing.
- **One recording target everywhere:** The countdown, recording frame, tray menu, global hotkeys, and Record page use the same resolved target, so a hotkey cannot record a different monitor from the one the page shows.
- **Single-window recording on Windows:** The Window button lists titles, applications, and icons, and records the visible window through Windows Graphics Capture. Another window in front is left out; a minimized window holds its last frame and says so; closing the window ends the recording and keeps the file.
- **Chinese Windows and OCR:** The setup wizard offers Simplified Chinese. The Windows package carries the PaddleOCR Tiny model and ONNX Runtime, so Chinese OCR and translation work out of the box.
- **Fixes:** Windows recording's ffmpeg `-thread_queue_size` incompatibility (`-22`), PaddleOCR's abseil DLL loading, the recorded height of a monitor below the primary screen under fractional scaling, and empty files when a source never produced a frame.

Related commits: [`2d7a920`](https://github.com/quantumblow/unisic/commit/2d7a920) (one recording target), [`690462f`](https://github.com/quantumblow/unisic/commit/690462f) (screen list), [`633f99e`](https://github.com/quantumblow/unisic/commit/633f99e) (X11 single window), [`c43c79b`](https://github.com/quantumblow/unisic/commit/c43c79b) (Windows single window), [`c51e31d`](https://github.com/quantumblow/unisic/commit/c51e31d) (Windows Chinese and OCR), [`a56314b`](https://github.com/quantumblow/unisic/commit/a56314b) (Windows ffmpeg fix), [`ad89ba7`](https://github.com/quantumblow/unisic/commit/ad89ba7) (X11 secondary-monitor height). Release preparation: [`2dc851a`](https://github.com/quantumblow/unisic/commit/2dc851a). Tag: [`v0.9.1`](https://github.com/quantumblow/unisic/releases/tag/v0.9.1).

### 0.9.0 (2026-11-30)

The first release of this fork, focused on Chinese, OCR, and translation.

- **Simplified Chinese interface:** Added as the eighth language, covering every interface string, with system-locale detection and a live switch.
- **PP-OCRv6 engine:** PaddleOCR is integrated and Tesseract stays as a fallback. Tiny is embedded; Small and Medium are downloadable.
- **PP-OCRv5 script models:** Korean, Arabic, Cyrillic, Thai, Devanagari, Tamil, Telugu, and Greek.
- **OCR result window:** The untouched screenshot sits beside selectable text, with linked line boxes, copy, save, copy image, open in editor, zoom, and pan.
- **Translation:** OpenAI-compatible endpoints, local Ollama, line-by-line covers on the picture, streaming, selected-line and word translation, a connection test, a privacy prompt, and secrets left out of exports.
- **Capture entry points:** Copy text and Translate on the capture overlay, and OCR and Translate buttons in the editor.
- **Packaging:** The AppImage, portable tarball, and Windows packages carry ONNX Runtime. Model downloads resume from a partial file and are checked against SHA-256.

Related commits: [`ce27784`](https://github.com/quantumblow/unisic/commit/ce27784) (Simplified Chinese interface), [`6c5abd0`](https://github.com/quantumblow/unisic/commit/6c5abd0) (PP-OCRv6 and result window), [`b691427`](https://github.com/quantumblow/unisic/commit/b691427) (embedded Tiny model), [`37f1d2e`](https://github.com/quantumblow/unisic/commit/37f1d2e) (PP-OCRv5 script models), [`b7a2081`](https://github.com/quantumblow/unisic/commit/b7a2081) (result-window editing), [`0622a7e`](https://github.com/quantumblow/unisic/commit/0622a7e) (translation covers on the picture), [`47e6c76`](https://github.com/quantumblow/unisic/commit/47e6c76) (streaming translation), [`cf93fa9`](https://github.com/quantumblow/unisic/commit/cf93fa9) (selected-line and word translation), [`ce3a786`](https://github.com/quantumblow/unisic/commit/ce3a786) (connection test, privacy prompt, secret export), [`ea1bbf8`](https://github.com/quantumblow/unisic/commit/ea1bbf8) (capture and editor entry points). Release commit: [`ff061d3`](https://github.com/quantumblow/unisic/commit/ff061d3). Tag: [`v0.9.0`](https://github.com/quantumblow/unisic/releases/tag/v0.9.0).

### Upstream baseline

This repository forked from the official 0.8.9 series at commit `82d70b8`. The Simplified Chinese support that will ship with upstream 0.8.10 was submitted by this fork through [PR #144](https://github.com/unisic/unisic/pull/144) and merged. Features from 0.8.9 and earlier belong to upstream and are not repeated here.

## Build from source

The build needs **Qt 6.5+** (with QtWayland, the GUI private headers, and the Linguist tools), CMake, Ninja, PipeWire, Tesseract + Leptonica, zxing-cpp, LayerShellQt, KF6GuiAddons, libinput, plasma-wayland-protocols, and the X11 development packages. `external/unisic-kit` is a git submodule and must be initialized.

```sh
git clone --recurse-submodules https://github.com/quantumblow/unisic.git
cd unisic
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/unisic
```

If the repository is already cloned without the submodule:

```sh
git submodule update --init --recursive
```

Every dependency is required: configure stops and names the missing package instead of quietly building a version with a feature missing. The one exception is the ONNX Runtime used by background removal, which is loaded at runtime. Dev-package lists for Fedora, Debian/Ubuntu, and Arch are in [CONTRIBUTING.md](CONTRIBUTING.md).

Run the tests:

```sh
ctest --test-dir build
```

## Known limitations

- **Windows is still an experimental preview.** The main paths were checked by hand on Windows 11 but are not daily-driven like the Linux build, and the Windows preview does not offer background removal. Single-window recording needs Windows 10 version 1903 or later.
- **Ubuntu 24.04 should use the AppImage.** The `.deb` is built for Debian 13 / Qt 6.8 and is not compatible with Ubuntu 24.04's Qt 6.4 private ABI.
- **0.9.1 and older still check upstream for updates.** Install 0.9.2 by hand once; from 0.9.2 on, later versions update in place.
- **The native package "Install now" still uses the upstream installer.** The in-app check now points at this fork's Releases, and AppImage and Windows builds update from it; deb, rpm, and Arch package installs still call the upstream `install.sh`, so update those by hand from [this fork's Releases](https://github.com/quantumblow/unisic/releases).
- **OCR models and translation need a one-time setup.** Tiny is embedded; Small, Medium, and the PP-OCRv5 models need one download. Built-in offline translation needs a one-time Chinese-English model download per direction (about 79 MB); other language pairs need a reachable OpenAI-compatible endpoint.

## Contributing

Issues and pull requests are welcome in this fork. First check whether the problem also exists upstream: report general issues to [unisic/unisic](https://github.com/unisic/unisic/issues), and report this fork's own issues (Chinese, OCR, translation, recording enhancements) here.

Before sending code, read [CONTRIBUTING.md](CONTRIBUTING.md) and [AGENTS.md](AGENTS.md), and keep the changes consistent with the upstream architecture. Every user-facing string must be updated in all eight catalogs, and every user-facing change must be recorded in `resources/CHANGELOG.md`.

## Credits and license

- Thanks to [unisic/unisic](https://github.com/unisic/unisic), its authors [@DeBondor](https://github.com/DeBondor) and [@D3anDark](https://github.com/D3anDark), and every upstream contributor.
- Thanks to PaddleOCR, ONNX Runtime, Tesseract, Leptonica, zxing-cpp, ffmpeg, Qt, KDE, PipeWire, and the other open-source projects this app builds on.
- Thanks to everyone who filed issues, tested the Chinese interface, and helped verify Windows recording.

This repository is released under the **GNU GPL v3**. See [LICENSE](LICENSE). Copyright of the upstream code remains with its original authors.

<div align="center">
<br />
<img src="docs/uni.png" width="160" alt="Uni, the Unisic mascot" />
<br />
<sub>Uni approves this capture.</sub>
</div>
