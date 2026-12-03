#!/usr/bin/env bash
# Stage a portable Windows build: unisic.exe with every DLL, Qt plugin and QML
# module it loads, ffmpeg and ffprobe, plus the OCR language data. Run from an
# MSYS2 UCRT64 shell after `cmake --build <build-dir>`:
#
#   packaging/windows/deploy.sh <build-dir> <out-dir> [<zip-dir>]
#
# and packs <out-dir> into <zip-dir>/Unisic-<version>-windows-x86_64-experimental.zip
# (<zip-dir> defaults to the parent of <out-dir>).
#
# Layout of <out-dir>, the same shape as the AppImage's usr/ so OcrEngine finds
# the language data at <exe dir>/../share/tessdata without a Windows branch:
#   bin/    unisic.exe, ffmpeg.exe, ffprobe.exe, onnxruntime.dll, DLLs, Qt
#           plugins, qml/, qt.conf
#   share/tessdata/{eng,pol,osd}.traineddata
#   share/licenses/onnxruntime/{LICENSE,ThirdPartyNotices.txt}
#   share/licenses/abseil-cpp/LICENSE
#
# windeployqt only knows Qt. Everything else (zxing, tesseract, leptonica and
# their image codecs, ffmpeg's codec libraries, ONNX Runtime's protobuf/re2/
# abseil/onnx DLLs, the gcc runtime) is collected by walking ldd until no new
# /ucrt64 DLL turns up, because plugins pull in libraries the exe does not.
set -euo pipefail

build_dir="${1:?usage: deploy.sh <build-dir> <out-dir> [<zip-dir>]}"
out_dir="${2:?usage: deploy.sh <build-dir> <out-dir> [<zip-dir>]}"
repo_dir="$(cd "$(dirname "$0")/../.." && pwd)"
prefix="${MINGW_PREFIX:-/ucrt64}"

[ -f "$build_dir/unisic.exe" ] || { echo "error: $build_dir/unisic.exe not built" >&2; exit 1; }

rm -rf "$out_dir"
mkdir -p "$out_dir/bin" "$out_dir/share/tessdata"
cp "$build_dir/unisic.exe" "$out_dir/bin/"

# VideoPreview.qml, the only QtMultimedia importer, lives in the kit: scan both
# QML roots, as the AppImage does.
windeployqt6 \
    --qmldir "$repo_dir/qml" \
    --qmldir "$repo_dir/external/unisic-kit/qml" \
    --no-system-d3d-compiler \
    --no-opengl-sw \
    "$out_dir/bin/unisic.exe"

# Pin Qt to the bundle. Without this an MSYS2 Qt still carries its build
# prefix and, on a machine that has MSYS2 installed, would mix plugins from
# C:/msys64 with the bundled libraries.
cat > "$out_dir/bin/qt.conf" <<'EOF'
[Paths]
Prefix = .
Plugins = .
QmlImports = qml
Translations = translations
EOF

# Windows has no ffmpeg of its own, and GIF export runs it as a program, as it
# does on Linux. main.cpp puts bin/ on PATH when ffmpeg is found there. Copied
# before the ldd walk so its codec DLLs come along. The MSYS2 build is
# configured with --enable-gpl, which GPLv3 Unisic may ship.
cp "$prefix/bin/ffmpeg.exe" "$prefix/bin/ffprobe.exe" "$out_dir/bin/"

# ONNX Runtime, for PP-OCRv6 (Settings > General > Text recognition). It is
# dlopen()ed, never linked, so ldd cannot discover it and it has to be copied
# by hand - exactly like the AppImage bundles it. MSYS2's 1.29.0 is above the
# 1.17 PP-OCRv6 needs and built with the same MinGW runtime as the rest of the
# bundle; PaddleOcr::probe() finds it beside the exe (bin/ is also first on
# PATH). Copied before the ldd walk so its protobuf, re2, abseil and onnx DLLs
# come along.
cp "$prefix/bin/onnxruntime.dll" "$out_dir/bin/"
# Its MIT notice travels with the DLL, at the same share/licenses/onnxruntime/
# path the AppImage uses (scripts/build-appimage.sh).
mkdir -p "$out_dir/share/licenses/onnxruntime"
cp "$prefix/share/licenses/onnxruntime/LICENSE" \
   "$prefix/share/licenses/onnxruntime/ThirdPartyNotices.txt" \
   "$out_dir/share/licenses/onnxruntime/"

