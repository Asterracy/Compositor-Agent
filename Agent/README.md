# Headless RAW recipes for Compositor

Windows x64 users can follow the [native build, install and capability matrix](../docs/windows.md). The CLI and stdio server are shared.

For the self-contained release see [installation](../docs/installation.md). This developer guide builds the original Swift renderer from Compositor v1.5.3. It was developed with Codex. The part most useful to current upstream may be the RAW path. It runs without a window or interactive develop sheet. Current Compositor already has an [editor-integrated MCP bridge](https://github.com/robbietilton/Compositor/blob/main/docs/mcp.md). This branch predates that integration in its choice of base and does not target the current project format.

## Try a draft and replay

Tested on Apple Silicon with macOS 27.2, Swift 6.4.2, the macOS 26.5 SDK and Python 3.9. Set COMPOSITOR_SDK to the SDK directory for a different installation. Use one of your own supported RAW files, in a trusted local workspace. The CLI uses the permissions of the calling process. It doesn't install or launch Compositor.app.

```sh
Agent/build.sh
Agent/cli.py doctor
Agent/cli.py proxy - draft <<'JSON'
{"input":"photo.NEF","preview":1200,"raw":{"exposure":0.1},
 "steps":[{"op":"camera","highlights":-19,"shadows":8,"vibrance":5}],
 "exports":["jpg","comp"]}
JSON
Agent/cli.py run draft/recipe.json final
```

Inspect draft/preview.png and draft/report.json. The saved recipe retains full-size coordinates, input path and export options. Running it decodes the original again. Keep the source unchanged and avoid publishing generated recipes containing private paths. Outputs must be fresh directories. The CLI stages each job locally and uses an exclusive rename to publish it.

## Mac photography extension

The [photo guide](../docs/photo.md) covers the opt-in JSON graph. `Entry.swift` dispatches it to `PhotoJob.swift`, which owns color transforms, previews and output checks. `PhotoGraph.swift` resolves revisions, node dependencies, buffer lifetimes and bounded local caches. `PhotoFilter.swift` routes the supported filters. `Photo/Photo.h` is the shared C ABI for synchronous native kernels. Each CPImage borrows a contiguous top-first premultiplied RGBA float32 buffer in extended linear Display P3. The native code must never retain its pointer. Geometry, file and Vision masks can use raster masks even when the underlying image stays float.

On a Mac with the test dependencies from Agent/Windows/test-requirements.txt, build the engine, then run the following from the repository root.

```sh
bash Agent/Tests/kernels.sh
bash Agent/Tests/sensor.sh
python3 Agent/Tests/test_photo.py
python3 Agent/test_raw.py /path/to/your.NEF --photo
```

The last command is optional. It reads an existing supported RAW locally and runs a draft, a full preview and a replay with file checks. Keep production images, output directories and reports out of source control. The portable suite runs the other three commands on synthetic inputs. Linux can run the C++17 kernel and sensor tests with zlib, OpenSSL development headers and NumPy. For a native sanitizer pass use `CXX=clang++ bash Agent/Tests/kernels.sh -fsanitize=address,undefined`. The [optional portrait comparison](Tests/portrait.py) uses a separately provided model and LiteRT. Its fixtures check inference parity. Segmentation accuracy on people requires visual review.

## Code map

- [Document.swift](Document.swift) reads the camera defaults and calls the existing RawImporter with a size limit for draft development. Full development requests 16-bit pixels. The draft is an approximation, particularly for highlights, sharpening and noise.
- [Review.swift](Review.swift) maps supported coordinates and radii to the draft. Layout operations outside that subset require preview, which renders at full size before downsampling.
- [cli.py](cli.py) keeps the original recipe for replay. proxy-variants compares recipes and proxy-batch handles multiple RAWs. See [the parameter reference](schema.json).
- [Selections.swift](Selections.swift) uses Vision, overlapping face detection and approximate skin and daylight sky masks. Always inspect the masks. A count check can catch missing faces, but cannot establish identity.
- [Entry.swift](Entry.swift) writes reports, thumbnails and exports. Diagnostic thresholds are review hints. Camera and most raster edits create 8-bit composites by default. The optional camera deep mode uses Compositor’s interpolated 16-bit path.
- [server.py](server.py) is an optional stdio adapter for trusted local clients. No server is required for the CLI. The workspace path checks are not a security sandbox.

The branch retains v1.5.3 manifest version 14. Use copies of test projects. Later releases can have newer formats and features.

## Reproduce the checks

```sh
python3 Agent/test.py
python3 Agent/test_raw.py /path/to/your.NEF
uv run --with mcp==1.30.0 Agent/test_mcp.py
```

For a pixel comparison, clone a clean v1.5.3 checkout and compile the separate reference executable.

```sh
git clone --depth 1 --branch v1.5.3 https://github.com/robbietilton/Compositor.git ../stock-153
mkdir ../reference-bin
Agent/Reference/build.sh ../stock-153 ../reference-bin
python3 Agent/Reference/compare.py ../reference-bin/stock
```

[Recorded results](Reference/results.json) cover 13 direct operation comparisons and 52 project round trips. The reference uses the upstream renderer with a separate test entry point. The check compares decoded premultiplied RGBA8 samples, and does not cover every parameter or 16-bit/HDR accuracy. The project checks exercise reload and rendering of saved layers. Baked operations are independently checked only by the direct tests.

On three 8256 × 5504 Nikon Z8 NEFs, the 1200 px draft took 1.05 s on average versus 3.59 s for full development followed by downsampling. Both paths used the same three Camera Raw controls as test_raw.py, with no final export in the timed comparison. One run per file per mode on one Mac. For a separate full-size layered project, the upstream reference and this branch produced identical decoded RGBA8 pixels. No photos, build products or private workspaces are included in the changes.
