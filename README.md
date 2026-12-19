<p align="center">
  <img src="assets/brand/app_icon.png" width="84" alt="Lumen 图标">
</p>

<h1 align="center">Lumen</h1>

<p align="center"><strong>轻快看图，细看像素，同步比较</strong></p>
<p align="center">面向摄影选片、影像调试与像素级核验的跨平台桌面看图工具，基于 Qt 6 与 C++20 构建。</p>

<p align="center">
  <a href="https://lumen-image-viewer.pages.dev/#download"><img src="https://img.shields.io/badge/macOS-Apple%20Silicon-000000?logo=apple&amp;logoColor=white" alt="macOS Apple Silicon (arm64)"></a>
  <a href="https://lumen-image-viewer.pages.dev/#download"><img src="https://img.shields.io/badge/Windows-x64-0078D4" alt="Windows x64"></a>
  <a href="#源码构建"><img src="https://img.shields.io/badge/Qt-6.9%2B-41CD52?logo=qt&amp;logoColor=white" alt="Qt 6.9+"></a>
  <a href="CMakeLists.txt"><img src="https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus&amp;logoColor=white" alt="C++20"></a>
  <a href="LICENSE"><img src="https://img.shields.io/badge/Source-MIT-6366F1" alt="源码许可证：MIT"></a>
  <a href="THIRD_PARTY_NOTICES.md"><img src="https://img.shields.io/badge/Binaries-GPL--2.0%2B%20(Exiv2)-4B5563" alt="完整安装包（含 Exiv2）：GPL-2.0-or-later"></a>
  <a href="https://github.com/L1xiaolong/Lumen/actions/workflows/release.yml"><img src="https://github.com/L1xiaolong/Lumen/actions/workflows/release.yml/badge.svg?label=CI%20%26%20Release" alt="CI &amp; Release status"></a>
</p>

<p align="center">简体中文 · <a href="README_EN.md">English</a></p>

<p align="center">
  <a href="https://lumen-image-viewer.pages.dev/#download"><strong>下载安装</strong></a> ·
  <a href="#为什么选择-lumen">核心特性</a> ·
  <a href="#界面一览">界面一览</a> ·
  <a href="#支持格式">支持格式</a> ·
  <a href="#常用快捷键">快捷键</a> ·
  <a href="#源码构建">源码构建</a> ·
  <a href="#分发与许可证">许可证</a>
</p>

<p align="center">
  <a href="docs/images/lumen-demo.mp4">
    <img src="docs/images/lumen-demo.gif" width="100%" alt="Lumen 功能演示：主界面、极速看图、多文件同步对比与跨文件夹浏览对比">
  </a>
</p>
<p align="center">
  <sub>功能演示（14 秒循环）：<code>01 主界面</code> · <code>02 极速看图</code> · <code>03 多文件对比</code> · <code>04 跨文件夹对比</code> — <a href="docs/images/lumen-demo.mp4">查看高清 MP4（1280×738）</a></sub>
</p>

---

## 为什么选择 Lumen

