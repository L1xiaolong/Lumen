# Shared source and codec configuration for the Windows and macOS packages.
readonly libheif_version="1.23.7"
readonly libheif_tarball_sha256="f7483e818503ea6224c8863e4a56ac02c7089021a98472c811c12aa19faf2475"
readonly libheif_tarball_url="https://github.com/strukturag/libheif/releases/download/v${libheif_version}/libheif-${libheif_version}.tar.gz"

prepare_libheif_source() {
    local workdir="$1"
    local archive="$workdir/libheif.tar.gz"
    if [[ ! -f "$archive" ]]; then
        echo "Downloading libheif ${libheif_version}..."
        curl --fail --silent --show-error --location --retry 3 \
            "$libheif_tarball_url" --output "$archive.part"
        mv "$archive.part" "$archive"
    fi
    if [[ "$(cmake -E sha256sum "$archive" | cut -d' ' -f1)" != "$libheif_tarball_sha256" ]]; then
        echo "libheif source archive failed SHA-256 verification: $archive" >&2
        return 1
    fi
    tar -xzf "$archive" -C "$workdir"
}

configure_libheif_decoder_only() {
    local workdir="$1"
    local prefix="$2"
    shift 2
    cmake -S "$workdir/libheif-${libheif_version}" -B "$workdir/build" \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" \
        -DBUILD_SHARED_LIBS=ON -DENABLE_PLUGIN_LOADING=OFF \
        -DWITH_LIBDE265=ON -DWITH_LIBDE265_PLUGIN=OFF \
        -DWITH_DAV1D=ON -DWITH_DAV1D_PLUGIN=OFF \
        -DWITH_AOM_DECODER=OFF -DWITH_AOM_ENCODER=OFF \
        -DWITH_X265=OFF -DWITH_X264=OFF -DWITH_KVAZAAR=OFF \
        -DWITH_UVG266=OFF -DWITH_VVDEC=OFF -DWITH_VVENC=OFF \
        -DWITH_SvtEnc=OFF -DWITH_RAV1E=OFF \
        -DWITH_OpenH264_DECODER=OFF -DWITH_OpenH264_ENCODER=OFF \
        -DWITH_OpenJPEG_DECODER=OFF -DWITH_OpenJPEG_ENCODER=OFF \
        -DWITH_OPENJPH_DECODER=OFF -DWITH_OPENJPH_ENCODER=OFF \
        -DWITH_JPEG_DECODER=OFF -DWITH_JPEG_ENCODER=OFF \
        -DWITH_FFMPEG_DECODER=OFF -DWITH_WEBCODECS=OFF \
        -DWITH_UNCOMPRESSED_CODEC=OFF -DWITH_HEADER_COMPRESSION=OFF \
        -DWITH_LIBSHARPYUV=OFF \
        -DWITH_EXAMPLES=OFF -DWITH_EXAMPLE_HEIF_THUMB=OFF -DWITH_EXAMPLE_HEIF_VIEW=OFF \
        -DWITH_GDK_PIXBUF=OFF -DBUILD_TESTING=OFF -DBUILD_DOCUMENTATION=OFF \
        -DBUILD_DEVELOPMENT_TOOLS=OFF "$@"
}
