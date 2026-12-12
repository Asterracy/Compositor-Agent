# Windows x64 console renderer

The engine is a native C++20 executable for Windows x64. The shared Python CLI owns paths, staging, batch jobs, variants, reports and replay. The optional MCP server calls that same CLI. No editor process, desktop session, GPU, external service or API key is needed. The Qt offscreen plugin provides image and font services. The macOS Swift build remains separate.

## Use the tested package

Download the **compositor-windows-x64** artifact from a successful branch or manual **Windows headless** workflow. Unzip the artifact, then expand `Compositor-Agent-x64.zip` into a fresh folder and keep `Sources.zip` for license compliance. CI artifacts expire after seven days. There is no release installer. Install 64-bit Python 3.12 first. Run these commands from the extracted runtime directory in PowerShell 7.

```powershell
python .\cli.py doctor
python .\cli.py schema
'{"canvas":{"width":480,"height":320},"steps":[{"op":"shape","color":"#447799"},{"op":"camera","exposure":0.5}],"exports":["png","jpg","comp"]}' | python .\cli.py run - demo
python .\cli.py inspect demo\result.png
python .\cli.py layers demo\result.comp
python .\cli.py validate demo\recipe.json
python .\cli.py preview demo\recipe.json review
```

Use UTF-8 JSON. Relative paths in files resolve against the recipe's directory. The CLI saves absolute paths in recipe.json. Keep job output private. Only use trusted local images and recipes. Each output must be a **new** directory under an existing parent, outside any .comp. Staging is beside the destination. Windows uses MoveFileExW without replacement via os.rename. The CLI removes failed staging on handled errors and interruption. A forced process kill or power failure can leave an unpublished .compositor-* folder.

For RAW, put an original that LibRaw supports beside the CLI and adapt the input name. Keep it unchanged through replay.

```powershell
python .\cli.py inspect photo.NEF
'{"input":"photo.NEF","preview":1200,"raw":{"exposure":0.1},"steps":[{"op":"camera","highlights":-19,"shadows":8,"vibrance":5}],"exports":["png16","jpg","comp"]}' | python .\cli.py proxy - draft
python .\cli.py run draft\recipe.json final
'{"steps":[{"op":"camera","exposure":0.2}],"exports":["jpg"]}' | python .\cli.py batch - set1 demo\result.png demo\result.jpg
'{"input":"demo/result.png","variants":{"plain":[],"bright":[{"op":"exposure","exposure":0.5}]},"exports":[]}' | python .\cli.py variants - variations
```

Use proxy-batch and proxy-variants for the equivalent RAW draft commands. Inspect compare.png for groups of up to 20. Each numbered subdirectory has a replay recipe. One failed job aborts publication of the entire group. For MCP install `python -m pip install mcp==1.30.0` during setup. Configure the client's command as the absolute Python executable and its arguments as the absolute server.py path and an existing dedicated workspace. Use only project-relative paths in MCP requests. Confinement checks are for trusted local clients. They are not an OS sandbox.

## Rebuild and verify

Run from the repository root with Git, Python 3.12, CMake 3.24 or newer, 7-Zip on PATH and Visual Studio 2022 Desktop development with C++ and a Windows SDK. Setup fetches fixed Git commits, checks the working copies for changes and verifies SHA-256 before extracting the two official Qt archives. Packaging additionally fetches matching Qt sources to collect notices. Network access is only needed during setup and initial packaging. Use a short checkout path and fresh package and test directories.

```powershell
$ErrorActionPreference = "Stop"
$PSNativeCommandUseErrorActionPreference = $true
python Agent/Windows/setup.py
cmake -S Agent/Windows -B build/native -G "Visual Studio 17 2022" -A x64
cmake --build build/native --config Release --parallel 4
python Agent/Windows/package.py build/package
$stage = Join-Path $env:TEMP ("Compositor Agent " + [guid]::NewGuid())
Expand-Archive build/package/Compositor-Agent-x64.zip $stage
python -m pip install --require-hashes --only-binary=:all: -r Agent/Windows/test-requirements.txt
python Agent/Windows/test_engine.py "$stage/cli.py"
python Agent/test.py "$stage/cli.py"
python Agent/test_mcp.py "$stage/server.py"
```

For iterative use, `cmake --install build/native --config Release --prefix bin` stages a local build. Run `python Agent/cli.py doctor` or `python Agent/test_raw.py path/to/your.NEF`. To generate a camera-free fixture run `python Agent/Windows/fixture.py build/ramp.dng`. The fixture writer refuses existing targets. Packaging produces sorted, fixed-time ZIP entries, prints sizes and hashes, includes app-local MSVC libraries, Qt DLLs and plugins, license texts, Qt component notices and source archives. Compiler, SDK and runner updates can change binary hashes. See Agent/Windows/NOTICES.md.