<table>
  <tr>
    <td width="50%" valign="top">
      <strong>极速浏览与大图流式解码</strong><br>
      支持网格、列表与画廊三种视图，内置缩略图缓存、实时搜索、格式筛选与网格框选。超大 PNG / TIFF 采用流式预览、按需异步视口解码与异步像素采样，放大与悬停取色不阻塞界面与渲染线程。
    </td>
    <td width="50%" valign="top">
      <strong>多文件相对同步对比</strong><br>
      同时对比 2～4 张图片，支持并排、拉帘分割与按住 <code>B</code> 快速 A/B 预览。相对同步按相同屏幕位移跟随，不同分辨率也能对齐位置；统一 HUD 按需叠加 EXIF、亮度直方图、缩略图与 RGB / RAW / YUV 像素读数。
    </td>
  </tr>
  <tr>
    <td width="50%" valign="top">
      <strong>跨文件夹分屏工作区</strong><br>
      可展开项目侧栏支持置顶、拖拽与撤销移除。最多打开 4 个浏览窗格（空窗格可粘贴路径或一次拖入 1～4 个文件夹），底部对比暂存栏保留各窗格选择，支持同名自动匹配与 <code>A↔B</code> 互换，按 <code>C</code> 立即对比。
    </td>
    <td width="50%" valign="top">
      <strong>专业 RAW / YUV 与色彩管理</strong><br>
      原生查看相机 RAW（CR2 / CR3 / DNG / NEF / ARW 等）、TIFF、Rockchip RKRAW、只读 JPEG XL / OpenEXR 及无头 Bayer RAW10/12/16 与 YUV。支持 LittleCMS 内嵌 ICC 转换、自动 / sRGB / Display P3 切换与高色深保留。
    </td>
  </tr>
  <tr>
    <td width="50%" valign="top">
      <strong>统一检查器与 360° 全景</strong><br>
      右侧检查器集成属性概览、线性/对数直方图、ROI 统计（支持导出 <code>.txt</code>）及 RAW / YUV / RKRAW 参数调节（含未去马赛克时的 CFA 色彩渲染开关）。带 GPano 标记的全景图支持最高 32K 宽单扫描 JPEG 分块流畅预览。
    </td>
    <td width="50%" valign="top">
      <strong>文件管理与 20 步撤销重做</strong><br>
      支持应用内新建/重命名/移动/复制/删除文件夹、拖拽跨窗格或拖出至系统文件管理器、<code>F5</code>/<code>F6</code> 双窗格直传、批量重命名实时预览、同名冲突处理、后台批量导出与目录自动刷新，并内置最多 20 步撤销/重做（同步处理 sidecar 与备份）。
    </td>
  </tr>
</table>

---

## 界面一览

<table>
  <tr>
    <td width="50%" valign="top">
      <img src="docs/images/lumen-grid.jpg" alt="Lumen 网格主界面">
      <p><strong>网格视图 · 项目侧栏</strong><br>侧栏展开子目录与一键新建文件夹，清晰展示 <code>YUV</code>、<code>RAW</code>、<code>CR2</code>、<code>CR3</code>、<code>DNG</code>、<code>360</code> 格式徽章与状态栏色彩空间。</p>
    </td>
    <td width="50%" valign="top">
      <img src="docs/images/lumen-gallery.jpg" alt="Lumen 画廊视图">
      <p><strong>画廊视图 · 快速切图</strong><br>大图画布配合多格式底部胶片条与悬浮缩放条，顶部实时显示分辨率、位深、格式、十进制大小与悬停像素值。</p>
    </td>
  </tr>
</table>

<p>
  <img src="docs/images/lumen-compare.jpg" alt="Lumen 双图同步对比">
</p>
<p><strong>双图同步对比 · 暗色工作台</strong> — 支持并排、拉帘与按住预览三种模式及相对同步缩放/平移；右上角「信息层」按需叠加文件信息、EXIF、亮度直方图、视口缩略图与同步 RGB 像素读数。</p>

<table>
  <tr>
    <td width="50%" valign="top">
      <img src="docs/images/lumen-folders.jpg" alt="Lumen 跨文件夹分屏选图">
      <p><strong>跨文件夹分屏选图</strong><br>同时浏览 2～4 个目录（<code>P1</code>～<code>P4</code>），底部暂存栏聚合已选队列，支持跨窗格同名匹配与 <code>A↔B</code> 顺序互换。</p>
    </td>
    <td width="50%" valign="top">
      <img src="docs/images/lumen-cross-compare.jpg" alt="Lumen 三图同步对比">
      <p><strong>多图同步对比</strong><br>按 <code>C</code> 直接进入 2～4 图同步对比视图，并排联动缩放，同步核验曝光、直方图与像素细节。</p>
    </td>
  </tr>
</table>

<p>
  <img src="docs/images/lumen-raw-inspector.jpg" alt="Lumen 深色主题与 RAW/YUV 检查器">
</p>
<p><strong>深色主题与统一检查器</strong> — 支持亮暗主题即时切换。按 <code>⌘I</code> / <code>Alt+Enter</code> 打开右侧检查器，在「属性」与「RAW / YUV」间切换，管理预设并实时调整 8000×6000 16-bit 无头 RAW 的帧布局、存储布局与 Bayer 显影参数。</p>

