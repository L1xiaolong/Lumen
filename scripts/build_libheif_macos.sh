#!/usr/bin/env bash
set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "$script_dir/libheif_decoder_only.sh"

workdir="${1:?Pass the libheif build directory}"
jobs="${2:-$(sysctl -n hw.ncpu 2>/dev/null || echo 6)}"
mkdir -p "$workdir"
workdir="$(cd "$workdir" && pwd)"
prefix="$workdir/install"

prepare_libheif_source "$workdir"
configure_libheif_decoder_only "$workdir" "$prefix" \
    -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_INSTALL_LIBDIR=lib \
    -DCMAKE_INSTALL_RPATH_USE_LINK_PATH=ON \
    -DCMAKE_PREFIX_PATH="$(brew --prefix)"
cmake --build "$workdir/build" --parallel "$jobs"
cmake --install "$workdir/build"

library="$prefix/lib/libheif.dylib"
imports="$(otool -arch arm64 -L "$library" | awk 'NR > 2 { print $1 }')"
echo "libheif imports:"
printf '%s\n' "$imports"
for decoder in libde265 libdav1d; do
    if ! grep -Eq "/${decoder}\.[^/]+\.dylib$" <<< "$imports"; then
        echo "The macOS libheif build is missing $decoder. Install libde265 and dav1d." >&2
        exit 1
    fi
done
if grep -Evq '^(/usr/lib/|/System/Library/)|/lib(de265|dav1d)\.[^/]+\.dylib$' <<< "$imports"; then
    echo "The macOS libheif build links an unexpected dependency." >&2
    exit 1
fi

mkdir -p "$prefix/share/licenses/libheif-lumen"
cp "$workdir/libheif-${libheif_version}/COPYING" "$prefix/share/licenses/libheif-lumen/"
