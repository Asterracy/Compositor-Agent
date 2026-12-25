# Compositor Agent

[简体中文](README.zh-CN.md) · [Download 2.0 Beta](https://github.com/Asterracy/Compositor-Agent/releases/tag/v2.0.0-beta.1) · [Installation](docs/installation.md) · [Agent integration](docs/agents.md) · [Recipe reference](docs/api.md)

**Local photo editing for AI agents.** Ask Codex, Claude Code or another agent to compare RAW grades, lift shadows inside a mask or export a consistent set of photos. Compositor Agent renders the edits locally without opening a window. Every job writes a new folder with a preview, a report and a reusable JSON recipe. Your originals stay intact.

<!-- Insert the approved 29-second project film and cover here when the assets are available. -->

**Mac development preview.** The [float photo guide](docs/photo.md) walks through a self-contained sunset, RAW development, editable node graphs, retouching, batch matching and HDR. Build from this checkout and check `capabilities.photo`. The release downloads below predate these tools.

## Start with a conversation

Give your agent this prompt

> Install https://github.com/Asterracy/Compositor-Agent for my operating system. Use the verified 2.0 Beta CLI, run doctor and capabilities, and make a first edit from the included example in a new folder. Show me the result. Leave global configuration alone.

The CLI includes its runtime. No separate Python installation, Photoshop or Compositor.app required. The editor processes photos locally. An agent that sees your previews may send them to its model provider.

| Platform | Portable download | Installation |
| --- | --- | --- |
| Apple silicon · macOS 26+ | [Mac arm64 archive](https://github.com/Asterracy/Compositor-Agent/releases/download/v2.0.0-beta.1/Compositor-Agent-2.0.0-beta.1-macos-arm64.tar.gz) | [install.sh](install.sh) |
| Windows x64 | [Windows ZIP](https://github.com/Asterracy/Compositor-Agent/releases/download/v2.0.0-beta.1/Compositor-Agent-2.0.0-beta.1-windows-x64.zip) | [install.ps1](install.ps1) |

[SHA256SUMS](https://github.com/Asterracy/Compositor-Agent/releases/download/v2.0.0-beta.1/SHA256SUMS) · [Skill](https://github.com/Asterracy/Compositor-Agent/releases/download/v2.0.0-beta.1/Compositor-Agent-2.0.0-beta.1-skill.zip) · [Examples](examples) · [Sources and notices](THIRD_PARTY_NOTICES.md)

Verify downloads before use. The scripts install per user, keep versions separate and support removal. This beta has no distributor signature or Apple notarization. Respect OS security prompts. If blocked, use the documented [source build](docs/installation.md#from-source).

## Quick start

With a checked-out copy of this tag, run the matching commands from the repository root. Use a new output directory each time.

**macOS**

```sh
bash install.sh install
C="$HOME/.local/share/compositor-agent/2.0.0-beta.1/compositor"
"$C" doctor
"$C" run examples/first-edit.json first-edit
```

**Windows · PowerShell 7**

```powershell
.\install.ps1 -Action Install
$C = Join-Path $env:LOCALAPPDATA 'Compositor-Agent\2.0.0-beta.1\compositor.exe'
& $C doctor
& $C run examples/first-edit.json first-edit
```

Open first-edit/preview.png. You also get a full-size PNG, JPEG, editable v14 project, recipe.json and report.json. With the portable archive use the absolute path to the extracted executable in place of C.

## Try it on photos

**Develop a RAW twice.** For a photo.dng beside examples, set input in [raw.json](examples/raw.json) to `../photo.dng`. Paths are relative to the recipe file. Run these arguments with the installed CLI. The examples below use the Mac shell. In PowerShell replace `"$C"` with `& $C`.

```sh
"$C" inspect photo.dng
"$C" proxy examples/raw.json draft
"$C" run draft/recipe.json final
```

Review draft/preview.png, masks and quality flags before replay. Keep the original file and masks available. The final render reads the original again at full resolution. For layout edits or non-RAW files use preview.

**Apply one treatment to a set.** The [batch template](examples/batch.json) contains no input and lifts shadows while protecting highlights.

```sh
"$C" batch examples/batch.json delivery a.jpg b.jpg c.jpg
```

Review delivery/compare.png and the numbered recipes. For a single photo compare looks with [variants](examples/variants.json) or use a [local adjustment](examples/local.json). Adapt the ellipse to your subject.

## Agent interface

Run capabilities once, inspect the input and request only the fields you need. The [skill](skills/compositor-agent/SKILL.md) explains selection, RAW, validation and recovery. For optional stdio MCP use `uv run --script "/absolute/install/server.py" "/absolute/photo-project"`. This separate integration offers recipe_reference, inspect_document and edit_document. [Codex, Claude Code and MCP setup](docs/agents.md).

## Measurements

| [Beta test run](https://github.com/Asterracy/Compositor-Agent/actions/runs/48996664538) | Download / installed | RAW draft | Full export |
| --- | ---: | ---: | ---: |
| Apple silicon macOS | 8.7 / 22.7 MiB | 5.808 s | 2.519 s |
| Windows x64 | 14.6 / 33.8 MiB | 0.234 s | 3.610 s |

First timed RAW draft followed by one replay on GitHub-hosted runners. The first Mac draft was slower than replay in this run. Do not infer a general speedup. A 2048 × 1536 uncompressed Bayer DNG was graded with camera controls. The draft produces a 512 × 384 preview. Replay includes full-size JPEG and PNG16 exports. Sizes include runtime libraries and notices, excluding the optional MCP environment, skill and sources. Installed size is the sum of file lengths. Build variation is expected.

The measurements use synthetic inputs. RAW decoder behavior varies by camera. Windows uses LibRaw and an SDR pipeline. Mac uses Apple RAW and Vision. Review the [platform comparison](docs/platforms.md) before exchanging projects.

## Learn more

[FAQ](docs/faq.md) · [API](docs/api.md) · [Recipe v2](Agent/schema.json) · [Project format](docs/project-format.md) · [Changelog](CHANGELOG.md) · [Contributing](CONTRIBUTING.md) · [Security](SECURITY.md) · [Release notes](RELEASE_NOTES.md)

Independent MIT project based on [Compositor 1.5.3](https://github.com/robbietilton/Compositor/tree/554104cf1c2de844c1acbd60b4f7b422bd6ce7bd) by Robbie Tilton / Wonder Assembly LLC, the [headless prototype](https://github.com/Asterracy/Compositor/tree/1c9c224d60dacfbbf5c81451832416bd70d48493) and [Cengokill/CompositorWindows](https://github.com/Cengokill/CompositorWindows/tree/95f2e8839686c3be665c7c5b763401b6cecb8653). [License](LICENSE) · [Third-party notices](THIRD_PARTY_NOTICES.md).
