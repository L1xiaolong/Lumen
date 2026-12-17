<p align="center">
  <img src="assets/brand/app_icon.png" width="88" alt="Lumen icon">
</p>

<h1 align="center">Lumen</h1>

<p align="center">
  <a href="https://lumen-image-viewer.pages.dev/#download"><img src="https://img.shields.io/badge/macOS-Apple%20Silicon-000000?logo=apple&amp;logoColor=white" alt="macOS Apple Silicon (arm64)"></a>
  <a href="https://lumen-image-viewer.pages.dev/#download"><img src="https://img.shields.io/badge/Windows-x64-0078D4" alt="Windows x64"></a>
  <a href="#build-requirements"><img src="https://img.shields.io/badge/Qt-6.9%2B-41CD52?logo=qt&amp;logoColor=white" alt="Qt 6.9+"></a>
  <a href="CMakeLists.txt"><img src="https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus&amp;logoColor=white" alt="C++20"></a>
  <a href="CMakeLists.txt"><img src="https://img.shields.io/badge/CMake-3.25%2B-064F8C?logo=cmake&amp;logoColor=white" alt="CMake 3.25+"></a>
  <a href="https://github.com/L1xiaolong/Lumen/actions/workflows/release.yml"><img src="https://github.com/L1xiaolong/Lumen/actions/workflows/release.yml/badge.svg?label=CI%20%26%20Release" alt="CI &amp; Release status"></a>
</p>

<p align="center"><strong>Browse fast. Inspect pixels. Compare in sync.</strong></p>
<p align="center">A lightweight, fast, cross-platform desktop image viewer, pixel inspector, and synchronized comparison tool built with Qt 6 and C++20.</p>
<p align="center"><a href="README.md">简体中文</a> · English</p>
<p align="center">
  <a href="https://lumen-image-viewer.pages.dev/#download">Download</a> ·
  <a href="#features">Features</a> ·
  <a href="#interface-overview">Interface</a> ·
  <a href="#supported-formats">Formats</a> ·
  <a href="#building-from-source">Build</a> ·
  <a href="#distribution-and-licensing">Licensing</a>
</p>

![Lumen gallery view: project sidebar, breadcrumb and filter toolbar, large image canvas, floating zoom controls, and multi-format filmstrip](docs/images/lumen-gallery.jpg)

## Features

- **Professional formats & color management**: Native viewing for camera RAW (DNG, Canon CR2/CR3 including C-RAW, Nikon NEF, Sony ARW, Fujifilm RAF, and more), read-only JPEG XL and OpenEXR, headerless Bayer RAW10/12/16 and YUV (NV12 / NV21 / I420 / P010), and multi-frame image sequences. Supports optional LittleCMS embedded ICC conversion, display color space selection (Auto / sRGB / Display P3), and high-bit-depth preservation.
- **Fast browsing & multi-pane workspace**: Switch between Grid, List (sortable, resizable columns), and Gallery views with subfolder chips, thumbnail format badges, live search and format filtering, breadcrumb navigation, and a collapsible projects sidebar. Open 2–4 split panes for cross-folder selection with a floating **Compare Staging Dock** offering cross-pane same-name auto-matching, `A↔B` order swapping, and one-click comparison.
- **Synchronized comparison & pixel inspection**: Compare 2–4 images side by side, with a vertical split curtain, or via hold-to-preview (`B` key), with toggleable synchronized zoom/pan or single-image adjustment. The dark studio HUD toggles file info, EXIF metadata, luma histograms, viewport minimaps, and live RGB / RAW / YUV pixel coordinates; the properties inspector provides linear/log histograms, ROI statistics, and `.txt` export.
- **360° panorama & large-image performance**: Automatically detects equirectangular JPEGs with GPano metadata and streams tiles for single-scan panoramas up to 32K wide, with independent horizontal/vertical FOV controls, arrow-key turning, wheel zoom, overview thumbnail navigation, and source coordinate + RGB hover readouts. Asynchronous decoding, on-demand tiled decoding, and thumbnail caching keep large folders responsive.
- **Essential editing, batch export & undo**: Perform single or batch 90° rotation, pixel/percentage resizing, Save As, background batch export (PNG / JPEG, or preserving headerless RAW / YUV format and parameters), and per-frame sequence export. Includes up to 20 steps of session undo (`⌘Z` / `Ctrl+Z`) across browse, compare, and full-screen views for rename, copy, move, new folder, Trash/Recycle Bin, rotation, and resize.
- **Modern interface & built-in updates**: Unified window chrome with custom-drawn vector icons, instant light/dark theme switching, English and Simplified Chinese UI, customizable shortcuts with per-item reset, local diagnostic archive export, and in-app updates.

