<p align="center">
  <img src="assets/brand/app_icon.png" width="88" alt="Lumen 图标">
</p>

<h1 align="center">Lumen</h1>

<p align="center">
  <a href="https://lumen-image-viewer.pages.dev/#download"><img src="https://img.shields.io/badge/macOS-Apple%20Silicon-000000?logo=apple&amp;logoColor=white" alt="macOS Apple Silicon (arm64)"></a>
  <a href="https://lumen-image-viewer.pages.dev/#download"><img src="https://img.shields.io/badge/Windows-x64-0078D4" alt="Windows x64"></a>
  <a href="#环境依赖"><img src="https://img.shields.io/badge/Qt-6.9%2B-41CD52?logo=qt&amp;logoColor=white" alt="Qt 6.9+"></a>
  <a href="CMakeLists.txt"><img src="https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus&amp;logoColor=white" alt="C++20"></a>
  <a href="CMakeLists.txt"><img src="https://img.shields.io/badge/CMake-3.25%2B-064F8C?logo=cmake&amp;logoColor=white" alt="CMake 3.25+"></a>
  <a href="https://github.com/L1xiaolong/Lumen/actions/workflows/release.yml"><img src="https://github.com/L1xiaolong/Lumen/actions/workflows/release.yml/badge.svg?label=CI%20%26%20Release" alt="CI &amp; Release status"></a>
</p>

<p align="center"><strong>轻快看图，细看像素，同步比较</strong></p>
<p align="center">基于 Qt 6 与 C++20 打造的轻量化跨平台专业桌面图片浏览、像素检视与同步对比工具</p>
<p align="center">简体中文 · <a href="README_EN.md">English</a></p>
<p align="center">
  <a href="https://lumen-image-viewer.pages.dev/#download">下载安装</a> ·
  <a href="#核心特性">核心特性</a> ·
  <a href="#界面一览">界面一览</a> ·
  <a href="#支持格式">支持格式</a> ·
  <a href="#构建方法">构建方法</a> ·
  <a href="#分发与许可证">分发与许可证</a>
</p>

![Lumen 画廊主界面：侧栏项目导航、顶部筛选工具栏、大图画布、悬浮缩放条与多格式底部胶片条](docs/images/lumen-gallery.jpg)

## 核心特性

- **专业格式与色彩管理**：原生支持主流相机 RAW（DNG、Canon CR2/CR3 含 C-RAW、Nikon NEF、Sony ARW、Fujifilm RAF 等）、只读 JPEG XL 与 OpenEXR、无头 Bayer RAW10/12/16 与 YUV（NV12 / NV21 / I420 / P010），以及多帧序列浏览。支持 LittleCMS 内嵌 ICC 色彩转换、显示色彩空间切换（自动 / sRGB / Display P3）与高色深保留。
- **高效浏览与多窗格工作区**：提供网格、列表（可排序、可调列宽）与画廊三种视图，内置子文件夹快捷入口、缩略图格式徽章、实时搜索与格式筛选、面包屑路径和可固定项目侧栏。支持 2～4 分屏跨文件夹选图，底部悬浮对比暂存栏支持跨窗格同名自动匹配、`A↔B` 顺序互换与一键进入对比。
- **同步对比与像素级检视**：支持 2～4 张图片并排对比、拉帘对比（垂直分割）与按住 `B` 键快速 A/B 预览，可自由切换同步缩放/平移或按住修饰键单图微调。暗色工作台提供统一的信息层（HUD）开关，随时查看文件信息、EXIF、亮度直方图、视口缩略图及 RGB / RAW / YUV 像素坐标读数；属性面板支持线性/对数直方图、ROI 区域统计与 `.txt` 报告导出。
- **360° 全景与大尺寸图像优化**：自动识别带 GPano 标记的等距柱状 JPEG，分块流式渲染最高 32K 像素宽的单扫描全景图，支持独立调节水平/垂直视场角（FOV）、方向键转动视角、滚轮缩放、左下角缩略图定位及悬停查看原图坐标与 RGB 值。大尺寸图像结合异步解码、按需局部解码与缩略图缓存，保持浏览与缩放流畅。
- **常用处理、批量导出与可撤销工作流**：支持单图与批量 90° 旋转、像素/百分比缩放、另存为与后台批量导出（PNG / JPEG，无头 RAW / YUV 可保留原格式与解码参数），以及逐帧保存多帧图像。内置最多 20 步文件与编辑撤销（`⌘Z` / `Ctrl+Z`），覆盖重命名、复制、移动、新建文件夹、移入废纸篓/回收站、旋转与缩放。
- **现代交互与开箱即用**：统一窗口标题栏与重绘矢量图标，支持亮暗主题即时切换、中英文界面、可自定义并单独重置的快捷键、本地诊断日志导出以及应用内更新。