<table>
  <tr>
    <td width="50%" valign="top">
      <img src="docs/images/lumen-fullscreen.jpg" alt="Lumen 全屏看图">
      <p><strong>全屏看图</strong><br>默认仅保留轻量文件信息浮层；悬停或右键「显示」菜单可切换工具栏、缩略图与像素读数，退出后自动回选最后查看的图片。</p>
    </td>
    <td width="50%" valign="top">
      <img src="docs/images/lumen-panorama.jpg" alt="Lumen 360° 全景预览">
      <p><strong>360° 全景预览</strong><br>识别 GPano 元数据后按 <code>V</code> 进入全景视角，支持最高 32K 宽单扫描 JPEG 分块渲染与独立横纵视场角（FOV）调节。</p>
    </td>
  </tr>
</table>

---

## 支持格式

| 类别 | 格式与特性 |
| --- | --- |
| **常见图像** | JPEG（`.jpg`、`.jpeg`）、PNG（`.png`）、TIFF（`.tif`、`.tiff`）、BMP（`.bmp`、`.dib`）、GIF（`.gif`）；超大 PNG / TIFF 支持流式预览与异步视口解码/采样 |
| **多帧序列** | GIF、APNG（`.apng`）、多页 TIFF、MPO（`.mpo`）及多帧无头 RAW / YUV；支持全屏逐帧浏览与逐帧保存 |
| **相机 RAW** | DNG、Canon CR2 / CR3（含 C-RAW）/ CRW、Nikon NEF / NRW、Sony ARW / SR2 / SRF、Fujifilm RAF、Panasonic RW2、Olympus ORF、Pentax PEF、Samsung SRW、Sigma X3F、Leica RWL（LibRaw） |
| **HDR / 新一代** | JPEG XL（`.jxl`，动图取首帧）、OpenEXR（`.exr`，首个可读平面 RGB / 亮度图，线性色彩自动转换，直方图基于原始浮点计算），均为只读 |
| **Rockchip RKRAW** | 分块式 RK-RAW V2（`.rkraw`）；自动读取文件头 Bayer 布局与尺寸，支持线性帧及 HDR 各曝光帧浏览、旋转与缩放，并可单图调节黑/白电平、去马赛克、色彩渲染、白平衡与 CCM（支持重置） |
| **无头 RAW / YUV** | Bayer RAW10 / RAW12 / RAW16，YUV NV12 / NV21 / I420 / P010；按文件名、大小与预设自动匹配参数，支持交互编辑与 CFA 色彩渲染切换 |
| **360° 全景** | 带 GPano 标记的等距柱状 JPEG；最高 32K 宽单扫描图像分块流式浏览 |

> [!NOTE]
> macOS 与 Windows 已移除 HEIF / HEIC 与 AVIF 支持；官方安装包已包含 TIFF（`.tif` / `.tiff`），并关闭 WebP 与 DICOM 解码器以精简体积。Windows 完整支持含中文等非 ASCII 字符路径的 EXIF / XMP 元数据读写。

---

## 下载与快速上手

