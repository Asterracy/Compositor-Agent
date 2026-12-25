# CLI and Recipe v2

Pass one command with arguments as separate strings. Use the absolute CLI path in place of C. RECIPE is a UTF-8 JSON file or a single hyphen for stdin. Files in a recipe are relative to that file, or relative to the current working directory for stdin. Batch input arguments and output directories are relative to the working directory. Every output must be new with an existing parent outside any .comp bundle.

| Command after C | Behavior |
| --- | --- |
| version, doctor | Release metadata or actual shape and camera self-test |
| verify | Compare an extracted portable directory with its inventory. Verify the external SHA256SUMS first |
| capabilities | Supported operations, adjustments, masks, formats, limits and platform differences |
| schema | [Complete machine-readable field and range reference](../Agent/schema.json) |
| inspect INPUT | Raster or project dimensions, layers, sampled histogram, optional RAW defaults |
| layers FILE.comp | Read project metadata without decoding layer pixels |
| validate RECIPE | Evaluate the edit without publishing output |
| preview RECIPE NEW_DIR | Render full edits, skip final exports, save preview and recipe |
| proxy RECIPE NEW_DIR | Reduced RAW workflow with original-grid recipe, defers regions and source dumps |
| run RECIPE NEW_DIR | Full render, editable project and selected derivatives |
| batch RECIPE NEW_DIR INPUT... | Apply an input-free template to a set |
| variants RECIPE NEW_DIR | Append each named steps array to the common recipe |
| proxy-batch, proxy-variants | Equivalent draft commands for RAW sets and comparisons |

The default help display is for humans. Machine commands print one JSON object to stdout. Exit zero indicates success. Schema retains its v2 root and version. Other commands use ok and release version. Errors include ok=false, error and code, with zero-based step or job where available. The legacy agentVersion remains 2.0. Read warnings even on success. No shell interpolation is needed.

## Minimal recipe

```json
{"input":"photo.jpg","before":true,"steps":[{"op":"camera","exposure":0.2,"highlights":-15}],"exports":["comp","jpg"]}
```

For the opt-in [Mac float renderer](photo.md), add `"photo":{}` and consult the version-specific `capabilities.photo.filters` and `schema.photo`. Its default export is png16. Steps are graph nodes. Preserve `recipe.json`, the inputs and all linked assets to re-edit. Use `scopes` to request waveform, parade, vectorscope, falseColor, gamut and histogram. See the [source examples](../examples/mac).

In the document renderer, use exactly one of input or canvas with integer width and height. Put sensor settings under raw only for a RAW file. Steps run in order, referencing unique layer names or IDs. The grid starts at the upper left, except normalized camera guides which start at the lower left. Up to 256 steps and 32 each of sources, regions or masks. Use capabilities and validate together. The [platform table](platforms.md) covers differences.

Each group either publishes as a whole or fails. Read index.json for the mapping from labels to numbered directories, and compare.png for up to 20 jobs. A single run saves recipe.json, report.json, preview.png and the selected exports. Default exports are comp and png. Use [] for a comparison. Explicitly request before, assess, regions, sources and masks for review. Inspect report.quality.flags alongside clipping, edge change and visible detail. A change in geometry limits comparability.

## Replay

Open the saved recipe from its current location with run and a new directory. Inputs and masks in saved recipes are absolute local paths. Preserve them unchanged. A recipe is a sequence of operations, not an embedded copy of the source. Keep comp for editable layers and PNG or TIFF for display. Baked operations can change precision.

See [first edit](../examples/first-edit.json), [RAW](../examples/raw.json), [batch](../examples/batch.json), [local adjustment](../examples/local.json), [variants](../examples/variants.json) and [project format](project-format.md). Replace sample paths and adapt local coordinates to the actual image.