## 界面一览

### 主界面 · 网格视图

侧栏快速切换固定项目与目录，顶栏提供面包屑导航、搜索、格式筛选与视图切换；网格视图清晰呈现子文件夹入口与 `CR3`、`JXL`、`EXR`、`DNG`、`360` 等格式徽章，底部状态栏实时显示当前显示色彩空间。

![Lumen 网格主界面：项目侧栏、子文件夹快捷入口与多格式缩略图徽章](docs/images/lumen-grid.jpg)

### 全屏看图

全屏聚焦画面本身，顶部暗色悬浮工具栏集成适应窗口、1:1 原始像素、平滑显示、图像属性与退出按钮，配合边缘切图导航、左下角视口缩略图及右下角实时坐标与 RGB 像素读数。

![Lumen 全屏看图：悬浮工具栏、视口缩略图与实时 RGB 像素读数](docs/images/lumen-fullscreen.jpg)

### 360° 全景预览

识别 GPano 元数据后可按 `V` 键一键切入 360° 沉浸视角。底部悬浮控制栏支持方向微调、独立设置水平与垂直视场角、视角复位及返回平面视图，同时保留左下角等距柱状定位图与原图坐标/RGB 读数。

![Lumen 360° 全景预览：16K 等距柱状 JPEG 分块渲染、独立横纵视场角控制与定位缩略图](docs/images/lumen-panorama.jpg)

### 双图同步对比

暗色对比工作台支持并排对比、拉帘对比与按住预览三种模式，一键切换同步缩放与平移；通过右上角「信息层」按需叠加文件名、分辨率、EXIF 拍摄参数、亮度直方图、导航缩略图与同步像素读数。

![Lumen 双图同步对比：暗色对比顶栏、EXIF 参数、亮度直方图与同步 RGB 像素读数](docs/images/lumen-compare.jpg)

### 跨文件夹分屏选图与多图对比

同时打开 2～4 个浏览窗格（`P1`～`P4`），跨目录选图时保留各窗格选择；底部悬浮对比暂存栏直观展示已选队列顺序，支持 `A↔B` 快速互换、跨窗格同名自动匹配，按 `C` 即可直接进入多图同步对比。

![Lumen 跨文件夹分屏选图：两个浏览窗格共选中三张图片与底部悬浮对比暂存栏](docs/images/lumen-folders.jpg)

![Lumen 跨文件夹三图同步对比：来自两个目录的三张图片并排同步缩放与像素读数](docs/images/lumen-cross-compare.jpg)

## 支持格式

| 类别 | 支持格式 / 说明 |
| --- | --- |
| 常见图像 | JPEG（`.jpg`、`.jpeg`）、PNG（`.png`）、BMP（`.bmp`、`.dib`）、GIF（`.gif`） |
| 多帧序列 | GIF、APNG（`.apng`）、MPO（`.mpo`）及多帧无头 RAW / YUV；支持全屏逐帧浏览与逐帧保存 |
| 相机 RAW | DNG、Canon CR2 / CR3（含 C-RAW）/ CRW、Nikon NEF / NRW、Sony ARW / SR2 / SRF、Fujifilm RAF、Panasonic RW2、Olympus ORF、Pentax PEF、Samsung SRW、Sigma X3F、Leica RWL（基于 LibRaw） |
| HDR / 新一代格式 | JPEG XL（`.jxl`，动图显示首帧）、OpenEXR（`.exr`，读取首个可读平面 RGB 或亮度图像，线性色彩自动转换至当前显示色彩空间，直方图基于原始浮点像素计算）。两者均为只读 |
| Rockchip RKRAW | 支持分块式 RK-RAW V2（`.rkraw`），自动读取 Bayer 布局，可调整显影参数，支持线性帧及 HDR 各曝光帧浏览、旋转与缩放 |
| 无头 RAW / YUV | Bayer RAW10 / RAW12 / RAW16，YUV NV12 / NV21 / I420 / P010；支持按文件名、文件大小和已保存预设自动匹配解码参数，并支持随时手动调整 |
| 360° 全景 | 带 GPano 标记的等距柱状 JPEG，支持最高 32K 宽单扫描图像分块浏览 |