前往 **[Lumen 官网](https://lumen-image-viewer.pages.dev/#download)**（腾讯云 COS）下载最新安装包；历史版本与备用包见 [GitHub Releases](https://github.com/L1xiaolong/Lumen/releases)。安装包已内置全部运行依赖，无需额外安装 Qt。

| 平台 | 安装包 | 安装方式 |
| --- | --- | --- |
| **macOS · Apple Silicon（arm64）** | `Lumen-…-macos-arm64.dmg` | 打开 DMG，将 `Lumen.app` 拖入 Applications |
| **Windows · x64** | `Lumen-…-windows-x64-setup.exe` | 运行安装器，按向导安装（可选创建桌面快捷方式） |

应用支持自动或手动从腾讯云 COS 检查更新：带 Sparkle 签名的 macOS 版本可直接应用内更新（未签名源会下载校验 DMG 后提示打开），Windows 安装版支持确认后静默升级。

打开软件后选择图片目录，选中 2～4 张按 `C` 即可开始对比；也可从命令行直接启动目录：

```sh
# macOS
open -a Lumen --args /path/to/images

# Windows（PowerShell）
.\Lumen.exe "D:\Photos"
```

---

## 常用快捷键

核心快捷键可在「设置 → 快捷键」中自定义并单独重置。

| 操作 | macOS | Windows | 操作 | macOS | Windows |
| --- | --- | --- | --- | --- | --- |
| 打开文件夹 | `⌘O` | `Ctrl+O` | 对比已选（2～4 张） | `C` | `C` |
| 搜索当前目录 | `⌘F` | `Ctrl+F` | 双窗格复制 / 移动 | `F5` / `F6` | `F5` / `F6` |
| 跳转路径 | `⌘⇧G` | `Alt+D` / `Ctrl+L` | 创建副本 | `⌘D` | `Ctrl+D` |
| 新建文件夹 | `⌘⇧N` | `Ctrl+Shift+N` | 重命名 | `Return` | `F2` |
| 显示/隐藏侧栏 | `⌘⌥S` | `Ctrl+B` | 移入废纸篓/回收站 | `⌘⌫` | `Delete` |
| 检查器 / 属性 | `⌘I` | `Alt+Enter` | 撤销 / 重做 | `⌘Z` / `⌘⇧Z` | `Ctrl+Z` / `Ctrl+Y` |
| 适应窗口 / 1:1 | `F` / `1` | `F` / `1` | 按住预览 B 图 | 按住 `B` | 按住 `B` |
| 切换 360° 全景 | `V` | `V` | 打开设置 | `⌘,` | `Ctrl+,` |

---

## 源码构建

仅在从源码编译时需要以下环境。仓库提供 macOS arm64 与 Windows x64 的 CMake 预设及 CI 发布流程（发布前自动运行两平台构建与 QML 静态检查）。

```sh
git clone https://github.com/L1xiaolong/Lumen.git
cd Lumen
```

<details>
<summary><strong>查看环境依赖表</strong>（Qt 6.9+、C++20、CMake 3.25+ 及图像解码库）</summary>

<br>

| 依赖 | 要求 / 用途 |
| --- | --- |
| 编译工具 | CMake 3.25+、C++20 编译器（macOS：Xcode Command Line Tools；Windows：推荐 MSYS2/UCRT64） |
| Qt | 6.9+；`Core`、`Gui`、`Network`、`Quick`、`QuickControls2`、`QuickLayouts`、`QuickTemplates2`、`Svg`、`ShaderTools`、`LinguistTools`，及**同版本 `Qt6::GuiPrivate` 私有开发头文件** |
| LibRaw / Exiv2 | LibRaw 0.21+、Exiv2 0.28+；相机 RAW 解码与 EXIF/XMP 元数据读写 |
| libjpeg-turbo | 3.1.2+；JPEG 缩采样、局部解码与全景瓦片解码 |
| libpng / libtiff | libpng 1.6+ 与 libtiff；常规及多页 TIFF 解码，超大 PNG / TIFF 流式视口读取 |
| libdeflate / zstd | 可选；流式解压超大 8 位非交错调色板 PNG，内存无损压缩存储图块、磁盘仅缓存概览 |
| libjxl / OpenEXR | JPEG XL 与 OpenEXR 解码（OpenEXR 3.3+） |
| giflib | GIF 解码与写入支持 |
| LittleCMS | 可选，2.x；内嵌 ICC 色彩管理，未找到时自动禁用 |
| 打包工具 | Python 3.9+；macOS 需 `macdeployqt` 及系统签名/DMG 工具，Windows 需 `windeployqt` 与 NSIS |

</details>

<details>
<summary><strong>macOS · Apple Silicon 构建与打包</strong></summary>

<br>

安装 Homebrew 与 Xcode Command Line Tools 后执行：

```sh
brew install cmake qt libraw exiv2 jpeg-turbo libpng libdeflate zstd libtiff jpeg-xl openexr little-cms2 pkgconf giflib
./build_macos.sh release

# 生成包含运行依赖的 DMG 与便携 ZIP，输出到 dist/
./build_macos.sh package
```

编译产物位于 `build/macos-preset-release/src/qml/Lumen.app`，更多参数见 `./build_macos.sh --help`。

**直接使用 CMake**：

```sh
cmake --preset macos-release \
  -DCMAKE_PREFIX_PATH="$(brew --prefix)" \
  -DMVPVIEW_ENABLE_CRASHPAD=OFF
cmake --build --preset macos-release --parallel
```

`build_macos.sh` 默认关闭 Crashpad；直接调用 CMake 时默认启用（首次配置需网络、Git 与 Xcode 工具链编译固定版本 Crashpad）。关闭后崩溃捕获不可用，但日志记录与诊断包导出正常。

**Sparkle 应用内更新**：使用 Sparkle 的 `generate_keys` 生成密钥对，在仓库 Actions 中设置变量 `MVPVIEW_SPARKLE_PUBLIC_KEY`（公钥）与密钥 `MVPVIEW_SPARKLE_PRIVATE_KEY`（`generate_keys -x` 导出的私钥）。发布流程会自动嵌入 Sparkle 并签名 DMG 及对应版本的 `lumen-appcast.xml`。

</details>

<details>
<summary><strong>Windows · MSYS2 / UCRT64 与 MSVC 构建</strong></summary>

<br>

在 **MSYS2 UCRT64 终端**安装依赖：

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

在 PowerShell 中调用 `build_windows.cmd`：

```powershell
$env:MSYS2_UCRT64 = "C:/msys64/ucrt64"
.\build_windows.cmd -Toolchain msys2 -Mode release

# 生成 NSIS 安装器与便携 ZIP，输出到 dist/
.\build_windows.cmd -Toolchain msys2 -Mode package
```

也可在 UCRT64 终端直接使用 CMake：

```sh
export MSYS2_UCRT64="C:/msys64/ucrt64"
cmake --preset windows-msys2-release
cmake --build --preset windows-msys2-release --parallel
```

构建脚本同时支持 `-Toolchain msvc`（Visual Studio 2022 x64），需准备匹配的 Qt SDK 与 vcpkg 工具链；图像库依赖见 [vcpkg.json](vcpkg.json)（`color-management` 启用 ICC 支持），更多选项见 `.\build_windows.cmd -Help`。

</details>

---

## 隐私与联网说明

- **本地优先，无遥测**：Lumen 不集成任何统计、埋点或广告 SDK。图像浏览、解码、直方图与诊断日志均在本地完成；macOS Crashpad 仅在本地记录崩溃信息，不启用网络上传。
- **自动检查更新**：应用默认在启动后向配置的更新源发起 HTTPS 请求以检查新版本（请求会按常规 HTTP 协议携带访问 IP 与 `User-Agent: Lumen/<version>`）。如需完全离线使用，可在「设置 → 通用 → 自动检查更新」中关闭。
- **诊断导出**：导出诊断 ZIP 时默认不包含崩溃转储（`.dmp`），并会在界面提示转储文件可能包含本地路径与内存片段。

---

## 分发与许可证

**自研源码与原创资源采用 MIT 许可证；绑定 Exiv2（GPL-2.0-or-later）的官方完整安装包须按 GPL-2.0-or-later 兼容条款分发。**

- **项目源码与原创资源**：采用 [MIT 许可证](LICENSE)。界面 20×20 SVG 图标均为本项目原创绘制。
- **预编译安装包与第三方组件**：Qt、LibRaw、Exiv2、libjpeg-turbo、libpng、libtiff、giflib、libjxl、OpenEXR、LittleCMS、miniz、libdeflate（含 `third_party/deflate_stream`）、Sparkle 及可选 zstd、Crashpad 等保留各自许可证，详见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。其中 [Exiv2 采用 GPL-2.0-or-later](https://exiv2.org/download.html)，分发链接该库的完整应用时需满足相应 GPL 许可与源码交付要求。
