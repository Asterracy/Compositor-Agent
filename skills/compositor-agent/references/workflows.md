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

## Mac float photo mode

Check that capabilities.photo lists the required filters. The tagged 2.0 Beta 1 predates this development extension. Use the installed schema for exact options. Float camera supports a subset of document controls. Unsupported fields are errors. Start with a small local adjustment and request the selection and scopes.

```json
{"input":"original.NEF","photo":{"output":"displayP3","proof":"sRGB"},
 "steps":[{"id":"lift","op":"exposure","exposure":0.25,
           "mask":{"kind":"luminanceRange","range":[0.15,0.55],"smoothness":0.12}}],
 "masks":["lift"],"scopes":["waveform","vectorscope","gamut"],"exports":["tiff16"]}
```

Use proxy for supported RAW development, preview for other inputs or geometry changes. Check asShot.aiDenoise.domain when requested. Direct NEF uses Apple demosaicing before linear RGB noise reduction. Require a compatible Bayer DNG for joint reconstruction. Do not fetch models or move originals without consent. Review face counts, fine edges and named masks. For an HDR master render exr before toneMap. Ordinary comp exports in this mode are single sRGB snapshots. Keep recipe.json and inputs for editable replays.

For series, add a match node with references as an array of path objects. Run batch on a template with photo and no input. Review consistency.json and compare.png. Save the per-image matched.json for tuning the fixed plan independently of the reference files. Check quality.flags, outputChecks, all warnings and a few 100% regions.

## Review and recovery

Check before and after at equal sample sizes. Look at quality.flags, clipping, channel loss, edge change and mask coverage. Inspect highlights and dark detail using final-grid regions. Reduce exposure or contrast for new clipping. Compare the full image and 100% detail before aggressive sharpening. Flags are review hints.

On errors read error and zero-based step or job. Fix a single field and retry in a fresh directory. Use unique layer names or IDs. Inspect asShot before WB, noise or recovery. Windows uses LibRaw and SDR. No Vision, boost, lens correction or highlight recovery in RAW development. Use an approved polygon or mask file for people, faces and objects. Review sky estimates. Apple RAW support varies by OS. When the input cannot be decoded, request a supported TIFF from the user. Do not silently remove requested adjustments. If project import fails, preserve the original and ask for a compatible v14 or flattened copy.
