# FAQ

**Do I need Photoshop, Compositor.app, a GPU or a cloud account?**

The CLI runs locally without a desktop editor or model account. Windows uses the CPU. Apple system image and Vision frameworks can use hardware acceleration. Your choice of agent can require a network connection.

**Can I use this offline?**

Yes, after the files and any optional Python dependencies are installed. Use the local asset option in the [installer guide](installation.md). An MCP client can still forward results elsewhere.

**What if the OS blocks the program?**

This beta has no distributor signature or Apple notarization. Respect system security settings. Check the release source and digest. Use the source build if allowed or ask your administrator. Do not disable protections.

**Why won't it overwrite my export?**

Each job needs a new directory under an existing parent. Choose a fresh name. Keep the original read-only if desired. A failed batch leaves no completed group. Check the zero-based job and step.

**Why did my RAW fail or look different?**

Run inspect. Sensor support, compression, white balance and color processing vary by decoder. Only use RAW options offered by the platform and asShot. For unsupported cameras use a trusted TIFF conversion. Request png16 or tiff16 for integer deep output and avoid 8-bit intermediate edits when precision is essential.

**Can Windows detect faces or preserve every Mac project?**

No. Use a reviewed grayscale mask or a polygon. Preserve an untouched project and a flattened derivative. Check [platform differences](platforms.md).

**Where are my edits?**

In the fresh directory you chose. Review preview.png and report.json. Use recipe.json for replay with the same sources. The installation directory belongs to the program. Avoid saving anything there.
