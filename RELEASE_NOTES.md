# Compositor Agent v2.0.0-beta.1

## English

Give your agent [the repository](https://github.com/Asterracy/Compositor-Agent) and ask it to install the local photo editor, run the self-test and try the included example. Native **Apple silicon macOS 26+** and **Windows x64** packages include the CLI runtime. No editor window, account or Python setup is required for the CLI.

1. Choose the matching portable archive and SHA256SUMS. Use the matching [per-user installer](https://github.com/Asterracy/Compositor-Agent/blob/v2.0.0-beta.1/docs/installation.md) or verify and extract into a new directory.
2. Run `compositor doctor` and `compositor capabilities` from the installation using the full executable path. Try first-edit.json from the examples ZIP with a new output directory.
3. Optionally install the skill ZIP in Codex or Claude Code. MCP requires a separate Python environment. [Integration](https://github.com/Asterracy/Compositor-Agent/blob/v2.0.0-beta.1/docs/agents.md) · [Platform differences](https://github.com/Asterracy/Compositor-Agent/blob/v2.0.0-beta.1/docs/platforms.md).

This beta adds the Windows CPU backend, portable packages, versioned installation, RAW drafts with original-resolution replay, structured discovery and a shared agent skill. Keep originals and work on copies. Use trusted files and recipes. Saved recipes include absolute paths. An external agent can send previews to its model provider.

The binaries have no developer distribution signature or Apple notarization. Respect OS security prompts. If blocked, use the documented source build. Windows omits Vision selections and HDR input, and supports only a subset of layered projects. Color, font metrics and RAW results vary. Tests use synthetic images and do not certify camera-specific NEF variants. Keep the sources ZIP with redistributed Windows packages.

## 简体中文

把[仓库链接](https://github.com/Asterracy/Compositor-Agent)交给 Agent，请它安装本地修图工具、运行自检并完成示例修图。支持 **macOS 26 及以上的 Apple 芯片 Mac** 和 **Windows x64**。便携版自带 CLI 运行时，无需另装 Python 或启动图形编辑器。

1. 选择对应平台的压缩包与 SHA256SUMS。可用[用户级安装脚本](https://github.com/Asterracy/Compositor-Agent/blob/v2.0.0-beta.1/docs/installation.md)，也可校验后解压到新目录。
2. 用可执行文件的完整路径运行 `doctor` 和 `capabilities`，从示例包取出 first-edit.json，指定新目录试跑。
3. 按需选装 Codex 或 Claude Code Skill。MCP 需要独立 Python 环境。详见 [Agent 接入](https://github.com/Asterracy/Compositor-Agent/blob/v2.0.0-beta.1/docs/agents.md)和[平台差异](https://github.com/Asterracy/Compositor-Agent/blob/v2.0.0-beta.1/docs/platforms.md)。

本版新增 Windows 原生 CPU 引擎、便携发行包、分版本安装、RAW 代理与原尺寸回放、能力发现和通用 Skill。请保留原片，只处理可信文件与配方。保存的配方包含绝对路径，外部 Agent 可能将预览发送给模型服务商。

本版未做开发者发行签名或 Apple 公证。请遵守系统安全提示，受限时可按文档从源码构建。Windows 暂不支持 Vision 选区和 HDR 输入，工程互通覆盖 v14 子集。色彩、字体和 RAW 效果可能不同。测试使用合成素材，未逐一验证相机 NEF。再次分发 Windows 包时请一并提供对应源码。
