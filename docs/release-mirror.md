# 腾讯云 COS 发布

[Lumen 官网](https://lumen-image-viewer.pages.dev/) 由 Cloudflare Pages 托管，官网和迁移后的官方 App 从 `lumen-1328255054`（`ap-guangzhou`）读取版本和安装包。GitHub Releases 同步保留安装包，供手动下载和旧版 App 过渡。

| COS 对象 | 用途 |
| --- | --- |
| `latest/release.json` | 官网及 App 共用的正式版清单，包含更新说明、文件大小、SHA-256 和下载地址 |
| `latest/Lumen-latest-arm64.dmg` | 官网静态 macOS 下载地址 |
| `latest/Lumen-Setup-latest.exe` | 官网静态 Windows 下载地址 |
| `releases/<tag>/` | 分版本保存安装包、发布清单和可选的签名 appcast |

Windows 和 macOS 普通下载会验证 SHA-256。配置了 Sparkle 的 macOS 正式版从同一个 COS 版本目录读取签名 appcast 和 DMG。Sparkle 密钥沿用原有配置。Fork 继续使用自己的 GitHub Releases。

## 一次性配置

1. 在腾讯云 COS 控制台提前为 `latest/` 和 `releases/` 路径允许匿名 `GetObject` 和 `HeadObject`。这个桶若专用于公开发布，也可以设为「公有读私有写」。[腾讯云对象存储访问权限文档](https://cloud.tencent.com/document/product/436/30749)
2. 在 COS 跨域规则添加来源 `https://lumen-image-viewer.pages.dev`，允许 `GET`，并开启 `Vary: Origin`。如需显示本地预览或 Pages 预览网站的版本信息，按环境添加对应来源。静态下载按钮直接打开 COS 地址。[腾讯云 COS 跨域配置文档](https://cloud.tencent.com/document/product/436/13318)
3. 在 `L1xiaolong/Lumen` 的 GitHub Actions Secrets 配置 `COS_SECRET_ID`、`COS_SECRET_KEY`。使用仅有该桶发版权限的 CAM 子账号。可按腾讯云的简单上传、分块上传和对象读取策略配置 `PutObject`、`InitiateMultipartUpload`、`UploadPart`、`CompleteMultipartUpload`、`AbortMultipartUpload`、`ListParts`、`ListMultipartUploads`、`HeadObject` 和 `GetObject`。[腾讯云 COS API 授权策略](https://cloud.tencent.com/document/product/436/31923)

## 发版

推送匹配项目版本的 `v*` 标签后，Release 工作流先构建双平台安装包，再上传到 COS 并检查公开链接。正式版的安装包和签名 appcast 都可访问后，才更新 `latest/release.json`。预发布和旧版补传只写版本目录。之后工作流发布同一批文件到 GitHub Releases。

安装包采用并行分块上传。固定下载地址由 COS 桶内复制生成，发版机器只需要上传一份安装包。

发布作业串行运行。重跑失败的发布作业可以复用原有构建产物。如果同一个正式版的安装包已经在 COS 发布，重跑时请使用原文件或发布新版本号。

如果修复仅涉及发版工作流、COS 上传脚本或本文档，从修复所在的分支手动运行 Release，填写原版本号和 `artifacts_run_id`。它会复用该运行已构建的两份安装包，发布标签仍指向原构建提交。

如果复用构建时 GitHub 拒绝工作流创建新标签，由有权限的维护者先将标签推送到原构建提交，再重试发布作业。

新版 App 安装后才会从 COS 检查后续更新。此前发布的 App 已内置 GitHub 检查地址，可以通过 GitHub 的过渡版本更新一次，也可以从官网下载安装。

## 首次补传已发布的 v2.0.1

以下命令在 Lumen 仓库运行。先安装 [COSCLI](https://github.com/tencentyun/coscli/releases/tag/v1.0.9)，并在本地环境配置 `COS_SECRET_ID` 和 `COS_SECRET_KEY`。安装包已有时直接使用已核对过的正式版文件。

```sh
assets="$(mktemp -d)"
gh release download v2.0.1 --repo L1xiaolong/Lumen --dir "$assets" \
  --pattern 'Lumen-v2.0.1-macos-arm64.dmg' \
  --pattern 'Lumen-v2.0.1-windows-x64-setup.exe'
gh release view v2.0.1 --repo L1xiaolong/Lumen --json body --jq .body > "$assets/notes.md"
RELEASE_NOTES_FILE="$assets/notes.md" ./scripts/upload_release_cos.sh v2.0.1 \
  "$assets/Lumen-v2.0.1-macos-arm64.dmg" \
  "$assets/Lumen-v2.0.1-windows-x64-setup.exe"
```

v2.0.1 原有签名 appcast 的 DMG 地址是 GitHub。在补传中省略它。之后工作流生成的 appcast 会签入 COS 安装包地址。

## 验证上线

```sh
origin=https://lumen-image-viewer.pages.dev
base=https://lumen-1328255054.cos.ap-guangzhou.myqcloud.com
curl -fsS -D - -H "Origin: $origin" "$base/latest/release.json"
curl -fsSI "$base/latest/Lumen-latest-arm64.dmg"
curl -fsSI "$base/latest/Lumen-Setup-latest.exe"
```

先看到清单和两个安装包返回 HTTP 200，并确认清单响应允许官网来源。再将 `Lumen-website` 的 `dist/` 部署到现有 Cloudflare Pages 项目。部署后确认下载按钮指向清单中的 COS 对象。用低于最新正式版且已切换到 COS 的 App 检查更新，验证 Windows 安装和 macOS Sparkle 流程。[Cloudflare Pages 部署文档](https://developers.cloudflare.com/pages/)
