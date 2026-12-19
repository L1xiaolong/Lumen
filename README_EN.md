<p align="center">
  <img src="assets/brand/app_icon.png" width="84" alt="Lumen icon">
</p>

<h1 align="center">Lumen</h1>

<p align="center"><strong>Browse fast. Inspect pixels. Compare in sync.</strong></p>
<p align="center">A lightweight cross-platform desktop image viewer for photo culling, imaging engineering, and pixel-level comparison—built with Qt 6 and C++20.</p>

<p align="center">
  <a href="https://lumen-image-viewer.pages.dev/#download"><img src="https://img.shields.io/badge/macOS-Apple%20Silicon-000000?logo=apple&amp;logoColor=white" alt="macOS Apple Silicon (arm64)"></a>
  <a href="https://lumen-image-viewer.pages.dev/#download"><img src="https://img.shields.io/badge/Windows-x64-0078D4" alt="Windows x64"></a>
  <a href="#building-from-source"><img src="https://img.shields.io/badge/Qt-6.9%2B-41CD52?logo=qt&amp;logoColor=white" alt="Qt 6.9+"></a>
  <a href="CMakeLists.txt"><img src="https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus&amp;logoColor=white" alt="C++20"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/Source-MIT-6366F1" alt="Source: MIT License"></a>
  <a href="THIRD_PARTY_NOTICES.md"><img src="https://img.shields.io/badge/Binaries-GPL--2.0%2B%20(Exiv2)-4B5563" alt="Bundled Binaries: GPL-2.0-or-later (Exiv2)"></a>
  <a href="https://github.com/L1xiaolong/Lumen/actions/workflows/release.yml"><img src="https://github.com/L1xiaolong/Lumen/actions/workflows/release.yml/badge.svg?label=CI%20%26%20Release" alt="CI &amp; Release status"></a>
</p>

<p align="center"><a href="README.md">简体中文</a> · English</p>

<p align="center">
  <a href="https://lumen-image-viewer.pages.dev/#download"><strong>Download</strong></a> ·
  <a href="#why-lumen">Features</a> ·
  <a href="#visual-tour">Visual Tour</a> ·
  <a href="#supported-formats">Formats</a> ·
  <a href="#keyboard-shortcuts">Shortcuts</a> ·
  <a href="#building-from-source">Build</a> ·
  <a href="#distribution-and-licensing">Licensing</a>
</p>

<p align="center">
  <a href="docs/images/lumen-demo.mp4">
    <img src="docs/images/lumen-demo.gif" width="100%" alt="Lumen walkthrough: main workspace, rapid browsing, multi-image sync comparison, and cross-folder comparison">
  </a>
</p>
<p align="center">
  <sub>14-second walkthrough: <code>01 Workspace</code> · <code>02 Fast Viewing</code> · <code>03 Multi-File Compare</code> · <code>04 Cross-Folder Compare</code> — <a href="docs/images/lumen-demo.mp4">Watch HD MP4 (1280×738)</a></sub>
</p>

---

## Why Lumen

