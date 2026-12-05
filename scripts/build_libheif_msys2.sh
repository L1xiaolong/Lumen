#!/usr/bin/env bash
# Build the size-optimized libheif used by the Windows packages.
#
# The MSYS2 distribution package bundles every codec plugin: HEVC encoders
# (x265), AV1 codecs (AOM, SVT-AV1, rav1e), AVC/J2K encoders and their
# support libraries (cryptopp, openjph, ...). Lumen only decodes HEIF/AVIF
# sequences, so this build keeps exactly:
#   - libde265  (HEVC decoding)
#   - dav1d     (AV1 decoding)
# Everything else is disabled, which removes x265, libaom, x264, libSvtAv1,
# librav1e, libkvazaar, libopenh264, libopenjph, libsharpyuv, libbrotli and
# libcryptopp from the deployed runtime closure. Saving frames back as AVIF
# (which needs the AOM encoder) is intentionally not available with this
# build. libsharpyuv ships inside the MSYS2 libwebp package, which this
# dependency set does not install; libheif uses its built-in YUV conversion.
#
# The pinned tarball is the official upstream release and its SHA-256 is
# verified. The upstream COPYING notice is installed beside the prefix so
# packaging can collect the LGPL license evidence.
#
# Environment:
#   LIBHEIF_MSYS2_PREFIX  Install prefix (default: /ucrt64; a Windows path
#                         is converted with cygpath, e.g. from
#                         build_windows.ps1).
set -euo pipefail

script_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "$script_dir/libheif_decoder_only.sh"

prefix="${LIBHEIF_MSYS2_PREFIX:-/ucrt64}"
if [[ "$prefix" == *:* ]] && command -v cygpath >/dev/null 2>&1; then
    prefix="$(cygpath -u "$prefix")"
fi

workdir="$(mktemp -d)"
trap 'rm -rf "$workdir"' EXIT

prepare_libheif_source "$workdir"
configure_libheif_decoder_only "$workdir" "$prefix" -G Ninja
cmake --build "$workdir/build" --parallel
cmake --install "$workdir/build"
# Match the stripped MSYS2 distribution packages; without this the DLL
# carries ~1.3 MB of COFF symbol data.
strip --strip-unneeded "$prefix/bin/libheif.dll"

install -Dm644 "$workdir/libheif-${libheif_version}/COPYING" \
    "$prefix/share/licenses/libheif-lumen/COPYING"

# Produce the runtime license catalog consumed by
# scripts/collect_runtime_licenses.py --catalog during packaging. The custom
# build is not part of the pacman database, so this binds its SHA-256 and
# license evidence explicitly; the hash is regenerated with each build.
libheif_sha256="$(sha256sum "$prefix/bin/libheif.dll" | cut -d' ' -f1)"
install -Dm644 /dev/stdin "$prefix/share/libheif-lumen-runtime-catalog.json" <<CATALOG
{
  "schema_version": 1,
  "components": [
    {
      "id": "libheif-lumen",
      "version": "${libheif_version}",
      "homepage": "https://github.com/strukturag/libheif",
      "declared_license": "LGPL-3.0-only AND MIT",
      "source_reference": "https://github.com/strukturag/libheif/releases/tag/v${libheif_version}",
      "notices": ["licenses/libheif-lumen/COPYING"],
      "files": [
        { "path": "libheif.dll", "sha256": "${libheif_sha256}" }
      ]
    }
  ]
}
CATALOG

# The slim DLL must link the required decoders and none of the dropped
# codec stacks. This keeps a future libheif configuration change from
# silently re-inflating the Windows package.
imported_dlls="$(objdump -p "$prefix/bin/libheif.dll" |
    sed -n 's/.*DLL Name: *//p' | sort -u)"
echo "libheif imports:"$'\n'"$imported_dlls"
readonly forbidden='libx265|libx264|libaom|libSvtAv1|librav1e|libkvazaar|libopenh264|libopenjp2|libopenjph|libsharpyuv|libbrotli'
if grep -Eiq "$forbidden" <<<"$imported_dlls"; then
    echo "libheif still imports a codec DLL excluded by this build." >&2
    exit 1
fi
for required in libde265-0.dll libdav1d-7.dll; do
    grep -qix "$required" <<<"$imported_dlls" || {
        echo "libheif does not import $required as expected." >&2
        exit 1
    }
done
echo "Installed size-optimized libheif ${libheif_version} into ${prefix}."
