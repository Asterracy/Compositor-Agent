# Compositor Agent

[English](README.md) · [下载 2.0 Beta](https://github.com/Asterracy/Compositor-Agent/releases/tag/v2.0.0-beta.1) · [安装与回退](docs/installation.md) · [Agent 接入](docs/agents.md) · [配方参考](docs/api.md)

**让 AI Agent 在你的电脑上修图。** 你可以让 Codex、Claude Code 或其他 Agent 比较几张 RAW 的调色方案，单独提亮暗部，或者给一组照片批量套用相同的处理。引擎在本地运行，全程无需打开编辑器。每次编辑都保留原片，并把预览、报告和可重放的 JSON 配方写入新文件夹。

<!-- 由本地会话在此插入已制作完成的 29 秒项目宣传片及封面。 -->

**Mac 开发预览版**的[浮点摄影指南](docs/photo.zh-CN.md)从一张无需素材的日落开始，介绍 RAW 显影、无损节点、人像精修、组照匹配和 HDR 合并。请用当前源码构建，并查看 `capabilities.photo`。下方的 2.0 Beta 下载版尚未包含这些工具。

## 直接把这段话发给 Agent

> 帮我安装 https://github.com/Asterracy/Compositor-Agent 。识别我的系统，下载并校验 2.0 Beta 的 CLI，运行 doctor 和 capabilities，再用自带示例在新目录里做一次修图，给我看结果。保留现有全局配置。

便携版自带运行时，无需另装 Python、Photoshop 或 Compositor.app。照片由本地引擎处理。如果让外部 Agent 查看预览，客户端可能把图像发给模型服务商。

| 系统 | 便携版 | 用户级安装脚本 |
| --- | --- | --- |
| Apple 芯片 Mac，macOS 26 及以上 | [Mac arm64 压缩包](https://github.com/Asterracy/Compositor-Agent/releases/download/v2.0.0-beta.1/Compositor-Agent-2.0.0-beta.1-macos-arm64.tar.gz) | [install.sh](install.sh) |
| Windows x64 | [Windows ZIP](https://github.com/Asterracy/Compositor-Agent/releases/download/v2.0.0-beta.1/Compositor-Agent-2.0.0-beta.1-windows-x64.zip) | [install.ps1](install.ps1) |

[校验值](https://github.com/Asterracy/Compositor-Agent/releases/download/v2.0.0-beta.1/SHA256SUMS) · [通用 Skill](https://github.com/Asterracy/Compositor-Agent/releases/download/v2.0.0-beta.1/Compositor-Agent-2.0.0-beta.1-skill.zip) · [示例配方](examples) · [源码和许可](THIRD_PARTY_NOTICES.md)

## 第一次运行

下载发行页里的安装脚本、SHA256SUMS 和示例 ZIP，核对哈希后将示例解压到当前目录，保留 examples 文件夹。也可以直接从对应版本的仓库根目录运行。脚本会下载对应平台的压缩包，校验并试渲染，成功后才安装。每次运行换一个新的输出目录。

**macOS 终端**

```sh
bash install.sh install
C="$HOME/.local/share/compositor-agent/2.0.0-beta.1/compositor"
"$C" doctor
"$C" run examples/first-edit.json first-edit
```

**Windows PowerShell 7**

```powershell
.\install.ps1 -Action Install
$C = Join-Path $env:LOCALAPPDATA 'Compositor-Agent\2.0.0-beta.1\compositor.exe'
& $C doctor
& $C run examples/first-edit.json first-edit
```

打开 first-edit/preview.png 看效果。旁边还有原尺寸 PNG、JPEG、可编辑工程、recipe.json 和 report.json。只想免安装使用时，校验后把便携包解压到空目录，将 C 设为里面的可执行文件路径即可。

本版未做开发者发行签名或 Apple 公证。如果被系统拦截，请遵守安全提示，按[源码构建指南](docs/installation.md#from-source)操作。升级时保留旧版本，改用新版本路径即可。切回原路径就能回退。卸载使用对应版本脚本，把 install 改为 uninstall。请把照片和输出保存在安装目录以外。

## 用在自己的照片上

**先看 RAW 小样，再导出原尺寸。** 假设 photo.dng 和 examples 文件夹在同一目录，把 [raw.json](examples/raw.json) 中的 input 改为 `../photo.dng`。以下使用 Mac 语法，在 PowerShell 里把 `"$C"` 换成 `& $C`。

```sh
"$C" inspect photo.dng
"$C" proxy examples/raw.json draft
"$C" run draft/recipe.json final
```

第二步结束后，检查 draft/preview.png、蒙版和画质提示。第三步会重新读取原片，按完整尺寸回放。请保留原片和外部蒙版。普通照片或需要裁切、改变尺寸时，用 preview 代替 proxy。

**一份配方批量处理。** [批处理模板](examples/batch.json)会适度提亮阴影、压低高光。

```sh
"$C" batch examples/batch.json delivery a.jpg b.jpg c.jpg
```

打开 delivery/compare.png 查看对照图，各子目录保留独立配方。也可以试试[同一张照片的多种风格](examples/variants.json)和[局部提亮](examples/local.json)。局部蒙版的坐标要按实际照片调整。

## 让 Agent 接手

先让 Agent 运行 capabilities 读取平台能力，再用 inspect 查看照片。需要时安装 [Skill](skills/compositor-agent/SKILL.md)，把目录放入项目下的 `.agents/skills/` 或 `.claude/skills/`。可选的 MCP 服务使用独立 Python 环境，启动方式为 `uv run --script "安装目录/server.py" "照片项目目录"`，两个路径都要写完整。详见 [Codex、Claude Code 和标准 MCP 配置](docs/agents.md)。

## 体积与性能

| [Beta 实测记录](https://github.com/Asterracy/Compositor-Agent/actions/runs/48996664538) | 下载 / 安装后 | RAW 代理 | 完整导出 |
| --- | ---: | ---: | ---: |
| Apple 芯片 Mac | 8.7 / 22.7 MiB | 5.808 秒 | 2.519 秒 |
| Windows x64 | 14.6 / 33.8 MiB | 0.234 秒 | 3.610 秒 |

在 GitHub 托管的两台机器上，先运行一次 RAW 代理，再回放一次。本轮 Mac 首次代理比随后完整导出更慢，实际使用时不保证加速。使用 2048 × 1536 的无压缩 Bayer DNG 做相机调整，代理生成 512 × 384 的预览，完整回放包含原尺寸 JPEG 和 PNG16 导出。体积包含运行库和许可文件，安装后按文件字节数求和，未计入可选 MCP 环境、Skill 和源码。不同构建的体积会略有变化。

基准使用合成素材。不同相机和压缩格式会影响 RAW 支持与速度。Windows 使用 LibRaw 和 SDR 管线，Mac 采用 Apple RAW 和 Vision。跨平台编辑前先看[能力差异](docs/platforms.md)。

## 更多资料

[常见问题](docs/faq.md) · [API](docs/api.md) · [配方规范](Agent/schema.json) · [工程格式](docs/project-format.md) · [更新记录](CHANGELOG.md) · [参与贡献](CONTRIBUTING.md) · [安全](SECURITY.md) · [中英文发行说明](RELEASE_NOTES.md)

独立开源项目，基于 Robbie Tilton / Wonder Assembly LLC 的 [Compositor 1.5.3](https://github.com/robbietilton/Compositor/tree/554104cf1c2de844c1acbd60b4f7b422bd6ce7bd)、[无界面原型](https://github.com/Asterracy/Compositor/tree/1c9c224d60dacfbbf5c81451832416bd70d48493) 和 [Cengokill/CompositorWindows](https://github.com/Cengokill/CompositorWindows/tree/95f2e8839686c3be665c7c5b763401b6cecb8653)。保留 [MIT 许可](LICENSE)及[第三方声明](THIRD_PARTY_NOTICES.md)。