For Linux x64 CPU comparisons use GCC 14, Ninja, CMake, Python 3.12 and aqtinstall 3.3.0. The test SDK stays in the build directory.

```sh
python Agent/Windows/setup.py
aqt install-qt linux desktop 6.8.3 linux_gcc_64 -m qtimageformats --archives qtbase icu qtimageformats -O build/qt
cmake -S Agent/Windows -B build/linux -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/linux --parallel 4
cmake --install build/linux --prefix build/stage
python -m pip install -r Agent/Windows/test-requirements.in
python Agent/Windows/test_engine.py build/stage/cli.py
python Agent/test.py build/stage/cli.py
python Agent/test_mcp.py build/stage/server.py
```

The Linux harness replaces Windows UUID generation, CPU feature detection and thread pools. It runs serially with GPU and interactive vector-selection entry points unavailable. It exercises real render kernels and codecs. Keep the SDK installed for Linux tests.

## Integration and limits

The source pin is Cengokill/CompositorWindows 95f2e8839686c3be665c7c5b763401b6cecb8653. CMake selects document, software stack, effects, camera, layer, retouch and geometry modules and the pinned LibRaw build list. The desktop build also requires Widgets, unrelated locked codecs, inference models and a newer project format. This target uses its own v14 adapter. The local PatchMatch and screen kernels are compiled with serial row bands in build-local copies. The Mac files stay intact.

The engine reads one UTF-8 JSON object on stdin, writes one JSON reply on stdout and exits nonzero on errors. The mode is inspect, validate, layers or run in the private _mode field. Only run writes files, in an empty staging directory. The public recipe stays at version 2. Unknown options and out-of-range controls fail. Native limits include 8 MiB recipe input, 256 steps, 32 items per region/source/mask list, 30,000 px per side and 100 MP per image or canvas. v14 imports allow 4 MiB of metadata, 512 MiB per asset and 100 MP each for aggregate images and masks. Budget extra RAM for full-resolution layers, intermediate buffers and reload verification.

### Capability matrix

| Recipe keys | Windows behavior |
| --- | --- |
| input, canvas, place | PNG, JPEG, TIFF, recognized RAW extensions and v14 .comp input. PSD/PSB reads only a merged 3-channel 8-bit RGB composite, raw or PackBits. No layer import, CMYK, SVG or EXR input. |
| shape, text | Rasterized rectangle, ellipse, line and text. Retain basic style metadata. No squircle smoothing, custom leading or per-character runs. Font substitution and Qt metrics can shift text. |
| group, set, move, select, remove, replace | Unique names or UUIDs, sibling moves, adjustment replacement, transforms, clipping, visibility, opacity and all 24 blend modes. Invalid dependencies fail. |
| duplicate, wrap, ungroup, merge, copyMask, toggleMaskLink | Operate on native layers. Merge eligibility follows the pinned layer library. |
| crop, resize, turn, flip, trim | Crop keeps source layers. Resize resamples and rasterizes. Turn is a quarter rotation. Trim uses per-channel tolerance. |
| stamp, camera, autoLevels | Composite copies, pinned Camera Raw controls including mixer, grading, optics, geometry, calibration and curves, plus native histogram levels. Deep camera rejects spatial controls requiring 8-bit data. |
| heal, brush, clone, spot, erase, blurBrush, liquify, smudge, gradientFill, distort | PatchMatch fill, CPU brush and retouch sessions, linear or radial gradient and projective warp. Use stamp before direct edits of transformed, live or 16-bit layers. |
| progressiveBlur, vignette, bloom, tonalContrast, lens, dither, scanlines | Baked 8-bit CPU filters. ASCII glyphs depend on installed fonts. Sampling, blur and glow can differ from Core Image. |
| exposure, hsl, levels, curves, gradient, grain, invert, blur, motion, noise | Live adjustment layers. Channel and curve constraints follow the native parser. Noise and grain accept unsigned 32-bit seeds. |
| balance, bw | Native approximations with different luminance and channel mixing. Explicit preserveLuminosity false and B&W tint are unsupported. |
| effects | Shadow, innerShadow, overlay, innerGlow, outerGlow and opaque outside stroke up to 24 px. The native blur sampler caps shadow and glow radii at 12 px. No hidden effects. |
| mask, masks, sources | Ellipse, rect, polygon, file, clear, wand, colorRange and estimated sky. Combine via replace, union, intersect or subtract. Feather uses box passes. Sky uses top-connected blue or neutral candidates. Review masks, especially around clouds and reflections. |
| person, face, skin, object, subject | Unavailable. Requests fail explicitly. No faceChecks or synthetic fallback masks. |
| preview, before, assess, regions, quality | Sampled sRGB histogram, edge, clipping and shadow diagnostics. Thresholds match Review.swift. Pixel regions use the final grid. JPEG is flattened on white. |
| exports | comp, png, jpg, png16, tiff, tiff16, pdf and exr. PDF is rasterized. EXR is uncompressed linear premultiplied HALF from SDR, with no recovered highlights. |
| .comp | sRGB v14 PNG layers, masks, guides, transforms, live adjustments and basic styles. Strict UUID-derived paths, no external assets. Older versions, newer extensions, HDR layers and rich text are unsupported. Metadata mode checks image headers without decoding pixels. |

