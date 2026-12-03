#!/usr/bin/env bash
# Source archive for the Packit/COPR builds (.packit.yaml `create-archive`).
#
# Packit's built-in archive step is `git archive`, which writes a gitlink for a
# submodule instead of its content. CMakeLists.txt does
# add_subdirectory(external/unisic-kit), so a COPR build from such an archive
# dies at configure time with "does not contain a CMakeLists.txt file". Every
# release from 0.8 on carries that submodule, hence this action.
#
# Same trick as the release workflow's Arch source tarball: archive the
# superproject and the kit separately, concatenate the UNCOMPRESSED tars, then
# gzip the result. Packit reads the LAST line of stdout as the archive path, so
# nothing else may be printed there.
set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
cd "$root"

# Packit exports the version it resolved from the tag; the CMakeLists value is
# the fallback for a local `packit srpm` run outside a release.
version="${PACKIT_PROJECT_VERSION:-}"
if [ -z "$version" ]; then
    version="$(sed -n 's/^set(UNISIC_VERSION_STRING "\([^"]*\)").*/\1/p' CMakeLists.txt)"
fi
[ -n "$version" ] || { printf 'Cannot determine the version\n' >&2; exit 1; }

# unisic.spec's Source0 basename is unisic-<version>.tar.gz, and %autosetup
# expects the tree inside to be prefixed unisic-<version>/.
archive="${PACKIT_PROJECT_ARCHIVE:-unisic-${version}.tar.gz}"
prefix="unisic-${version}"

# Packit's clone has the gitlinks but not the submodules' objects. CTranslate2
# needs its two CPU submodules (spdlog for logging, cpu_features for the ISA
# dispatch); the CUDA ones are gigabytes and are not used by this build, so do
# not recurse into them.
git submodule update --init external/unisic-kit external/whisper.cpp \
    external/CTranslate2 external/sentencepiece >&2
git -C external/CTranslate2 submodule update --init \
    third_party/spdlog third_party/cpu_features >&2

tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT

git -c safe.directory="$root" \
    archive --format=tar --prefix="${prefix}/" -o "${tmp}/src.tar" HEAD
# Every add_subdirectory()'d runtime must be in the archive: the kit (0.8+),
# whisper.cpp (ASR), CTranslate2 and SentencePiece (translation), plus the two
# nested CTranslate2 submodules it builds unconditionally. A missing one makes
# configure stop with "does not contain a CMakeLists.txt file".
for sub in external/unisic-kit external/whisper.cpp external/CTranslate2 \
           external/sentencepiece external/CTranslate2/third_party/spdlog \
           external/CTranslate2/third_party/cpu_features; do
    git -C "$sub" -c safe.directory="${root}/$sub" \
        archive --format=tar --prefix="${prefix}/$sub/" -o "${tmp}/sub.tar" HEAD
    tar --concatenate --file="${tmp}/src.tar" "${tmp}/sub.tar"
done
gzip -c "${tmp}/src.tar" > "$archive"

printf '%s\n' "$archive"
