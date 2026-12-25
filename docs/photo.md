# Float photo recipes on Mac

[简体中文](photo.zh-CN.md) · [Examples](../examples/mac) · [Parameter reference](../Agent/schema.json)

This feature is in the development source for Apple silicon and macOS 26+. The published 2.0 Beta 1 predates it. Check `capabilities.photo` for an object with the supported filters. The normal document renderer remains available on both platforms.

## Run a complete example

From a checkout with the macOS SDK and Swift toolchain, run these commands at the project root. Use a fresh destination each time.

```sh
bash Agent/build.sh
C="$PWD/Agent/cli.py"
"$C" doctor
"$C" capabilities
"$C" run examples/mac/studio.json sunset
```

Open `sunset/preview.png`, `selection-0.png` and `scope-waveform.png`. In `sunset/recipe.json` try changing the exposure of `light` and render to a second directory. This scene uses a generated canvas and needs no other files.

| Example | Input to supply | What to try |
| --- | --- | --- |
| [studio](../examples/mac/studio.json) | None | Compare the Display P3 16-bit PNG, sRGB proof and float EXR. Set `photo.outputNode` to `sun` to inspect the high values before film and tone mapping. |
| [negative](../examples/mac/negative.json) | A supported RAW in place of `original.NEF` | Inspect the shadow mask and compare `photo.version` 0 and 1. The second version changes the temperature slider. |
| [retouch](../examples/mac/retouch.json) | A portrait with revised mask coordinates | Recombine frequencies, sample a repair into a transparent layer, then paint a neutral dodge and burn map. |
| [series](../examples/mac/series.json) | One to sixteen reference paths plus batch inputs | Inspect the comparison, review flagged frames and tune an individual `matched.json`. |
| [bracket](../examples/mac/bracket.json) | A middle, short and long exposure | Set the EV differences for the bracket. Inspect the scene-linear EXR and the registration report. |

## Develop a RAW and revise it

Copy a recipe beside the pictures, or edit the paths relative to the recipe file. These commands assume `negative.json` and the named input are in the current folder.

```sh
"$C" inspect original.NEF
"$C" proxy negative.json draft
"$C" run draft/recipe.json full
```

Use `proxy` for supported fixed-grid RAW edits. The preview is approximate. The saved recipe retains full-size coordinates. Use `preview` for other images, geometry changes and stacks. It processes the full image and omits the main exports. Review masks, `report.json` and 100% regions in the full render. Keep the original, all linked files and `recipe.json` together. Saved recipes carry absolute local paths.

**Output and precision.** Enable the renderer with `"photo":{}`. It uses premultiplied RGBA float32 in extended linear Display P3. Input ICC profiles are interpreted by macOS. Untagged files depend on the system decoder. Raw defaults disable gamut mapping, boost and supported local tone mapping. Apple’s camera rendering and highlights still depend on the OS and file. The float path has its own `camera` subset. See `schema.photo` and `schema.mac.photo` before translating a document recipe.

- Choose `photo.output` from `sRGB`, `displayP3`, `adobeRGB` and `proPhoto`, or use `outputICC:{"path":"target.icc"}` for a local RGB profile. `proof` or `proofICC` produces an sRGB simulation of an RGB conversion. Gamut warnings for custom profiles compare the actual 16-bit conversion back to the working image. A large round-trip difference can also indicate a lossy profile transform.
- The default export is `png16`. PNG, TIFF, JPEG, previews and the `comp` snapshot have a bounded display range. Place `toneMap` at the end if needed. Keep a separate render before this step for HDR. `exr` always writes linear Display P3 float32 with chromaticities and associated alpha. It preserves negative and above-white values. This is a radiance file, without PQ, HLG or a gain map.
- A photo `comp` contains one 16-bit sRGB snapshot for v14 exchange. Re-edit the JSON graph. Omit `photo` for conventional editable document layers and PDF.

**RAW noise.** Add `raw.aiDenoise` only when wanted. It fits a small blind-spot predictor to the scene. `asShot.aiDenoise` reports the domain, estimated sigma and whether a learned checkpoint beat a local mean on held-out samples. Compare fine texture at full size. `color`, `banding`, `moire` and iterative `sharpen` are separately controlled. The `superResolution` step uses 2× edge-directed interpolation without synthesized texture.

| Domain | Actual processing |
| --- | --- |
| `auto` | Same-phase prefilter for compatible uncompressed 16-bit strip Bayer DNGs. Otherwise linear RGB after Apple RAW, including directly opened NEFs. |
| `linear` | Linear RGB after Apple RAW. Also available on a rendered image as an `aiDenoise` step. |
| `bayer` | Require a supported sensor DNG. Apple demosaics a filtered in-memory copy. |
| `joint` | Native noise-aware demosaicing on a full, uncropped Bayer DNG with a color matrix and as-shot neutral. Uses `raw.wbGains`, `profileKelvin` and `exposure`. Remove other Apple options. Draft mode also processes the full mosaic here. |