## Interface overview

### Main window · Grid view

Switch pinned projects and folders from the sidebar, navigate with breadcrumbs, search and filter by format, and browse subfolders alongside format badges (`CR3`, `JXL`, `EXR`, `DNG`, `360`) and the active display color space indicator.

![Lumen grid view: project sidebar, subfolder chips, and multi-format thumbnail badges](docs/images/lumen-grid.jpg)

### Full-screen viewing

Stay focused on the image with a floating dark toolbar (Fit, 1:1, Smooth display, Properties, Exit), edge navigation arrows, a viewport minimap, and live coordinate + RGB pixel readouts.

![Lumen full-screen view: floating studio toolbar, viewport minimap, and live RGB pixel readout](docs/images/lumen-fullscreen.jpg)

### 360° panorama preview

Press `V` on any GPano-tagged equirectangular JPEG to enter 360° view. The floating bottom dock provides directional controls, independent horizontal and vertical FOV fields, view reset, and flat-view toggle, alongside an overview locator and source RGB readout.

![Lumen 360° panorama preview: tiled 16K equirectangular JPEG with independent FOV controls and overview locator](docs/images/lumen-panorama.jpg)

### Image comparison

The dark studio comparison workspace offers Side by side, Vertical split, and Hold to preview modes with synchronized zoom and pan. Use the **HUD** menu to overlay file info, EXIF camera details, luma histograms, minimaps, and synchronized pixel values.

![Lumen two-image comparison: dark studio toolbar, EXIF info, luma histograms, and synchronized RGB pixel readouts](docs/images/lumen-compare.jpg)

### Cross-folder selection & multi-image comparison

Open 2–4 browser panes (`P1`–`P4`) to select images across different folders while preserving each pane's selection. The floating staging dock tracks the comparison queue, supports `A↔B` swapping and cross-pane auto-matching, and launches synchronized comparison with `C`.

![Lumen cross-folder selection: three images selected across two panes with the floating compare staging dock](docs/images/lumen-folders.jpg)

![Lumen cross-folder three-image comparison: three images from two folders displayed side by side in sync](docs/images/lumen-cross-compare.jpg)

## Supported formats

| Category | Formats & notes |
| --- | --- |
| Standard images | JPEG (`.jpg`, `.jpeg`), PNG (`.png`), BMP (`.bmp`, `.dib`), GIF (`.gif`) |
| Multi-frame sequences | GIF, APNG (`.apng`), MPO (`.mpo`), and multi-frame headerless RAW / YUV; supports frame stepping and per-frame export |
| Camera RAW | DNG, Canon CR2 / CR3 (including C-RAW) / CRW, Nikon NEF / NRW, Sony ARW / SR2 / SRF, Fujifilm RAF, Panasonic RW2, Olympus ORF, Pentax PEF, Samsung SRW, Sigma X3F, Leica RWL (via LibRaw) |
| HDR / Next-gen | JPEG XL (`.jxl`, first frame for animations) and OpenEXR (`.exr`, first readable flat RGB or luminance image, linear colors converted to the active display color space, histogram computed from native float values). Read-only |
| Rockchip RKRAW | Reads block-based RK-RAW V2 (`.rkraw`) with automatic Bayer layout, adjustable development, and viewing, rotation, and resizing of linear and HDR captures |
| Headerless RAW / YUV | Bayer RAW10 / RAW12 / RAW16, YUV NV12 / NV21 / I420 / P010; automatic parameter matching from filename, file size, and saved presets, plus interactive editing |
| 360° Panorama | Equirectangular JPEGs with GPano metadata; tiled streaming for single-scan images up to 32K wide |