# MSYS2's onnxruntime 1.29.0 imports abseil 2026-05 (libabsl_*-2605.0.0.dll),
# while the abseil-cpp package in the same repository is 2026-08 (2608): the
# package was not rebuilt after abseil changed its DLL names. ldd cannot
# resolve the 2605 names, so without them the bundled onnxruntime.dll fails to
# load with "The specified module could not be found", PaddleOCR quietly falls
# back to Tesseract and the model downloads fail their runtime check. Fetch the
# matching abseil package, pinned by URL and SHA-256, and copy its 2605 DLLs
# beside the runtime. The 2608 copies stay: the current protobuf-lite and re2
# link those, and the two generations have different file names, so they
# coexist. The windows job loads the runtime after this script, which is what
# keeps a broken import table from shipping.
absl_pkg="https://repo.msys2.org/mingw/ucrt64/mingw-w64-ucrt-x86_64-abseil-cpp-20260526.0-1-any.pkg.tar.zst"
absl_sha="89803dbb88b7e1a18169fd2ecefa2b85de3d99fcd5d6899b737e4451532b691f"
absl_tmp="$(mktemp -d)"
trap 'rm -rf "$absl_tmp"' EXIT
curl -fsSL "$absl_pkg" -o "$absl_tmp/abseil.pkg.tar.zst"
( cd "$absl_tmp" && printf '%s  %s\n' "$absl_sha" "abseil.pkg.tar.zst" | sha256sum -c - )
if command -v zstd >/dev/null 2>&1; then
    zstd -dc "$absl_tmp/abseil.pkg.tar.zst" | tar -xf - -C "$absl_tmp"
elif ! tar --zstd -xf "$absl_tmp/abseil.pkg.tar.zst" -C "$absl_tmp" 2>/dev/null; then
    echo "error: zstd is missing and tar cannot unpack zstd (pacman -S zstd)" >&2
    exit 1
fi
cp "$absl_tmp"/ucrt64/bin/libabsl_*-2605.0.0.dll "$out_dir/bin/"
mkdir -p "$out_dir/share/licenses/abseil-cpp"
cp "$absl_tmp/ucrt64/share/licenses/abseil-cpp/LICENSE" "$out_dir/share/licenses/abseil-cpp/"

declare -A seen=()
while :; do
    added=0
    while IFS= read -r dll; do
        name="$(basename "$dll")"
        [ -n "${seen[$name]:-}" ] && continue
        seen[$name]=1
        if [ ! -f "$out_dir/bin/$name" ]; then
            cp "$dll" "$out_dir/bin/"
            added=1
        fi
    done < <(find "$out_dir/bin" \( -iname '*.exe' -o -iname '*.dll' \) -print0 \
                 | xargs -0 -r ldd 2>/dev/null \
                 | awk -v p="$prefix/" 'index($3, p) == 1 { print $3 }' | sort -u)
    [ "$added" -eq 1 ] || break
done

# OCR language data. Missing data is a hard error: a bundle without it ships
# an OCR button that reads nothing.
for lang in eng pol chi_sim osd; do
    data="$prefix/share/tessdata/$lang.traineddata"
    [ -s "$data" ] || { echo "error: $data missing (pacman -S ${MINGW_PACKAGE_PREFIX:-mingw-w64-ucrt-x86_64}-tesseract-data-$lang)" >&2; exit 1; }
    cp "$data" "$out_dir/share/tessdata/"
done

# The bundle redistributes Unisic and Qt, so it carries the GPL text with it.
cp "$repo_dir/LICENSE" "$out_dir/"

# Runtime-loaded pieces the linker cannot vouch for.
for f in bin/platforms/qwindows.dll bin/qml/QtQuick/Controls bin/tls bin/ffmpeg.exe bin/ffprobe.exe \
         bin/onnxruntime.dll bin/libabsl_hash-2605.0.0.dll \
         share/licenses/onnxruntime/LICENSE \
         share/licenses/onnxruntime/ThirdPartyNotices.txt \
         share/licenses/abseil-cpp/LICENSE share/tessdata/eng.traineddata\
         share/tessdata/chi_sim.traineddata; do
    [ -e "$out_dir/$f" ] || { echo "error: $f went missing from the bundle" >&2; exit 1; }
done

echo "staged $(find "$out_dir" -type f | wc -l) files, $(du -sh "$out_dir" | cut -f1), in $out_dir"

# The release asset the Windows self-update installs from, with bin/ and share/
# at the zip root so an update unpacks to updates/<version>/bin/unisic.exe.
# Packed by System32\tar.exe (bsdtar), the same tool UpdateChecker unpacks it
# with, so the CI round trip below is the one every update takes. No .sha256
# beside it: the app checks the digest GitHub publishes for the asset, and
# the release page shows that digest by the file. "-experimental" marks the
# port as a preview for anyone picking a file off the release page; drop it
# once the port is not, StagedUpdate_win.cpp accepts the name either way.
version="$(grep -m1 '^set(UNISIC_VERSION_STRING' "$repo_dir/CMakeLists.txt" | sed -E 's/.*"([^"]+)".*/\1/')"
[ -n "$version" ] || { echo "error: no UNISIC_VERSION_STRING in CMakeLists.txt" >&2; exit 1; }
zip_dir="${3:-$(dirname "$out_dir")}"
mkdir -p "$zip_dir"
zip_dir="$(cd "$zip_dir" && pwd)"
zip_name="Unisic-$version-windows-x86_64-experimental.zip"
rm -f "$zip_dir/$zip_name"
"$(cygpath -S -u)/tar.exe" -a -c -f "$(cygpath -w "$zip_dir/$zip_name")" \
    -C "$(cygpath -w "$out_dir")" bin share
echo "packed $zip_dir/$zip_name ($(du -h "$zip_dir/$zip_name" | cut -f1))"
