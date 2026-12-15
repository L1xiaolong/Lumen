# Lumen 全功能回归检查清单（Functional CheckList）

> 基于当前代码库全面梳理，用于**修改代码后快速回归**或**发版前全量验收**。  
> **用法建议**：日常小改动先跑 **0. 自动化测试** + **1. 两分钟冒烟测试**，再按本次改动涉及的模块勾选对应分区；发版前全量过一遍。

---

## 0. 自动化测试基线（改完代码先跑）

仓库 [tests/CMakeLists.txt](file:///Users/li/code/Lumen/tests/CMakeLists.txt) 已内置以下自动化测试，构建后可直接用 `ctest --output-on-failure` 运行：

- [ ] `panorama_source`（360° 全景源与瓦片解析；发版前可加跑 `panorama_source_32k`）
- [ ] `exr_histogram`（OpenEXR 浮点直方图计算）
- [ ] `jpeg_gain_map_metadata`（JPEG Gain Map 元数据解析）
- [ ] `directory_snapshot`（目录快照缓存读写与对账）
- [ ] `properties_export` & `properties_export_flow`（属性 `.txt` 导出格式与端到端流程）
- [ ] `panorama_render`（开启 `-DMVPVIEW_ENABLE_GRAPHICS_TESTS=ON` 时验证 GPU 渲染）
- [ ] UI 集成测试（开启 `MVPVIEW_ENABLE_UI_TESTS` 时验证 `LUMEN_FULLSCREEN_TEST_DIRECTORY` / `LUMEN_WORKSPACE_TEST_DIRECTORY`）

---

## 1. 快速冒烟测试（Smoke Test · ~2 分钟）

每次改动后必测的核心主链路：

- [ ] **启动恢复**：正常启动无崩溃，窗口状态（普通/最大化）、上次目录与滚动位置恢复正确。
- [ ] **三视图浏览**：在网格 / 列表 / 画廊三种视图间切换流畅，缩略图与格式徽章正常显示。
- [ ] **搜索与筛选**：`⌘F` / `Ctrl+F` 搜索过滤生效，格式筛选切换与清空正常。
- [ ] **全屏看图**：双击进入全屏，左右切图、滚轮缩放、拖拽平移、`F` 适应、`1` 1:1 正常，双击或 `Esc` 退出并定位到最后浏览的图片。
- [ ] **多图对比**：选 2 张图按 `C` 进入对比，同步缩放/平移、拉帘模式、按住 `B` 预览、HUD 开关均正常，`Esc` 正常返回。
- [ ] **专业格式**：打开 `test_images/` 中至少一张相机 RAW（`.CR3`/`.DNG`）、`.exr`/`.jxl`、无头 `.raw`/`.yuv` 与全景 JPEG，均能正确解码且无崩溃。
- [ ] **编辑与撤销**：执行一次重命名或旋转，按 `⌘Z` / `Ctrl+Z` 撤销、再按 `⇧⌘Z` / `Ctrl+Y` 重做，磁盘文件与界面同步刷新。
- [ ] **设置即时生效**：切换亮/暗主题与中/英文界面，所有区域（含 C++ 状态栏与属性字段）立即刷新。

---

## 2. 启动、命令行与窗口生命周期

对应代码：[main.cpp](file:///Users/li/code/Lumen/src/qml/main.cpp)、[Main.qml](file:///Users/li/code/Lumen/src/qml/Main.qml)、[window_chrome_controller.h](file:///Users/li/code/Lumen/src/qml/window_chrome_controller.h)

- [ ] **无参启动**：开启「恢复上次目录」时进入上次目录并恢复滚动偏移；关闭时进入用户主目录。
- [ ] **命令行参数**：
  - [ ] 传入目录路径可直接打开指定目录。
  - [ ] `--display-mode grid|list|gallery`、`--file-managers 1..4`、`--select <file>` 生效。
  - [ ] `--qml-fullscreen <file>`、`--qml-compare <f1> <f2>` 直接进入对应模式。
  - [ ] `--show-settings` / `--show-appearance-settings` / `--show-shortcuts-settings` / `--show-diagnostics-settings` 直接打开对应设置页。
- [ ] **窗口标题栏与外观**：统一标题栏空白区可拖动窗口、双击缩放；窗口三键（最小化/最大化/关闭）与最小尺寸（980×640）正常。
- [ ] **关闭拦截逻辑**：在**全屏**或**对比**页面点击窗口关闭按钮时，仅退出当前模式回到浏览页，不直接退出进程；在浏览页关闭时进程干净退出（无残余后台窗口阻塞退出）。
- [ ] **异常目录处理**：
  - [ ] 最近目录已被删除时弹出「目录不存在」提示并支持从最近列表移除。
  - [ ] macOS 访问受保护目录被拒时弹出权限引导弹窗，点击「选择文件夹」可重新授权。
  - [ ] 大目录通过快照快速首屏呈现后，后台对账扫描合并新增/删除文件，不出现重复项。

---

## 3. 侧栏项目树与路径导航

对应代码：[FolderNavigator.qml](file:///Users/li/code/Lumen/src/qml/Mvp/FolderNavigator.qml)、[PaneHeader.qml](file:///Users/li/code/Lumen/src/qml/Mvp/PaneHeader.qml)

- [ ] **侧栏显隐与调宽**：点击按钮或按 `⌥⌘S`（macOS）/ `Ctrl+B`（Win）折叠/展开侧栏；拖拽分割条调节宽度，双击分割条恢复默认宽度。
- [ ] **快捷操作区**：顶部品牌菜单（关于 / 快捷键 / 检查更新 / 设置 / 日志诊断 / GitHub）、打开文件夹、添加分屏（显示当前分屏数徽章）、新建文件夹按钮均正常。
- [ ] **项目树管理**：
  - [ ] 点击「项目」标题可折叠/展开整个列表。
  - [ ] 悬停可展开节点显示旋转箭头，点击箭头或按 `←`/`→`/`Space` 展开/收起子目录。
  - [ ] 左键打开目录；`⌥+点击`（macOS）/ `Alt+点击`（Win）在新分屏打开。
  - [ ] 节点 `...` 或右键菜单：新建子文件夹、重命名、粘贴到文件夹、移动到此处、复制文件夹路径、移入废纸篓、在分屏打开、置顶/取消置顶（置顶项排顶部并显示圆点）、刷新子目录、在 Finder/资源管理器中显示、移出项目。
  - [ ] 移出项目后底部出现「撤销」提示条，点击撤销可恢复项目与原位置。
  - [ ] 从系统拖入外部文件夹到侧栏可自动添加为项目；拖文件悬停在折叠目录上 ~650ms 自动展开。
- [ ] **面包屑与地址栏**：
  - [ ] 位于已打开项目内时显示相对项目根的精简路径，悬停显示完整路径。
  - [ ] 点击父级路径段直接跳转；点击段后 `›` 弹出同级子目录列表并可快速切换。
  - [ ] 点击末段/空白处或按 `⇧⌘G`（macOS）/ `Ctrl+L` / `Alt+D`（Win）进入路径输入模式，回车跳转、无效路径显示红色报错提示、`Esc` 或点击外部取消编辑。
  - [ ] 编辑模式下下拉按钮展示最近访问路径列表，支持跳转与「清空最近文件夹」。
  - [ ] 前进 / 后退 / 上一级按钮、对应快捷键及鼠标侧键（Back / Forward）工作正常。

---

## 4. 浏览视图（网格 / 列表 / 画廊）、筛选与排序

对应代码：[BrowsePage.qml](file:///Users/li/code/Lumen/src/qml/Pages/BrowsePage.qml)、[BrowserPane.qml](file:///Users/li/code/Lumen/src/qml/Mvp/BrowserPane.qml)、[SortMenu.qml](file:///Users/li/code/Lumen/src/qml/Mvp/SortMenu.qml)

### 4.1 网格视图（Grid）
- [ ] 顶部子文件夹条正常显示：左键进入、`⌥/Alt+点击` 分屏打开、`⌘/Ctrl+点击` 多选、右键弹出文件夹菜单、支持拖放文件进子文件夹、滚轮横向滚动。
- [ ] `Ctrl/Cmd + 滚轮` 或触控板双指捏合平滑调节缩略图宽度（144px–320px），右下角显示当前尺寸提示，且保持鼠标处内容不大幅跳动。
- [ ] 空白处左键拖拽框选（Marquee）多选，拖到上下边缘自动滚动；按住 `Shift` / `Ctrl` / `Cmd` 为增量框选；单击空白处清空选择。
- [ ] 键盘 `←`/`→`/`↑`/`↓`/`Home`/`End` 移动焦点，`Shift+方向键` 连选，`Space` 切换当前项选中状态。
- [ ] 悬停缩略图延迟显示 `FileToolTip`（文件名/技术参数）；格式徽章与全景 `360` 徽章正确显示。

### 4.2 列表视图（List / Details）
- [ ] 展示名称、分辨率、格式、大小、修改时间 5 列（窄窗格自动响应式隐藏次要列）。
- [ ] 点击列头按对应字段排序并显示升降序箭头，再次点击反转方向。
- [ ] 拖拽列分隔手柄调整列宽并持久化；双击分隔手柄恢复默认宽度；列总宽超出窗格时底部出现横向滚动条且表头同步水平滚动。

### 4.3 画廊视图（Gallery）
- [ ] 仅单窗格可用；顶部元信息条展示文件名、尺寸/格式信息、悬停像素读数与 `当前/总数` 计数胶囊。
- [ ] 大图舞台支持鼠标滚轮以指针为中心缩放、放大后拖拽平移、双击进入全屏；右键弹出文件菜单。
- [ ] 右下角悬浮控制条：缩小、缩放百分比、放大、1:1（`1`）、适应窗口（`F`/`0`）、全屏按钮全部生效。
- [ ] 底部胶片条：鼠标滚轮横向滚动、点击/方向键切换预览与选中同步、支持拖拽文件、支持对比序号 `#1`–`#4` 徽章。

### 4.4 搜索、格式筛选、排序与空态
- [ ] `⌘F` / `Ctrl+F`（Win 亦支持 `Ctrl+E` / `F3`）打开搜索框，输入后 120ms 防抖过滤文件和子文件夹；关闭搜索框但保留关键字时变为可点击 `×` 清除的蓝色筛选芯片；按 `Esc` 清空并交还焦点给文件列表。
- [ ] 目录存在 2 种以上图像格式时自动显示「筛选」下拉，列出各格式及数量；选中后变为可点 `×` 清除的芯片，无匹配时显示「显示全部格式」快捷按钮。
- [ ] 排序菜单支持按名称 / 修改时间 / 文件大小 / 文件类型 + 升序 / 降序，且多窗格同步。
- [ ] 空目录 / 无匹配 / 空白窗格状态文案与引导按钮（直接粘贴路径打开、快捷选择项目、最近文件夹芯片、打开文件夹按钮、拖入文件夹）正常。

---

## 5. 多窗格工作区（1–4 分屏）与对比暂存栏

对应代码：[browse_workspace_controller.h](file:///Users/li/code/Lumen/src/qml/browse_workspace_controller.h)、[CompareStagingDock.qml](file:///Users/li/code/Lumen/src/qml/Mvp/CompareStagingDock.qml)

- [ ] **1–4 分屏切换**：添加/关闭窗格在 1 窗格、2 左右分屏、3 三列分屏、4（2×2 网格）间切换正常；3–4 分屏时网格/画廊按规则受限（2 分屏禁用画廊，3–4 分屏仅列表）。
- [ ] **分割条复位**：拖拽窗格分割条正常调整比例，双击分割条恢复等宽/等高。
- [ ] **焦点与标识**：多窗格时顶部出现 `P1`–`P4` 徽章与 2px 顶部焦点色条；底部状态栏显示当前激活窗格编号与状态文本。
- [ ] **多文件夹拖入**：从系统一次拖入 2–4 个文件夹到标题栏/空白窗格，自动分屏打开。
- [ ] **双窗格直传**：正好 2 个窗格且有选中项时，`F5` 复制到另一窗格、`F6` 移动到另一窗格（右键菜单同步显示）。
- [ ] **底部悬浮对比暂存栏（CompareStagingDock）**：
  - [ ] 跨窗格选图时保留各窗格选择，暂存栏显示已选缩略图及 `#1`–`#4` 序号，悬停可点击 `×` 单项移除。
  - [ ] 选中 1 张图且另一窗格存在同名文件时，出现 `+ Match P2` 建议按钮，点击直接加入对比队列。
  - [ ] 选中 2–4 张图时支持 `A↔B` 交换前两张顺序、「清空」按钮、以及点击「对比 (N)」或按 `C` 进入对比页。
  - [ ] 选中超过 4 张图时提示「最多 4 张图片」且对比按钮禁用。

---

## 6. 图像解码与专业格式支持

对应代码：[supported_image_formats.cpp](file:///Users/li/code/Lumen/src/io/supported_image_formats.cpp)、[camera_raw_decoder.cpp](file:///Users/li/code/Lumen/src/io/camera_raw_decoder.cpp)、[jxl_exr_decoder.cpp](file:///Users/li/code/Lumen/src/io/jxl_exr_decoder.cpp)、[raw_image_decoder.cpp](file:///Users/li/code/Lumen/src/io/raw_image_decoder.cpp)

- [ ] **常见格式**：JPEG（含超大分辨率渐进/局部解码、EXIF 方向、Gain Map 元数据）、PNG（含透明通道与 16-bit）、BMP/DIB、GIF。
- [ ] **多帧序列**：GIF、APNG、MPO 及多帧无头 RAW/YUV，能正确识别总帧数并在全屏逐帧切换。
- [ ] **相机 RAW（LibRaw）**：DNG、CR2、CR3（含 C-RAW）、NEF、ARW、RAF 等缩略图与全图解码正常，色彩与方向正确。
- [ ] **只读格式（JPEG XL / OpenEXR）**：
  - [ ] `.jxl` 正常解码（动图取首帧）。
  - [ ] `.exr` 线性色彩正确转换至当前显示色彩空间，且直方图基于原始浮点像素计算（含负值/超 1.0 范围）。
  - [ ] 确认 `.jxl` / `.exr` 在右键菜单与对比页中旋转/缩放均不可编辑（提示只读）。
- [ ] **Rockchip RKRAW（`.rkraw`）**：自动解析 V2 头部与 Bayer 排列，支持线性帧及 HDR 多曝光帧浏览、显影参数会话调整、旋转与缩放。
- [ ] **无头 RAW / YUV（`.raw`/`.yuv`）**：支持 MIPI RAW10/12/16 与 NV12/NV21/I420/P010；按文件名、文件大小、sidecar（`.mvpview.json`）及已保存预设自动匹配参数；无法推断时提示并可一键打开参数配置。

---

## 7. 全屏看图与多帧浏览

对应代码：[FullScreenPage.qml](file:///Users/li/code/Lumen/src/qml/Pages/FullScreenPage.qml)、[full_screen_controller.h](file:///Users/li/code/Lumen/src/qml/full_screen_controller.h)

- [ ] **进入与退出**：
  - [ ] 普通/最大化主窗口下进入全屏，启用无边框全屏呈现窗口且主窗口正确隐藏（不卡顿）；退出后主窗口恢复原有普通/最大化状态，且选中并滚动定位到最后查看的图片。
  - [ ] 主窗口已处于系统原生全屏时进入全屏看图，同窗口平滑切换，退出后状态正确。
  - [ ] 双击画布或按 `Esc` 退出全屏；有右键菜单或弹窗打开时先关弹窗/菜单，不误退全屏。
- [ ] **浏览与缩放**：
  - [ ] `←` / `PgUp` 上一张，`→` / `PgDown` / `Space` 下一张；首尾边界表现正常。
  - [ ] 滚轮缩放、`+`/`=`/`-` 步进缩放、`F` 适应窗口、`1` 1:1 原始像素、左键拖拽平移。
  - [ ] 放大超大 JPEG 时按需局部细节解码清晰无撕裂。
- [ ] **多帧控制**：多帧图像底部出现帧导航条，`↑`/`[` 上一帧、`↓`/`]` 下一帧，帧号 `当前/总数` 实时更新，切换帧后像素读数重置；右键「保存帧…」可逐帧导出。
- [ ] **显示叠加层（右键 → 显示）**：
  - [ ] 显示/隐藏左上角文件信息（`[位置] 文件名 · 分辨率 · 大小`）。
  - [ ] 显示/隐藏左下角视口导航缩略图（放大平移时视口框实时同步）。
  - [ ] 显示/隐藏右下角实时像素坐标与 RGB / RAW / YUV 读数（移出画面自动隐藏/提示）。
  - [ ] 平滑显示开关即时生效（1:1 以上放大查看锯齿/平滑差异）。
- [ ] **全屏文件操作**：
  - [ ] `M` 移动到…、`C` 复制到…、剪切（Win）、复制/复制图像/复制路径/复制文件名。
  - [ ] 重命名（`Return`/`F2`）、移入废纸篓（`⌘⌫`/`Delete`，删除后自动切到下一张，删空后自动退出全屏）、在系统文件管理器显示、打开属性弹窗（切图时属性弹窗内容自动跟随更新）、打开 RAW/YUV 参数弹窗。
  - [ ] `⌘Z`/`Ctrl+Z` 撤销与重做生效，顶部显示反馈提示条，且同步更新浏览页。

---

## 8. 360° 全景预览（Panorama）

对应代码：[ProductionPanoramaCanvas.qml](file:///Users/li/code/Lumen/src/qml/Mvp/ProductionPanoramaCanvas.qml)、[panorama_canvas.h](file:///Users/li/code/Lumen/src/qml/panorama_canvas.h)

- [ ] **自动识别与切换**：带 GPano 等距柱状 JPEG 在缩略图显示 `360` 徽章；全屏按 `V` 或右键「以 360° 查看 / 切换到平面视图」自由切换（非全景图无此入口）。
- [ ] **视角与缩放控制**：
  - [ ] 鼠标左键拖拽环顾视角，方向键（`←`/`→`/`↑`/`↓`）或底部控制栏方向按钮（支持长按连发）转动视角。
  - [ ] 鼠标滚轮、`+`/`-` 或底部放大/缩小按钮调节缩放；按 `F` 或复位按钮恢复初始视角。
  - [ ] 底部 `FOV H`（15°–120°）与 `FOV V`（5°–150°）输入框支持独立修改，回车/失焦生效，`Esc` 还原。
- [ ] **定位缩略图与像素探针**：
  - [ ] 开启缩略图后左下角显示等距柱状全景小图与实时视口区域框，点击/拖拽小图可跳转至对应朝向。
  - [ ] 开启像素值后悬停画面右下角显示原图坐标与 RGB 读数（悬停底部控制栏或缩略图时不误报）。
- [ ] **大图流式瓦片与退出**：高分辨率全景（如 8K/16K）缩放时清晰瓦片逐步加载、无明显卡顿；双击画布或按 `Esc` 正常退出（点击控制栏空白不误退）。

---

## 9. 多图同步对比工作台（ComparePage）

对应代码：[ComparePage.qml](file:///Users/li/code/Lumen/src/qml/Pages/ComparePage.qml)、[compare_controller.h](file:///Users/li/code/Lumen/src/qml/compare_controller.h)、[qml_image_canvas.cpp](file:///Users/li/code/Lumen/src/qml/qml_image_canvas.cpp)

- [ ] **多图布局**：2 图左右分栏、3 图三列、4 图 2×2 网格均正确铺满，点击某图槽位短暂高亮对应槽位焦点边框。
- [ ] **对比模式（2 图专属）**：
  - [ ] **并排对比**：两图并列；超过 2 图时自动禁用拉帘与按住预览按钮。
  - [ ] **垂直拉帘（Split）**：拖动中间分隔手柄/分割线流畅对比左右两图，HUD 自动左右分列对齐。
  - [ ] **按住预览**：并排 2 图时按住键盘 `B` 键或顶栏「按住预览」按钮，左槽临时覆盖显示右图并带「预览」标签；松开按键或窗口失焦时立即恢复。
- [ ] **同步与单图微调**：
  - [ ] 顶栏「同步」开启时，缩放（滚轮/`+`/`-`）与拖拽平移所有槽位相对同步；关闭后各槽位自由操作。
  - [ ] 开启同步状态下按住 `Ctrl`（macOS `Cmd/Ctrl`）拖拽或滚轮，可临时仅调整当前单图。
  - [ ] `F` 全部适应、`1` 全部 1:1 生效；不同分辨率图片同步缩放比例自然。
- [ ] **HUD 信息层与工具弹窗**：
  - [ ] 顶栏 HUD 按钮显示已开启叠加层数量徽章。
  - [ ] 文件信息（含实时缩放比例）、EXIF 拍摄信息、亮度直方图、同步像素值（悬停任意图同时更新所有槽位对应坐标像素值）、视口导航缩略图、平滑显示开关均即时生效。
  - [ ] 弹窗底部顺/逆时针 90° 旋转作用于当前选中槽位，完成后弹出提示并刷新画布（只读格式禁用）；支持 `⌘Z` / `Ctrl+Z` 撤销与重做。
- [ ] **退出对比**：点击左上角「返回」或按 `Esc` 退出，资源释放干净且焦点回到浏览页。

---

## 10. 检视器：图像属性、直方图与报告导出

对应代码：[ImagePropertiesContent.qml](file:///Users/li/code/Lumen/src/qml/Mvp/ImagePropertiesContent.qml)、[PropertiesHistogram.qml](file:///Users/li/code/Lumen/src/qml/Mvp/PropertiesHistogram.qml)、[properties_export.h](file:///Users/li/code/Lumen/src/qml/properties_export.h)

- [ ] **面板交互**：浏览页通过工具栏图标、右键「属性」或快捷键（macOS `⌘I` / Win `Alt+Enter`）开关右侧检视器；拖拽左边缘调宽（320–480px）；窗口较窄时自动转为浮层覆盖模式；全屏页为可拖拽独立弹窗。
- [ ] **概览 Tab（Overview）**：
  - [ ] 含 EXIF 拍摄信息时顶部展示焦距/光圈/快门/ISO 胶囊条。
  - [ ] 文件/图像/拍摄/描述等分组字段完整，文本可选中复制（选中文本时不误触发文件快捷键）。
  - [ ] 存在色彩/元数据告警时显示告警跳转按钮；选中多张图或文件夹时提示文案准确。
- [ ] **直方图 Tab（Histogram）**：
  - [ ] 通道下拉正确列出当前图像原生通道（如 R/G/B、Luminance、Bayer R/Gr/Gb/B、YUV Y/U/V 或 EXR 浮点通道）。
  - [ ] Linear / Log（线性/对数）比例切换即时重绘。
  - [ ] 鼠标悬停曲线显示垂直参考线与「坐标值 · 像素计数」读数胶囊。
  - [ ] 底部均值（Mean）、方差（Variance）、最小值（Min）、最大值（Max）、中位数（Median）统计准确；切换亮/暗主题后坐标轴与曲线配色清晰。
- [ ] **高级 Tab（Advanced）**：色彩空间、ICC 配置文件、原生元数据分组（折叠组可展开/收起）、RAW/YUV 参数与告警卡片显示完整。
- [ ] **导出属性报告（`.txt`）**：点击「导出…」默认位于原图目录且命名为 `<文件名>_properties_<yyyyMMddhhmm>.txt`，保存后文件内容包含 Overview / Advanced / Histogram 统计表 / Warnings，界面显示导出成功或错误状态。

---

## 11. RAW / YUV 显影参数与预设

对应代码：[RawParametersContent.qml](file:///Users/li/code/Lumen/src/qml/Mvp/RawParametersContent.qml)、[raw_parameters_controller.h](file:///Users/li/code/Lumen/src/qml/raw_parameters_controller.h)

- [ ] **入口与状态**：选中 `.raw`/`.yuv`/`.rkraw` 时检视器「RAW / YUV」标签亮起指示点，右键或工具栏可直接打开；全屏遇到未配置参数的无头 RAW/YUV 时可点击提示卡片按钮直接配置。
- [ ] **参数联动显隐**：
  - [ ] 切换格式（NV12 / NV21 / I420 / P010 / MIPI RAW10 / MIPI RAW12 / RAW16）时，色度步长、有效位数、字节序/位对齐、YUV 解析组与 Bayer 显影组按格式正确显隐。
  - [ ] Bayer 开启「去马赛克」时「色彩渲染」自动置灰；黑/白电平、显示 Gamma、白平衡 R/G/B 增益、3×3 CCM 矩阵修改后自动防抖应用并即时刷新画布与缩略图。
  - [ ] `.rkraw` 锁定帧布局/Bayer 排列字段，允许会话级调整显影参数，且提供「重置显影」按钮。
- [ ] **预设与目录批量应用**：
  - [ ] 保存新预设（含默认推荐名）、下拉切换预设、删除选中预设（带二次确认）。
  - [ ] 「应用到文件夹」与「保存预设并应用到文件夹」正确为同目录匹配文件生效并弹出结果提示。

---

## 12. 文件操作、原地编辑、导出与 20 步撤销

对应代码：[ItemContextMenu.qml](file:///Users/li/code/Lumen/src/qml/Mvp/ItemContextMenu.qml)、[BatchRenameDialog.qml](file:///Users/li/code/Lumen/src/qml/Mvp/BatchRenameDialog.qml)、[OrganizeDialog.qml](file:///Users/li/code/Lumen/src/qml/Mvp/OrganizeDialog.qml)、[ImageResizeDialog.qml](file:///Users/li/code/Lumen/src/qml/Mvp/ImageResizeDialog.qml)、[ImageExportDialog.qml](file:///Users/li/code/Lumen/src/qml/Mvp/ImageExportDialog.qml)、[TransferStatus.qml](file:///Users/li/code/Lumen/src/qml/Mvp/TransferStatus.qml)

- [ ] **剪贴板与复制**：
  - [ ] 复制（`⌘C`/`Ctrl+C`）、剪切（Win `Ctrl+X`）、粘贴（`⌘V`/`Ctrl+V`）、macOS 移动粘贴（`⌥⌘V`）、副本（`⌘D`/`Ctrl+D`）。
  - [ ] 复制为：复制路径、复制文件名、复制图像（可粘贴到外部聊天/画图软件）。
- [ ] **拖拽传输与冲突处理**：
  - [ ] 内部拖拽文件到子文件夹/面包屑/侧栏树/另一窗格（默认移动，按住复制修饰键为复制）；拖入外部文件到当前目录。
  - [ ] 大量文件传输时顶部显示 `TransferStatus` 进度条且支持取消。
  - [ ] 遇到同名冲突时弹出解决面板：**替换（旧文件进废纸篓） / 跳过 / 保留两者 / 取消（`Esc`）** 均按预期执行。
- [ ] **整理与新建文件夹**：新建文件夹（`⇧⌘N`/`Ctrl+Shift+N`）、以所选项目新建文件夹、移动到…、复制到…（记住上次目标路径、支持浏览子目录与可选新建子目录）。
- [ ] **重命名**：
  - [ ] 单项重命名优先就地行内编辑（文件默认仅选中不含扩展名的主名），不可见时回退弹窗；非法字符或重名有错误提示。
  - [ ] 多选触发「批量重命名」：查找替换、前缀、后缀、追加序号（起始值/位数），实时预览变化前后对比并拦截重名冲突。
- [ ] **移入废纸篓**：确认弹窗展示预览图/分辨率，勾选「不再询问」同步更新设置项；未开启确认时直接移入系统废纸篓。
- [ ] **原地图像编辑与恢复原图**：
  - [ ] 单图/批量顺逆时针 90° 旋转生效（覆盖普通格式、无头 RAW/YUV、RKRAW），且自动更新 `.mvpview.json` 尺寸/Bayer 排列。
  - [ ] 单图/批量缩放：像素/百分比切换、宽高比锁定联动、快捷预设（25%/50%/75%/1920/1080）、250MP 上限校验、结果汇总/错误详情展示。
  - [ ] 编辑后右键出现「恢复原图」，点击可完整还原原始文件与原始 sidecar 并清理 `.mvpview-original` 备份。
- [ ] **另存为与批量/逐帧导出**：
  - [ ] 单图另存为 / 多图批量导出支持 PNG / JPEG（无头 RAW/YUV 全选同格式时支持保留原格式及 sidecar）；进度条与取消按钮正常，完成后支持「打开文件夹」。
  - [ ] 多帧图像在全屏「保存帧…」可拆分导出每一帧。
- [ ] **撤销与重做（最多 20 步）**：
  - [ ] 依次验证：**重命名、移动、复制、新建文件夹、移入废纸篓、旋转、缩放** 的 `⌘Z`/`Ctrl+Z` 撤销与 `⇧⌘Z`/`Ctrl+Y` 重做。
  - [ ] 状态栏撤销按钮显隐正确、状态反馈文案清晰；撤销后全屏/对比页中的路径与图像画面同步更新。

---

## 13. 设置、色彩管理、快捷键、诊断与更新

对应代码：[SettingsCard.qml](file:///Users/li/code/Lumen/src/qml/Mvp/SettingsCard.qml)、[DiagnosticsPage.qml](file:///Users/li/code/Lumen/src/qml/Mvp/DiagnosticsPage.qml)、[UpdateDialog.qml](file:///Users/li/code/Lumen/src/qml/Mvp/UpdateDialog.qml)、[ApplicationNotices.qml](file:///Users/li/code/Lumen/src/qml/Mvp/ApplicationNotices.qml)

- [ ] **常规（General）**：
  - [ ] 界面语言切换（跟随系统 / 简体中文 / English）立即生效且重启保留。
  - [ ] 「启动时恢复上次目录」、「移入废纸篓前确认」、「自动检查更新」开关生效。
  - [ ] 「恢复默认设置…」二次确认后所有偏好重置，不影响用户图片文件。
- [ ] **显示与色彩管理（Display）**：
  - [ ] 界面主题（跟随系统 / 浅色 / 深色）与侧栏底部日/夜快捷按钮双向同步。
  - [ ] 画布背景（中性灰 / 深灰 / 纯黑 / 纯白）同步作用于画廊、全屏、全景与对比背景。
  - [ ] 显示色彩空间（自动 / sRGB / Display P3 / Adobe RGB / BT.2020）即时清理缓存并重载画面；底部状态栏右侧徽章实时显示当前生效空间，点击直达显示设置。
  - [ ] 应用内嵌 ICC、保留高色深、缩略图展示（完整/填充）、显示格式徽章、遵循 EXIF 方向、平滑显示全部开关有效。
- [ ] **快捷键（Shortcuts）**：
  - [ ] 7 项可自定义快捷键（打开文件夹、查找、设置、侧栏、对比、重命名、新建文件夹）支持弹窗录制、冲突拦截、保留键拦截、单项「重置」及「恢复默认快捷键…」。
  - [ ] 「固定快捷键」折叠面板展示符合当前操作系统的键帽说明。
- [ ] **日志与诊断（Logs & Diagnostics）**：
  - [ ] 日志开关、最小日志级别（Debug–Fatal）、崩溃捕获开关（修改后提示重启生效）正常。
  - [ ] 正确显示本地磁盘占用、保留策略与最近崩溃报告数量；支持打开日志目录、展开路径、清空历史。
  - [ ] 导出诊断 ZIP（24 小时 / 7 天 / 30 天 / 全部，默认不含崩溃转储）进度条、取消与「显示导出文件」正常。
  - [ ] 「删除所有本地应用数据…」二次确认后退出并清理缓存/日志/预设/配置，下次启动为全新状态。
- [ ] **应用内更新与顶部通知**：
  - [ ] 手动/自动检查更新状态流转（检查中 / 最新 / 有更新 / 下载进度与取消 / 校验 / 打开安装或静默重启安装 / 失败重试）。
  - [ ] 更新弹窗支持查看富文本更新说明、「跳过此版本」、「稍后」、「立即更新」。
  - [ ] 右上角通知栏正确展示更新完成提示（6 秒自动消失，悬停暂停）、新版本提示及上次异常退出诊断提示。

---

## 14. 跨平台专项核对（发版必查）

- [ ] **macOS**：
  - [ ] 快捷键符合原生习惯：`Return` 重命名、`⌘⌫` 移入废纸篓、`⌘I` 属性、`⌘O`/`⌘↓` 打开、`⌘↑` 上一级、`⌘[`/`⌘]` 后退/前进、`⇧⌘G` 路径栏、`⌥⌘V` 移动到此处、`⌥⌘S` 侧栏。
  - [ ] Dock 图标保持 `Lumen.icns` 样式；无签名/Sparkle 更新路径均正常；无沙盒权限目录触发授权引导。
- [ ] **Windows**：
  - [ ] 快捷键符合原生习惯：`F2` 重命名、`Delete` 删除、`Ctrl+X` 剪切、`Alt+Enter` 属性、`Alt+↑` 上一级、`Alt+←`/`→` 后退/前进、`Ctrl+L`/`Alt+D` 路径栏、`Ctrl+B` 侧栏。
  - [ ] 默认 OpenGL RHI 后端在全屏与跨屏切换时无驱动崩溃/黑屏；自定义标题栏最小化/最大化/还原/关闭按钮命中准确。
  - [ ] 回收站移入与撤销还原正常；反斜杠/盘符/UNC 路径面包屑解析正确；NSIS 更新包静默安装并重启正常。