### RAW and precision

LibRaw 0.22.2 uses camera WB, fixed brightness, sRGB primaries, linear exposure and the pinned sRGB transfer function. Manual WB uses an estimated camera matrix when available, 2000–12000 K and tint ±150. Exposure is ±5 EV. Noise reduction maps 0–1 to the LibRaw wavelet threshold 0–2500. RAW boost, lens correction and highlight recovery are unavailable. Inspect asShot before editing. A filename extension alone cannot guarantee a supported sensor or compression variant.

For a CFA source at least twice the requested long edge, proxy requests LibRaw half_size before unpack, verifies the oriented decoded dimensions and reduces further as needed. The sensor buffer can still be full size. Non-CFA and smaller sources use full development. Unsupported coordinate mappings fail. The report adds proxy.decode, proxy.decoded, rawDecodeMs and peakWorkingSetBytes. Peak memory covers the engine process, including output work. Proxy accepts a fixed grid of 256–4096 px, scales supported strokes and masks, and skips final exports, source dumps and regions. The saved recipe keeps original coordinates and export options. Use preview for layout changes and run for original-resolution replay.

Embedded profiles recognized by Qt are converted to sRGB. Untagged images are treated as sRGB. The raster stack is premultiplied RGBA8. Integer deep layers retain 16-bit data. Deep composites pass through half precision and 8-bit edits retain only their original precision. No end-to-end HDR or color matching with Apple RAW is claimed. Exact opaque PNG identity is required. JPEG flat-field tests allow one code value for quantization. Linear EXR uses an absolute 0.001 tolerance for HALF conversion. Real-camera NEF and Mac-to-Windows project comparisons need separate evidence.

## Verification notes

The branch workflow builds an x64 Release console program, expands the runtime ZIP outside the build tree, and runs the native and shared tests there. The real MCP client discovers three tools over stdio, requests the schema, renders an image, reads a saved project and checks workspace refusal. PRs run these Windows checks with read-only permissions. On branch pushes and manual runs, the workflow also transfers a synthetic v14 project from Windows to the original Swift renderer and back to a clean Windows runner. Each leg checks layer IDs, the active adjustment, a Unicode layer name, 50% mask coverage and all 3,072 decoded RGBA pixels. The temporary project artifacts contain only manifest and image data.

All image inputs in CI are generated. The synthetic DNG is an uncompressed 1024 × 768 Bayer ramp, with a second orientation for replay. Tests require a 384 × 512 intermediate after a quarter turn, a 192 × 256 draft, and original 768 × 1024 replay at 16 bits. They also check the full-decode fallback for an 800 px request. A painted stamp must line up at both scales. Use a named stamp for direct RAW retouching, since full replay restores the 16-bit base. A separate one-row test round-trips the integer samples 123, 124, 58000 and 45678 through PNG16 and v14 to uncompressed TIFF16. Blend tests check serialization of all 24 names, not visual parity for every mode.

The four competing CLI processes and failed batch exercise real writes. Two orchestration tests inject a KeyboardInterrupt and a competing empty directory between preflight and rename. They exercise cleanup and exclusive publication without simulating the renderer. They do not model a power loss. Production image quality, arbitrary project compatibility, real-camera NEF variants and OS service-account deployment need separate testing.

### Measured Windows build

The [Windows x64 job for f62942b](https://github.com/Asterracy/Compositor-Agent/actions/runs/48989507320/job/150680554027) passed 11 native tests, 15 shared tests, MCP stdio and the synthetic project writer on Windows Server 2022. The MSVC Release engine was 2,493,952 bytes. The extracted directory occupied 37,500,054 bytes in files including notices, with a 10,789,513-byte runtime ZIP and a separate 102,657,546-byte source ZIP. Python, optional MCP packages and test dependencies are extra.

| Synthetic DNG, single run | RAW open through conversion and scaling | Engine peak working set |
| --- | ---: | ---: |
| Half-size draft | 17.42 ms | 18,604,032 bytes |
| Full replay | 86.06 ms | 39,530,496 bytes |

These are per-process observations. Timings exclude Python startup and exports. Peak memory includes the engine's output work. Sensor type, scene size and runner load affect both measurements.

On the portable Linux CPU build, all 13 native tests, all 15 shared tests and the MCP client passed. An additional synthetic 4096 × 3072 DNG with a Unicode filename passed Agent/test_raw.py with a 900 × 1200 proxy and 3072 × 4096 preview and replay grids. The test checked the source hash and the presence of a final JPEG only for replay.
