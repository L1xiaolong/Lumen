# Lumen v2.0.2

本次更新改进了超大 PNG/TIFF 图片的浏览，新增 Windows 安装选项，并将官网下载和应用内更新切换到腾讯云 COS。

## 新功能

- **TIFF** 恢复解码支持，可浏览多页 TIFF。超大 PNG 和 TIFF 采用流式预览，并在放大时按当前视口读取原始像素。
- **Windows 安装器** 可以选择是否创建桌面快捷方式。

## 下载与更新

- 官网提供 macOS Apple Silicon 和 Windows x64 的腾讯云下载。GitHub Releases 也提供相同的安装包。
- 从本版起，Lumen 从腾讯云检查后续更新并下载安装包。macOS 的签名自动更新和安装包校验继续使用现有流程。
