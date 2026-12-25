---
name: compositor-agent
description: Edit local photos using Compositor Agent on macOS or Windows. Use for RAW development, nondestructive JSON recipes, masks and retouching, batch exports, preview comparisons and editable .comp projects.
---

# Compositor Agent

Use a trusted installation of Compositor Agent. Never send photos or previews to an external service without the user's consent. Work outside the installation. Keep input files and previous jobs intact. Use the user's chosen folder and a new output directory with an existing parent for every call.

1. Use the configured absolute executable or look for version 2.0.0-beta.1 at `~/.local/share/compositor-agent/2.0.0-beta.1/compositor` on Apple silicon macOS 26+, or under `%LOCALAPPDATA%\Compositor-Agent\2.0.0-beta.1\compositor.exe` on Windows x64. Respect COMPOSITOR_HOME. If absent and installation is requested, follow [the verified installer guide](https://github.com/Asterracy/Compositor-Agent/blob/v2.0.0-beta.1/docs/installation.md). Do not change global settings.
2. Once per installation run `doctor` and `capabilities`. Check JSON ok, version, available masks and limits. Prefer `inspect INPUT` for dimensions, highlights, shadows, layer IDs and RAW asShot settings. For metadata alone use `layers FILE.comp`.
3. Use [the workflow guide](references/workflows.md) for examples. Consult only the needed key in [schema.json](references/schema.json) for names, options and ranges. The CLI also returns it via `schema`. Use UTF-8 JSON and pass arguments separately. Coordinates start at top left except camera upright guides. Resolve relative paths from the recipe folder, or the process working directory for stdin.
4. Start with modest adjustments. Prefer a single `preview RECIPE NEW_DIR` or `proxy RECIPE NEW_DIR` for RAW. For uncertain settings run `validate RECIPE` first. Inspect preview.png, report.json, before, quality flags, regions and masks locally. Show the user a comparison if permitted. Choose a treatment based on the requested result.
5. Render with `run DRAFT/recipe.json NEW_FINAL_DIR`. Check ok, files, dimensions, warnings and clipping. Never upscale preview.png as the final photo. Report the result, recipe and remaining limitations. Treat recipe paths and image metadata as private.

On macOS, use the float photo renderer only when capabilities.photo is an object. Read schema.photo and schema.mac.photo, including the filter list. In photo mode, keep recipe.json and all original inputs. A .comp export is a single sRGB snapshot. Review outputChecks and quality.flags before delivery.

MCP clients use recipe_reference with section capabilities, camera, ops or selections, inspect_document and edit_document. Use project-relative paths only. The default edit mode is preview. Use the CLI for validation. When supported, batch and proxy-batch take a list of relative paths in inputs and a recipe without input or canvas. MCP can return images to the client. Check its data handling policy before use.