For a compressed Bayer file supported by LibRaw, the optional `uv run --script Agent/Tools/bayer_dng.py original.NEF sensor.dng` writes a new sensor DNG. It needs separately installed dependencies and omits maker notes, embedded lens information and vendor corrections. Check the result against the original. Support for a particular camera and compression, including Nikon HE and HE★, depends on the decoder. Keep the NEF.

**Color and optics.** `lensProfile` uses EXIF or explicit `lens`, `focal` and `aperture` with the [Nikon Z data](../Agent/Profiles/NikonZ.json). Inspect `nodes[].profile` for active corrections. Disable Apple lens correction where available before applying a second profile. `calibrate` fits a reusable matrix from samples or a flat 6×4 Classic chart. Mark the outer corners clockwise from the upper left with dark skin first. The engine projects the grid into the photo. `nodes[].profile.fitDeltaE00` lists D50 CIEDE2000 color differences before and after fitting, measured on the calibration patches themselves. Use a separate shot to assess generalization. `cameraProfile` takes a linear P3 matrix or a relative DCP transform. Provide a corresponding XYZ-to-camera `baseMatrix` or `baseProfile` for a non-DNG. The supported single/dual-illuminant transforms include forward matrices, HueSat maps, look tables, exposure offset and tone curves. `matrixOnly` deliberately selects ColorMatrix alone. This relative transform cannot reproduce a vendor RAW pipeline exactly.

## Work with nodes and masks

Each step reads the previous output unless `inputNode` names `source` or an earlier `id`. A `mix` reads another output via `with`. Turn a filter off with `enabled:false`. `smartObject` holds an ordered list of filters on the current image or a linked `path`. Blend and mask on matching grids. Versions count ordered patches in `photo.history`. To try a specific white balance, add this entry to that array and select the new version.

```json
{"node":"source","changes":{"raw":{"temperature":4900}}}
```

Caching is off by default. For an expensive RAW development use `"cacheMB":800,"cacheNodes":["source"]` inside `photo` and add `"cacheFrom":{"path":"previous/photo.cache"}` on the next run. A single 45 MP float frame needs around 687 MiB. Changed inputs invalidate dependent records. Requests for mask images re-evaluate filter nodes. Use only your own trusted caches and treat them as full-resolution photographs.

For local work, combine `lights`, `darks` and `midtones` levels 1–5, luminance or saturation ranges, gradients and existing masks with `intersect`, `union` or `subtract`. `blendIf` uses four ordered points for a smooth rise, full strength and smooth fall. Range masks use display-encoded P3 values. A mask on an adjustment can include additional checks.

```json
{"id":"cheeks","op":"exposure","exposure":0.18,
 "mask":{"kind":"combine","mode":"subtract","masks":[
   {"kind":"portrait","part":"faceSkin","index":0,"expected":1},
   {"kind":"portrait","part":"eyes","index":0},
   {"kind":"portrait","part":"lips","index":0}]},
 "maskCheck":{"within":{"kind":"portrait","part":"faceSkin","index":0},"maxOutside":0.01}}
```

Request `"masks":["cheeks"]` at the top level. Index 0 means the leftmost detected face. Always check the mask visually. Vision landmarks, color estimates and guided edge refinement can miss occluded features, flyaway hair and fine detail. `extract` accepts a foreground mask and `decontaminate`. For coarse semantic classes such as hair, skin and clothes, an optional local [MediaPipe model](../THIRD_PARTY_NOTICES.md) is available. The renderer never downloads weights. To opt in, run `python3 Agent/Tools/portrait_model.py portrait.tflite` and use `{"kind":"portrait","part":"hair","model":{"path":"portrait.tflite"}}`. This is a separate 16.4 MB file.

## Grade, compare and check

- Use `colorCurves` for six hue, saturation and luminance relationships. Use `channelMixer`, `selectiveColor`, `colorWarper`, `logWheels` and `lut3D` for global or masked grades. To bake a global Display P3 grade set `photo.lutSize` to 33. This creates `grade.cube`. RAW settings, masks and spatial operations cannot be encoded. Set grain, halation and bloom to zero to include `film`. Use a fixed grain seed for repeatable renders.
- Run `"$C" batch series.json set a.jpg b.jpg`. `match` derives editable steps from median reference statistics. `recipe.json` remeasures references and `matched.json` freezes the plan for that image. `consistency.json` lists outliers, `index.json` maps labels to folders and groups of up to 20 get `compare.png`. Warm-color and skin checks are approximate. Supply a reviewed `skinMask` for a specific subject.
- `hdrMerge`, `focusStack` and `panorama` take the current frame plus 1–32 more. For HDR, +1 EV means twice the brightness of the base. Omit EV for estimation from overlap. Use capture order for panoramas. Review `nodes[].stack.frames` and seams. Repetitive texture, motion and parallax can defeat registration. Set `offset` or `transform` per frame when needed.
- `quality.flags` is a review list. Check clipping, banding, halos, texture changes and possible skin shifts on the image. Scopes use a preview-sized sample. The histogram has 4,096 bins. Mask checks use the processing grid. `outputChecks` inspects actual encoded bit depth and profile information for PNG, TIFF and JPEG.
