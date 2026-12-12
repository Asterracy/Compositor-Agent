# Platform comparison

Use `compositor capabilities` on the installed machine for the current protocol. Use `validate` on the intended image before an expensive edit. Support for an operation does not imply every option or camera is supported.

| Area | macOS 26+ arm64 | Windows x64 |
| --- | --- | --- |
| Native renderer | Original Swift engine, Core Image and Vision | C++20 CPU, Qt offscreen and selected CompositorWindows modules |
| Automation | Recipe v2, CLI and optional MCP | Same names and protocol |
| Image input | ImageIO formats, supported PSD/PSB, SVG, HDR and RAW | PNG/JPEG/TIFF, merged RGB8 raw or PackBits PSD/PSB, LibRaw camera formats |
| RAW | Apple decoder, OS-dependent support, 1000–50000 K, tint ±200, boost | LibRaw, 2000–12000 K, tint ±150 where WB is available. No boost, lens correction or highlight recovery |
| Draft | Apple RAW draft and downsampling | Half-size CFA development when supported, reported full fallback otherwise |
| Masks | Geometry, file, wand, color range, estimated sky and Vision-based selections | Geometry, file, wand, color range and estimated sky. Use a reviewed grayscale file or polygon for people, faces, skin, foreground and objects |
| Text and styling | Native fonts, live Mac metadata and effects | Font substitution, no custom leading or smoothed shapes, limited effects and stroke |
| Color and precision | Apple color management, deep paths, supported HDR sources | sRGB SDR, untagged assumed sRGB, 8-bit premultiplied stack, 16-bit integer layers, half-precision deep composites |
| Exports | comp, jpg, png, png16, tiff, tiff16, pdf, exr | Same names. Raster PDF and uncompressed linear HALF EXR from SDR |
| Projects | Reads versions 1–14, writes 14 | v14 sRGB subset with PNG assets. No HDR assets, rich text or newer project extensions |
| Retouch | Native kernels | CPU brush, clone, repair, distortion and filter implementations. Sampling and noise can differ |

Both platforms create 8-bit stamps and most baked effects. Use a named stamp before painting on a deep source. A 16-bit export cannot restore precision lost in an earlier step. JPEG flattens transparency onto white. RAW orientation, color, highlight recovery and supported camera compression can differ. Compare previews on the target machine. Keep a flattened PNG or TIFF alongside editable projects. The exchange suite checks an editable masked invert, not arbitrary documents. See the detailed [Windows operation matrix](windows.md).

## Test scope

Release checks use generated PNGs and an uncompressed synthetic Bayer DNG. They cover a subset of real codecs and one controlled v14 exchange. Independent camera NEF parity, all blend modes' appearance, a physical user desktop's security prompts and every OS update remain outside this test. The existing Mac prototype measurements in Agent/README.md are historical. No production images enter CI.
