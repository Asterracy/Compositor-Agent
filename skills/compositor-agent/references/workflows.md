# Recipe workflow

In these argument examples C stands for the absolute executable. Use an argument vector or quote paths in the host shell. Use a fresh name for each result. Replace INPUT with a trusted local path. Keep the original and referenced masks available through replay.

## RAW and a local edit

Run C inspect INPUT first. Use its orientation-corrected dimensions. Example for a 4000 × 3000 image

```json
{"input":"photo.dng","raw":{"exposure":0.15},"preview":1200,"before":true,
 "steps":[{"op":"camera","highlights":-18,"shadows":10,"vibrance":5},
          {"op":"exposure","name":"Lift","exposure":0.25,
           "mask":{"kind":"ellipse","x":900,"y":600,"width":1800,"height":1500,"feather":120}}],
 "masks":["Lift"],"exports":["comp","png16","jpg"]}
```

Use C proxy edit.json draft, check selection-0.png, then C run draft/recipe.json final. Specify coordinates in original pixels. Draft long edge is 256–4096. Geometry changes, layout, unsupported effects and non-RAW input use preview instead. Proxy defers regions and source dumps. For JPEG or TIFF drop raw and change input. Use mask kind file with a path to a grayscale white-reveals mask or polygon with points. For destructive pixel tools create a stamp with a unique name and set target to that stamp. Keep a comp export to retain layers.

## Batch and variants

Save this input-free template

```json
{"steps":[{"op":"camera","highlights":-18,"shadows":10,"vibrance":6}],"exports":["jpg"]}
```

C batch batch.json delivery a.jpg b.jpg applies it to both photos. C proxy-batch batch.json drafts a.dng b.dng previews a RAW set. Check index.json and compare.png (up to 20 items). Replay a chosen numbered recipe. For a single photo compare treatments with C variants variants.json choices, or proxy-variants for RAW.

```json
{"input":"photo.jpg","exports":["jpg"],"variants":{"base":[],"warm":[{"op":"camera","temperature":6}],"mono":[{"op":"bw"}]}}
```

## Review and recovery

Check before and after at equal sample sizes. Look at quality.flags, clipping, channel loss, edge change and mask coverage. Inspect highlights and dark detail using final-grid regions. Reduce exposure or contrast for new clipping. Compare the full image and 100% detail before aggressive sharpening. Flags are review hints.

On errors read error and zero-based step or job. Fix a single field and retry in a fresh directory. Use unique layer names or IDs. Inspect asShot before WB, noise or recovery. Windows uses LibRaw and SDR. No Vision, boost, lens correction or highlight recovery in RAW development. Use an approved polygon or mask file for people, faces and objects. Review sky estimates. Apple RAW support varies by OS. When the input cannot be decoded, request a supported TIFF from the user. Do not silently remove requested adjustments. If project import fails, preserve the original and ask for a compatible v14 or flattened copy.