<table>
  <tr>
    <td width="50%" valign="top">
      <strong>Ultra-Fast Browsing &amp; Streaming Decode</strong><br>
      Switch between Grid, List, and Gallery views with thumbnail caching, live search, format filters, and drag-box selection. Large PNG and TIFF files use streaming previews with async on-demand viewport decoding and async pixel sampling so zooming never blocks the UI.
    </td>
    <td width="50%" valign="top">
      <strong>Multi-File Relative Sync Comparison</strong><br>
      Compare 2–4 images side by side, with a vertical split curtain, or via hold-<code>B</code> A/B preview. Relative sync matches screen displacement across differing resolutions, while the unified HUD toggles EXIF, luma histograms, minimaps, and RGB / RAW / YUV readouts.
    </td>
  </tr>
  <tr>
    <td width="50%" valign="top">
      <strong>Cross-Folder Split-Pane Workspace</strong><br>
      An expandable projects sidebar supports pinning, drag-and-drop, and undo removal. Open up to 4 panes (paste a path or drop 1–4 folders into an empty pane); the floating Compare Staging Dock keeps selections across panes, auto-matches identical filenames, swaps <code>A↔B</code>, and launches comparison with <code>C</code>.
    </td>
    <td width="50%" valign="top">
      <strong>RAW / YUV / RKRAW &amp; Color Management</strong><br>
      Native viewing for camera RAW (CR2 / CR3 / DNG / NEF / ARW, etc.), TIFF, Rockchip RKRAW, read-only JPEG XL / OpenEXR, and headerless Bayer RAW10/12/16 &amp; YUV. Supports LittleCMS embedded ICC conversion, Auto / sRGB / Display P3 output, and high-bit-depth preservation.
    </td>
  </tr>
  <tr>
    <td width="50%" valign="top">
      <strong>Unified Inspector &amp; 360° Panorama</strong><br>
      The inspector combines properties, linear/log histograms, ROI statistics (with <code>.txt</code> export), and RAW / YUV / RKRAW controls (including a CFA color-rendering toggle). GPano-tagged equirectangular JPEGs stream in tiles up to 32K wide with independent H/V FOV controls.
    </td>
    <td width="50%" valign="top">
      <strong>In-App File Management &amp; 20-Step Undo/Redo</strong><br>
      Create, rename, move, copy, and trash files or folders in place; drag across panes or out to Finder / Explorer; transfer with <code>F5</code>/<code>F6</code>. Includes batch rename with live preview, conflict resolution, cancelable background batch export, auto-refresh via filesystem watcher, and 20-step undo/redo (with sidecars &amp; backups).
    </td>
  </tr>
</table>

---

## Visual Tour

<table>
  <tr>
    <td width="50%" valign="top">
      <img src="docs/images/lumen-grid.jpg" alt="Lumen grid view">
      <p><strong>Grid View · Projects Sidebar</strong><br>Expand nested folders and create folders in place, with crisp <code>YUV</code>, <code>RAW</code>, <code>CR2</code>, <code>CR3</code>, <code>DNG</code>, and <code>360</code> format badges plus the active display color space.</p>
    </td>
    <td width="50%" valign="top">
      <img src="docs/images/lumen-gallery.jpg" alt="Lumen gallery view">
      <p><strong>Gallery View · Rapid Switching</strong><br>Large canvas paired with a multi-format filmstrip and floating zoom dock, displaying resolution, bit depth, format, decimal file size, and live hover pixel values.</p>
    </td>
  </tr>
</table>

<p>
  <img src="docs/images/lumen-compare.jpg" alt="Lumen two-image comparison">
</p>
<p><strong>Two-Image Sync Comparison · Dark Studio</strong> — Side-by-side, vertical split curtain, and hold-to-preview modes with relative sync. Use the <strong>HUD</strong> menu to overlay file info, EXIF, luma histograms, viewport minimaps, and synchronized RGB pixel readouts.</p>

<table>
  <tr>
    <td width="50%" valign="top">
      <img src="docs/images/lumen-folders.jpg" alt="Lumen cross-folder selection">
      <p><strong>Cross-Folder Split-Pane Selection</strong><br>Browse 2–4 folders (<code>P1</code>–<code>P4</code>) simultaneously while the floating staging dock collects selections, suggests same-name matches, and swaps <code>A↔B</code>.</p>
    </td>
    <td width="50%" valign="top">
      <img src="docs/images/lumen-cross-compare.jpg" alt="Lumen three-image comparison">
      <p><strong>Multi-Image Sync Comparison</strong><br>Press <code>C</code> to compare 2–4 images side by side in sync, inspecting exposure, histograms, and fine pixel detail together.</p>
    </td>
  </tr>
</table>

<p>
  <img src="docs/images/lumen-raw-inspector.jpg" alt="Lumen dark theme and RAW/YUV inspector">