> **Note**: Support for HEIF / HEIC and AVIF (`.heif`, `.heic`, `.avif`) has been removed on macOS and Windows. Official installers on both platforms support TIFF (.tif and .tiff) and disable WebP and DICOM decoding to keep packages lean.

## Download and run

Download the installer from Tencent Cloud COS on the **[Lumen website](https://lumen-image-viewer.pages.dev/#download)**. [GitHub Releases](https://github.com/L1xiaolong/Lumen/releases) hosts the release archive and a backup copy.

| Platform | Download | Installation |
| --- | --- | --- |
| macOS · Apple Silicon (arm64) | `Lumen-…-macos-arm64.dmg` | Open the DMG and drag `Lumen.app` into Applications |
| Windows · x64 | `Lumen-…-windows-x64-setup.exe` | Run the installer and follow the setup wizard |

Release packages bundle all runtime dependencies—no separate Qt or build tools are required (GitHub's auto-generated `Source code` archives are for building from source). macOS builds signed with Sparkle support in-app updates (unsigned builds download and verify the DMG in-app and offer to open it); installed Windows builds support confirmed silent updates.

Open Lumen, pick an image folder, select 2–4 images, and press `C` to compare. You can also launch a folder from the command line:

```sh
# macOS
open -a Lumen --args /path/to/images
```

```powershell
# Windows: run from the installation directory, or add it to PATH first
.\Lumen.exe "D:\Photos"
```

## Build requirements

These dependencies are required only when **building from source**. The repository includes CMake presets and CI release workflows for macOS arm64 and Windows x64, running builds and QML static checks on both platforms prior to release.

| Dependency | Requirements / purpose |
| --- | --- |
| Build tools | CMake 3.25+ and a C++20 compiler; Xcode Command Line Tools on macOS, MSYS2/UCRT64 recommended on Windows |
| Qt | 6.9+; `Core`, `Gui`, `Network`, `Quick`, `QuickControls2`, `QuickLayouts`, `QuickTemplates2`, `Svg`, `ShaderTools`, `LinguistTools`, and **`Qt6::GuiPrivate` private development headers matching the Qt version** |
| LibRaw / Exiv2 | LibRaw 0.21+ and Exiv2 0.28+ for camera RAW decoding and EXIF/XMP metadata |
| libjpeg-turbo | 3.1.2+ for scaled JPEG decoding, region decoding, and panorama tiles |
| libpng | Streaming large PNG decode and native-resolution viewport access |
| libdeflate / zstd | Optional streaming decode for large, non-interlaced 8-bit palette PNGs. Lossless tiles stay in memory and only the overview is cached on disk. |
| libjxl / OpenEXR | JPEG XL and OpenEXR decoding (OpenEXR 3.3+) |
| giflib | GIF decoding support |
| LittleCMS | Optional, 2.x; enables embedded ICC color management and is automatically disabled if unavailable |
| Packaging tools | Python 3.9+; `macdeployqt` and system signing/DMG tools on macOS, `windeployqt` and NSIS on Windows |

## Building from source

Clone the repository first and run all commands from the repository root:

```sh
git clone https://github.com/L1xiaolong/Lumen.git
cd Lumen
```

### macOS · Apple Silicon

After installing Homebrew and Xcode Command Line Tools:

```sh
brew install cmake qt libraw exiv2 jpeg-turbo libpng libdeflate zstd libtiff jpeg-xl openexr little-cms2 pkgconf giflib
./build_macos.sh release

# Create a DMG and portable ZIP with runtime dependencies in dist/
./build_macos.sh package
```

The built app is placed at `build/macos-preset-release/src/qml/Lumen.app`. See `./build_macos.sh --help` for custom Qt paths, code signing, and packaging options.

**Using CMake directly / Crashpad configuration**:

```sh
cmake --preset macos-release \
  -DCMAKE_PREFIX_PATH="$(brew --prefix)" \
  -DMVPVIEW_ENABLE_CRASHPAD=OFF
cmake --build --preset macos-release --parallel
```

`build_macos.sh` disables Crashpad by default. Direct CMake invocations enable it by default and require network access, Git, and the Xcode toolchain on the first build to compile the pinned Crashpad revision. Disabling Crashpad turns off crash capture while keeping logging and diagnostic archive export functional.

**macOS in-app updates (Sparkle)**:

To enable Sparkle in-app updates, generate a key pair with Sparkle's `generate_keys`, set the Actions variable `MVPVIEW_SPARKLE_PUBLIC_KEY` to the public key, and set the Actions secret `MVPVIEW_SPARKLE_PRIVATE_KEY` to the private key exported by `generate_keys -x`. The release workflow embeds Sparkle and signs both the DMG and its version-specific `lumen-appcast.xml`. Installed builds and subsequent releases must share the same key pair.

[Tencent Cloud release setup](docs/release-mirror.md)

### Windows · MSYS2 / UCRT64

Install dependencies in the **MSYS2 UCRT64 terminal**:

```sh
pacman -S --needed \
  mingw-w64-ucrt-x86_64-toolchain \
  mingw-w64-ucrt-x86_64-cmake mingw-w64-ucrt-x86_64-ninja \
  mingw-w64-ucrt-x86_64-pkgconf \
  mingw-w64-ucrt-x86_64-qt6-base mingw-w64-ucrt-x86_64-qt6-declarative \
  mingw-w64-ucrt-x86_64-qt6-svg mingw-w64-ucrt-x86_64-qt6-shadertools \
  mingw-w64-ucrt-x86_64-qt6-tools \
  mingw-w64-ucrt-x86_64-libraw mingw-w64-ucrt-x86_64-exiv2 \
  mingw-w64-ucrt-x86_64-libjpeg-turbo mingw-w64-ucrt-x86_64-libpng mingw-w64-ucrt-x86_64-libdeflate mingw-w64-ucrt-x86_64-zstd \
  mingw-w64-ucrt-x86_64-libtiff mingw-w64-ucrt-x86_64-libjxl mingw-w64-ucrt-x86_64-openexr \
  mingw-w64-ucrt-x86_64-lcms2 mingw-w64-ucrt-x86_64-python \
  mingw-w64-ucrt-x86_64-nsis
```

Then run `build_windows.cmd` from PowerShell (it scopes the execution policy to the build process only):

```powershell
$env:MSYS2_UCRT64 = "C:/msys64/ucrt64"
.\build_windows.cmd -Toolchain msys2 -Mode release

# Create an NSIS installer and portable ZIP in dist/
.\build_windows.cmd -Toolchain msys2 -Mode package
```

**Using CMake directly / building with MSVC**:

You can build directly inside the UCRT64 terminal:

```sh
export MSYS2_UCRT64="C:/msys64/ucrt64"
cmake --preset windows-msys2-release
cmake --build --preset windows-msys2-release --parallel
```

The script also supports `-Toolchain msvc` (Visual Studio 2022 x64). Prepare a matching Qt SDK and configure the vcpkg toolchain; see [vcpkg.json](vcpkg.json) for image library dependencies (`color-management` enables ICC support). Run `.\build_windows.cmd -Help` for all options.

## Distribution and licensing

**Original code is licensed under MIT. Complete installers bundling third-party dependencies must also comply with those dependencies' licenses.**

- **Project code and original assets**: Licensed under the [MIT License](LICENSE), allowing use, modification, and redistribution with copyright and license notices retained. All UI SVG icons are project-authored artwork.
- **Third-party components**: Qt, LibRaw, Exiv2, libjpeg-turbo, libjxl, OpenEXR, LittleCMS, miniz, Sparkle, and optional Crashpad components retain their respective licenses; see [Third-party notices](THIRD_PARTY_NOTICES.md). In particular, [Exiv2 is licensed under GPL-2.0-or-later](https://exiv2.org/download.html), so distributing a complete application linked against it requires complying with the applicable GPL licensing and source-delivery requirements beyond this repository's MIT license.