> **说明**：macOS 和 Windows 已移除 HEIF / HEIC 与 AVIF（`.heif`、`.heic`、`.avif`）支持；官方安装包支持 TIFF（.tif / .tiff），并关闭 WebP 与 DICOM 解码器以精简体积。

## 下载与运行

前往 **[Lumen 官网](https://lumen-image-viewer.pages.dev/#download)** 从腾讯云 COS 下载安装包。历史版本和备用安装包见 [GitHub Releases](https://github.com/L1xiaolong/Lumen/releases)。

| 平台 | 安装包 | 安装方式 |
| --- | --- | --- |
| macOS · Apple Silicon（arm64） | `Lumen-…-macos-arm64.dmg` | 打开 DMG，将 `Lumen.app` 拖入 Applications |
| Windows · x64 | `Lumen-…-windows-x64-setup.exe` | 运行安装器，按向导完成安装 |

发布包已包含全部运行依赖，无需额外安装 Qt 或编译工具（GitHub 自动生成的 `Source code` 压缩包仅用于源码构建）。应用支持自动或手动检查更新：配置 Sparkle 签名的 macOS 版本可直接应用内更新（未签名更新源时会在应用内下载校验 DMG 后提示打开安装），Windows 安装版支持确认后静默安装更新。

打开应用后选择图片文件夹，选中 2～4 张图片按 `C` 即可进入对比。也支持从命令行直接打开指定目录：

```sh
# macOS
open -a Lumen --args /path/to/images
```

```powershell
# Windows：在安装目录执行，或将其加入 PATH
.\Lumen.exe "D:\Photos"
```

## 环境依赖

以下依赖仅用于**源码构建**。仓库提供 macOS arm64 与 Windows x64 的 CMake 预设及 CI 发布流程，发布前会自动执行两平台构建与 QML 静态检查。

| 依赖 | 要求 / 用途 |
| --- | --- |
| 编译工具 | CMake 3.25+、C++20 编译器；macOS 使用 Xcode Command Line Tools，Windows 推荐 MSYS2/UCRT64 |
| Qt | 6.9+；`Core`、`Gui`、`Network`、`Quick`、`QuickControls2`、`QuickLayouts`、`QuickTemplates2`、`Svg`、`ShaderTools`、`LinguistTools`，及**同版本 `Qt6::GuiPrivate` 私有开发头文件** |
| LibRaw / Exiv2 | LibRaw 0.21+、Exiv2 0.28+；用于相机 RAW 解码与 EXIF/XMP 元数据读写 |
| libjpeg-turbo | 3.1.2+；用于全景缩采样、局部解码与瓦片解码 |
| libpng | 逐行解码超大 PNG，按可见区域读取原始像素 |
| libdeflate / zstd | 可选，流式解压超大 8 位非交错调色板 PNG，在内存中无损压缩存储图块，磁盘只保存概览 |
| libjxl / OpenEXR | 用于 JPEG XL 与 OpenEXR 解码（OpenEXR 需 3.3+） |
| giflib | 用于 GIF 相关解码依赖 |
| LittleCMS | 可选，2.x；提供内嵌 ICC 色彩管理，未找到时自动禁用 |
| 打包工具 | Python 3.9+；macOS 需要 `macdeployqt` 及系统签名/DMG 工具，Windows 需要 `windeployqt` 与 NSIS |

## 构建方法

先克隆仓库，以下命令均在仓库根目录执行：

```sh
git clone https://github.com/L1xiaolong/Lumen.git
cd Lumen
```

### macOS · Apple Silicon

安装 Homebrew 与 Xcode Command Line Tools 后：

```sh
brew install cmake qt libraw exiv2 jpeg-turbo libpng libdeflate zstd libtiff jpeg-xl openexr little-cms2 pkgconf giflib
./build_macos.sh release

# 生成包含运行依赖的 DMG 与便携 ZIP，输出到 dist/
./build_macos.sh package
```

编译产物位于 `build/macos-preset-release/src/qml/Lumen.app`。自定义 Qt 路径、代码签名与打包参数见 `./build_macos.sh --help`。

**直接使用 CMake / Crashpad 配置**：

```sh
cmake --preset macos-release \
  -DCMAKE_PREFIX_PATH="$(brew --prefix)" \
  -DMVPVIEW_ENABLE_CRASHPAD=OFF
cmake --build --preset macos-release --parallel
```

`build_macos.sh` 默认关闭 Crashpad；直接使用 CMake 时默认启用，首次配置需要网络、Git 与 Xcode 工具链以编译固定版本的 Crashpad。关闭 Crashpad 后崩溃捕获不可用，但日志记录与诊断包导出仍可正常使用。

**macOS 应用内更新（Sparkle）配置**：

启用 Sparkle 应用内更新时，使用 Sparkle 的 `generate_keys` 生成专用密钥对，并在仓库 Actions 中将公钥设为变量 `MVPVIEW_SPARKLE_PUBLIC_KEY`，将 `generate_keys -x` 导出的私钥设为密钥 `MVPVIEW_SPARKLE_PRIVATE_KEY`。发布流程会自动嵌入 Sparkle 并签名 DMG 及对应版本的 `lumen-appcast.xml`。已安装版本与后续发布包需保持同一套更新密钥。

[腾讯云发布配置](docs/release-mirror.md)

### Windows · MSYS2 / UCRT64

在 **MSYS2 UCRT64 终端**中安装依赖：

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

随后在 PowerShell 中调用 `build_windows.cmd`（仅对本次构建进程设置执行策略）：

```powershell
$env:MSYS2_UCRT64 = "C:/msys64/ucrt64"
.\build_windows.cmd -Toolchain msys2 -Mode release

# 生成 NSIS 安装器与便携 ZIP，输出到 dist/
.\build_windows.cmd -Toolchain msys2 -Mode package
```

**直接使用 CMake / MSVC 构建**：

在 UCRT64 终端中可直接编译：

```sh
export MSYS2_UCRT64="C:/msys64/ucrt64"
cmake --preset windows-msys2-release
cmake --build --preset windows-msys2-release --parallel
```

构建脚本同样支持 `-Toolchain msvc`（Visual Studio 2022 x64）。需准备与编译器匹配的 Qt SDK 并配置 vcpkg 工具链；图像库依赖见 [vcpkg.json](vcpkg.json)，ICC 色彩管理对应 `color-management` feature。更多参数见 `.\build_windows.cmd -Help`。

## 分发与许可证

**原创代码采用 MIT 许可证；包含第三方依赖的完整安装包须同时遵守所链接组件的许可证。**

- **项目代码与原创资源**：采用 [MIT 许可证](LICENSE)，允许使用、修改和再分发，须保留版权及许可声明。界面 SVG 图标均为本项目原创绘制。
- **第三方组件**：Qt、LibRaw、Exiv2、libjpeg-turbo、libjxl、OpenEXR、LittleCMS、miniz、Sparkle 及可选 Crashpad 等均保留各自许可证，详见 [第三方声明](THIRD_PARTY_NOTICES.md)。其中 [Exiv2 采用 GPL-2.0-or-later](https://exiv2.org/download.html)，分发链接该库的完整应用时需满足相应 GPL 许可与源码交付要求，不能仅依据本仓库的 MIT 声明判断完整安装包的分发条件。