</p>
<p><strong>Dark Theme &amp; Unified Inspector</strong> — Switch instantaneously between light and dark themes. Press <code>⌘I</code> / <code>Alt+Enter</code> to toggle the inspector across <strong>Properties</strong> and <strong>RAW / YUV</strong> tabs, managing presets and tuning frame layout, storage layout, and Bayer development for an 8000×6000 16-bit headerless RAW file.</p>

<table>
  <tr>
    <td width="50%" valign="top">
      <img src="docs/images/lumen-fullscreen.jpg" alt="Lumen full-screen view">
      <p><strong>Full-Screen Viewing</strong><br>Starts distraction-free with only a minimal file info pill; move the pointer or right-click <strong>Display</strong> to toggle the toolbar, minimap, and pixel readout. Exiting restores selection to the last viewed image.</p>
    </td>
    <td width="50%" valign="top">
      <img src="docs/images/lumen-panorama.jpg" alt="Lumen 360 panorama preview">
      <p><strong>360° Panorama Preview</strong><br>Press <code>V</code> on any GPano-tagged JPEG for tiled streaming up to 32K wide, complete with independent horizontal and vertical FOV controls.</p>
    </td>
  </tr>
</table>

---

## Supported Formats

| Category | Formats & Highlights |
| --- | --- |
| **Standard images** | JPEG (`.jpg`, `.jpeg`), PNG (`.png`), TIFF (`.tif`, `.tiff`), BMP (`.bmp`, `.dib`), GIF (`.gif`); large PNG / TIFF support streaming preview and async viewport decode/sampling |
| **Multi-frame sequences** | GIF, APNG (`.apng`), multi-page TIFF, MPO (`.mpo`), and multi-frame headerless RAW / YUV; full-screen frame stepping and per-frame export |
| **Camera RAW** | DNG, Canon CR2 / CR3 (incl. C-RAW) / CRW, Nikon NEF / NRW, Sony ARW / SR2 / SRF, Fujifilm RAF, Panasonic RW2, Olympus ORF, Pentax PEF, Samsung SRW, Sigma X3F, Leica RWL (LibRaw) |
| **HDR / Next-gen** | JPEG XL (`.jxl`, first frame for animations) and OpenEXR (`.exr`, first readable flat RGB or luminance image, automatic linear color conversion, native float histogram); read-only |
| **Rockchip RKRAW** | Block-based RK-RAW V2 (`.rkraw`); reads Bayer layout and dimensions from header, supports linear and HDR exposures (view/rotate/resize) with per-image black/white level, demosaic, color rendering, white balance, and CCM controls (with reset) |
| **Headerless RAW / YUV** | Bayer RAW10 / RAW12 / RAW16, YUV NV12 / NV21 / I420 / P010; auto-matched via filename, file size, and saved presets, with interactive editing and CFA color-rendering toggle |
| **360° Panorama** | Equirectangular JPEGs with GPano metadata; tiled streaming for single-scan images up to 32K wide |

> [!NOTE]
> HEIF / HEIC and AVIF support has been removed on macOS and Windows. Official installers include TIFF (`.tif` / `.tiff`) and disable WebP and DICOM decoders to keep packages lean. Windows fully supports reading and writing EXIF / XMP metadata on paths containing non-ASCII characters.

---

## Download & Quick Start

Download the latest installer from Tencent Cloud COS on the **[Lumen website](https://lumen-image-viewer.pages.dev/#download)**; release archives and backup copies live on [GitHub Releases](https://github.com/L1xiaolong/Lumen/releases). All runtime dependencies are bundled—no separate Qt installation required.

| Platform | Package | Installation |
| --- | --- | --- |
| **macOS · Apple Silicon (arm64)** | `Lumen-…-macos-arm64.dmg` | Open the DMG and drag `Lumen.app` into Applications |
| **Windows · x64** | `Lumen-…-windows-x64-setup.exe` | Run the setup wizard (optional desktop shortcut) |

Lumen checks for and downloads updates from Tencent Cloud COS: Sparkle-signed macOS builds update directly in-app (unsigned builds download and verify the DMG before prompting to open), and installed Windows builds support confirmed silent updates.

Open a folder, select 2–4 images, and press `C` to compare—or launch directly from the terminal:

```sh
# macOS
open -a Lumen --args /path/to/images

# Windows (PowerShell)
.\Lumen.exe "D:\Photos"
```

---

## Keyboard Shortcuts

Core shortcuts can be customized and individually reset under **Settings → Shortcuts**.

| Action | macOS | Windows | Action | macOS | Windows |
| --- | --- | --- | --- | --- | --- |
| Open folder | `⌘O` | `Ctrl+O` | Compare selected (2–4) | `C` | `C` |
| Search folder | `⌘F` | `Ctrl+F` | Copy / move to other pane | `F5` / `F6` | `F5` / `F6` |
| Go to folder | `⌘⇧G` | `Alt+D` / `Ctrl+L` | Duplicate | `⌘D` | `Ctrl+D` |
| New folder | `⌘⇧N` | `Ctrl+Shift+N` | Rename | `Return` | `F2` |
| Toggle sidebar | `⌘⌥S` | `Ctrl+B` | Trash / Recycle Bin | `⌘⌫` | `Delete` |
| Inspector / info | `⌘I` | `Alt+Enter` | Undo / Redo | `⌘Z` / `⌘⇧Z` | `Ctrl+Z` / `Ctrl+Y` |
| Fit / 1:1 pixels | `F` / `1` | `F` / `1` | Hold to preview B | Hold `B` | Hold `B` |
| Toggle 360° view | `V` | `V` | Open settings | `⌘,` | `Ctrl+,` |

---

## Building from Source

Required only when compiling from source. The repository includes CMake presets and CI release workflows for macOS arm64 and Windows x64 (running builds and QML static checks before publishing).

```sh
git clone https://github.com/L1xiaolong/Lumen.git
cd Lumen
```

<details>
<summary><strong>View build dependencies</strong> (Qt 6.9+, C++20, CMake 3.25+, and codec libraries)</summary>

<br>

| Dependency | Requirements / Purpose |
| --- | --- |
| Build tools | CMake 3.25+ and a C++20 compiler (macOS: Xcode Command Line Tools; Windows: MSYS2/UCRT64 recommended) |
| Qt | 6.9+; `Core`, `Gui`, `Network`, `Quick`, `QuickControls2`, `QuickLayouts`, `QuickTemplates2`, `Svg`, `ShaderTools`, `LinguistTools`, and **matching `Qt6::GuiPrivate` private development headers** |
| LibRaw / Exiv2 | LibRaw 0.21+ and Exiv2 0.28+ for camera RAW decoding and EXIF/XMP metadata |
| libjpeg-turbo | 3.1.2+ for scaled JPEG decoding, region decoding, and panorama tiles |
| libpng / libtiff | libpng 1.6+ and libtiff for standard/multi-page TIFF and streaming large PNG/TIFF viewport reads |
| libdeflate / zstd | Optional; streaming decode for large non-interlaced 8-bit palette PNGs (lossless compressed tiles in memory, overview only on disk) |
| libjxl / OpenEXR | JPEG XL and OpenEXR decoding (OpenEXR 3.3+) |
| giflib | GIF decoding and writing support |
| LittleCMS | Optional, 2.x; embedded ICC color management (automatically disabled if unavailable) |
| Packaging tools | Python 3.9+; `macdeployqt` & signing/DMG tools on macOS, `windeployqt` & NSIS on Windows |

</details>

<details>
<summary><strong>macOS · Apple Silicon build &amp; packaging</strong></summary>

<br>

After installing Homebrew and Xcode Command Line Tools:

```sh
brew install cmake qt libraw exiv2 jpeg-turbo libpng libdeflate zstd libtiff jpeg-xl openexr little-cms2 pkgconf giflib
./build_macos.sh release

# Create a DMG and portable ZIP with runtime dependencies in dist/
./build_macos.sh package
```

The built app is placed at `build/macos-preset-release/src/qml/Lumen.app`. See `./build_macos.sh --help` for custom options.

**Direct CMake invocation**:

```sh
cmake --preset macos-release \
  -DCMAKE_PREFIX_PATH="$(brew --prefix)" \
  -DMVPVIEW_ENABLE_CRASHPAD=OFF
cmake --build --preset macos-release --parallel
```

`build_macos.sh` disables Crashpad by default; direct CMake calls enable it by default (first configure requires network, Git, and Xcode to compile the pinned Crashpad revision). Disabling Crashpad turns off crash capture while keeping logging and diagnostic archive export working.

**Sparkle in-app updates**: Generate a key pair with Sparkle's `generate_keys`, set the Actions variable `MVPVIEW_SPARKLE_PUBLIC_KEY` (public key) and secret `MVPVIEW_SPARKLE_PRIVATE_KEY` (exported via `generate_keys -x`). The release workflow embeds Sparkle and signs both the DMG and its version-specific `lumen-appcast.xml`.

</details>

<details>
<summary><strong>Windows · MSYS2 / UCRT64 &amp; MSVC build</strong></summary>

<br>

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
  mingw-w64-ucrt-x86_64-libjpeg-turbo mingw-w64-ucrt-x86_64-libpng \
  mingw-w64-ucrt-x86_64-libtiff mingw-w64-ucrt-x86_64-libdeflate \
  mingw-w64-ucrt-x86_64-zstd mingw-w64-ucrt-x86_64-libjxl \
  mingw-w64-ucrt-x86_64-openexr mingw-w64-ucrt-x86_64-giflib \
  mingw-w64-ucrt-x86_64-lcms2 mingw-w64-ucrt-x86_64-python \
  mingw-w64-ucrt-x86_64-nsis
```

Run `build_windows.cmd` from PowerShell:

```powershell
$env:MSYS2_UCRT64 = "C:/msys64/ucrt64"
.\build_windows.cmd -Toolchain msys2 -Mode release

# Create an NSIS installer and portable ZIP in dist/
.\build_windows.cmd -Toolchain msys2 -Mode package
```

Or build directly inside the UCRT64 terminal:

```sh
export MSYS2_UCRT64="C:/msys64/ucrt64"
cmake --preset windows-msys2-release
cmake --build --preset windows-msys2-release --parallel
```

The script also supports `-Toolchain msvc` (Visual Studio 2022 x64) with a matching Qt SDK and vcpkg toolchain; see [vcpkg.json](vcpkg.json) (`color-management` enables ICC support) and `.\build_windows.cmd -Help`.

</details>

---

## Privacy & Network

- **Local-first, no telemetry**: Lumen includes no analytics, tracking, or advertising SDKs. Image browsing, decoding, histograms, and diagnostic logs stay local; macOS Crashpad stores reports locally only with network uploads disabled.
- **Automatic update checks**: By default, Lumen sends an HTTPS request to the configured update endpoint after startup to check for new releases (standard HTTP headers include your IP address and `User-Agent: Lumen/<version>`). Turn this off under **Settings → General → Automatically check for updates** for fully offline use.
- **Diagnostic exports**: Exported diagnostic ZIP archives exclude crash dumps (`.dmp`) by default, and the UI warns before opting in that dumps may contain file paths and memory fragments.

---

## Distribution and Licensing

**Original source code and assets are licensed under MIT. Complete installers bundling Exiv2 (GPL-2.0-or-later) must be distributed under GPL-2.0-or-later-compatible terms.**

- **Project source & original assets**: Licensed under the [MIT License](LICENSE). All 20×20 UI SVG icons are project-authored artwork.
- **Prebuilt installers & third-party components**: Qt, LibRaw, Exiv2, libjpeg-turbo, libpng, libtiff, giflib, libjxl, OpenEXR, LittleCMS, miniz, libdeflate (including `third_party/deflate_stream`), Sparkle, and optional zstd and Crashpad retain their respective licenses; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). In particular, [Exiv2 is licensed under GPL-2.0-or-later](https://exiv2.org/download.html), so distributing a complete application linked against it requires complying with the applicable GPL licensing and source-delivery requirements.
