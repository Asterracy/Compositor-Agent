"""Integration checks against an installed native renderer. Synthetic inputs only."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from PIL import Image

cli = Path(sys.argv.pop(1)).resolve()
engine = cli.with_name("engine.exe" if sys.platform == "win32" else "engine")


def call(*args, recipe=None, fail=False):
    p = subprocess.run([sys.executable, "-I", cli, *args], encoding="utf-8",
                       input=json.dumps(recipe, ensure_ascii=False) if recipe is not None else None,
                       capture_output=True, timeout=120)
    assert p.stdout, (p.returncode, p.stderr)
    data = json.loads(p.stdout)
    assert (p.returncode != 0) == fail and data.get("ok", True) != fail, (data, p.stderr)
    return data


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


class Native(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name).resolve()
        self.source = self.root / "照片 空格 & %.png"
        Image.new("RGB", (64, 48), (68, 102, 136)).save(self.source)
        self.spec = dict(input=str(self.source), exports=["png", "jpg", "png16"])
        self.output = self.root / "中文 结果"

    def test_pixels(self):
        original = digest(self.source)
        self.assertTrue(call("doctor")["cameraRaw"])
        self.assertEqual(call("schema")["version"], 2)
        call("validate", "-", recipe=self.spec)
        call("run", "-", self.output, recipe=self.spec)
        with Image.open(self.output / "result.png") as out:
            self.assertEqual(out.convert("RGB").tobytes(), bytes([68, 102, 136]) * 64 * 48)
        self.assertEqual(call("inspect", self.output / "result-16.png")["layers"][0]["bits"], 16)
        self.assertEqual(call("inspect", self.output / "result.jpg")["width"], 64)
        self.assertEqual(json.loads((self.output / "recipe.json").read_text("utf-8")), self.spec)
        self.assertEqual(original, digest(self.source))

    def test_deep_identity(self):
        import numpy as np
        # Adjacent 16-bit values collapse to one code in an 8-bit intermediate.
        values = [123, 124, 58000, 45678]
        Image.fromarray(np.array([values], dtype=np.uint16)).save(self.source)
        spec = dict(input=str(self.source), exports=["comp", "png16"])
        call("run", "-", self.output, recipe=spec)
        for name in ("result.comp", "result-16.png"):
            destination = self.root / ("check-" + name.replace(".", "-"))
            call("run", "-", destination, recipe=dict(input=str(self.output / name), exports=["tiff16"]))
            file = destination / "result-16.tiff"
            with Image.open(file) as image:
                self.assertEqual(image.tag_v2[259], 1)  # one uncompressed RGBA strip
                offset, = image.tag_v2[273]
                self.assertEqual(image.tag_v2[258], (16,) * 4)
            data = file.read_bytes()
            dtype = "<u2" if data[:2] == b"II" else ">u2"
            decoded = np.frombuffer(data, dtype=dtype, count=16, offset=offset)
            self.assertEqual(decoded.reshape(4, 4).tolist(), [[v, v, v, 65535] for v in values])

    def test_place_and_blends(self):
        blends = call("schema")["layerOptions"]["blend"]
        spec = dict(canvas=dict(width=64, height=48), exports=["comp", "png"],
                    steps=[dict(op="place", path=str(self.source), name=mode, blend=mode,
                                visible=mode == "Normal") for mode in blends])
        call("run", "-", self.output, recipe=spec)
        layers = call("layers", self.output / "result.comp")["layers"]
        self.assertEqual([layer["blend"] for layer in layers], blends)
        with Image.open(self.output / "result.png") as image:
            self.assertEqual(image.convert("RGB").tobytes(), bytes([68, 102, 136]) * 64 * 48)

    def test_camera(self):
        spec = dict(canvas=dict(width=48, height=32), before=True, preview=12, exports=["png", "jpg"],
                    steps=[dict(op="shape", color="#888888"), dict(op="camera", exposure=.5),
                           dict(op="crop", width=32, height=16), dict(op="resize", width=24, height=12)])
        result = call("run", "-", self.output, recipe=spec)
        self.assertEqual(result["before"]["visiblePixels"], 0)
        self.assertEqual(result["stats"]["sampleSize"], [12, 6])
        for file in ("result.jpg", "result.png"):
            with Image.open(self.output / file) as img:
                self.assertEqual(img.size, (24, 12))
                for c in img.getpixel((10, 5))[:3]:
                    self.assertLessEqual(abs(c - 159), 1 if file.endswith("jpg") else 0)
        out = self.root / "preview"
        call("preview", self.output / "recipe.json", out)
        self.assertFalse((out / "result.png").exists())
        self.assertEqual(digest(out / "preview.png"), digest(self.output / "preview.png"))

    def test_errors(self):
        for bad in ('{', '{"canvas":{"width":3,"width":2,"height":1}}'):
            p = subprocess.run([engine], input=bad, capture_output=True, encoding="utf-8")
            self.assertNotEqual(p.returncode, 0)
            self.assertFalse(json.loads(p.stdout)["ok"])
        for step in (dict(op="bogus"), dict(op="camera", sharpen=151),
                     dict(op="shape", width=True), dict(op="camera", typo=1)):
            error = call("run", "-", self.output, recipe=dict(self.spec, steps=[step]), fail=True)
            self.assertEqual(error["step"], 0)
        call("run", "-", self.output, recipe=dict(self.spec, regions=[[0, 0, 65, 2]]), fail=True)
        self.assertFalse(self.output.exists())
        self.assertFalse(list(self.root.glob(".compositor-*")))

    def test_raw(self):
        from fixture import dng
        source = self.root / "灰 阶.dng"
        dng(source)
        before = digest(source)
        spec = dict(input=str(source), preview=256, exports=["png16"], raw={"exposure": 0.25})
        proxy = call("proxy", "-", self.output, recipe=spec)
        self.assertEqual(proxy["proxy"], dict(original=[768, 1024], draft=[192, 256],
                                             decoded=[384, 512], decode="half_size"))
        self.assertFalse((self.output / "result-16.png").exists())
        self.assertEqual(json.loads((self.output / "recipe.json").read_text("utf-8")), spec)
        out = self.root / "replay"
        full = call("run", self.output / "recipe.json", out)
        self.assertEqual(full["layers"][0]["pixels"], [768, 1024])
        self.assertEqual(full["layers"][0]["bits"], 16)
        self.assertEqual((out / "result-16.png").read_bytes()[24], 16)
        with Image.open(out / "result-16.png") as img:
            self.assertGreater(img.getpixel((100, 900))[1], img.getpixel((100, 100))[1] + 50)
        fallback = call("proxy", "-", self.root / "large", recipe=dict(spec, preview=800))
        self.assertEqual(fallback["proxy"]["decode"], "full")
        call("proxy", "-", self.root / "bad", recipe=dict(spec, steps=[dict(op="resize", width=4, height=4)]), fail=True)
        paint = dict(op="brush", points=[[128, 256]], diameter=64, hardness=1, color="#ff0000")
        call("proxy", "-", self.root / "base", recipe=dict(spec, steps=[dict(paint, target="Base")]), fail=True)
        saved = dict(spec, steps=[dict(op="stamp", name="Editable"), dict(paint, target="Editable")],
                     exports=["png"], preview=256)
        path = self.root / "stroke"
        call("proxy", "-", path, recipe=saved)
        replay = self.root / "painted"
        call("run", path / "recipe.json", replay)
        for file, xy in [(path / "preview.png", (32, 64)), (replay / "result.png", (128, 256))]:
            with Image.open(file) as image:
                self.assertEqual(image.getpixel(xy)[:3], (255, 0, 0))
        self.assertEqual(digest(source), before)
        print("LibRaw milliseconds (half/full)", proxy["rawDecodeMs"], full["rawDecodeMs"])
        print("Engine peak working set bytes (proxy/replay)", proxy["peakWorkingSetBytes"], full["peakWorkingSetBytes"])

    def test_raw_replay_mask_and_groups(self):
        from fixture import dng
        source = self.root / "色温.dng"
        dng(source, orientation=1)
        mask = dict(kind="rect", x=256, y=0, width=512, height=768)
        spec = dict(input=str(source), raw=dict(temperature=5100, tint=10, noiseReduction=0.01),
                    steps=[dict(op="exposure", name="test", exposure=-1, mask=mask)],
                    exports=["png"], masks=["test"], preview=256)
        draft = call("proxy", "-", self.output, recipe=spec)
        self.assertTrue(draft["asShot"]["supportsWhiteBalance"])
        full = call("run", self.output / "recipe.json", self.root / "replay")
        for result, size in [(draft, 256), (full, 1024)]:
            self.assertEqual(result["width"], size)
            self.assertAlmostEqual(result["selections"][0]["coverage"], .5)
            self.assertEqual(result["selections"][0]["width"], size)
        for mode in ("proxy-batch", "proxy-variants"):
            args = [mode, "-", self.root / mode]
            template = spec.copy()
            if mode == "proxy-batch":
                template.pop("input")
                args.extend([source, source])
            else:
                template["variants"] = dict(base=[], light=[dict(op="camera", exposure=.5)])
            data = call(*args, recipe=template)
            self.assertEqual(len(data["jobs"]), 2)
            self.assertTrue((self.root / mode / "compare.png").is_file())
            self.assertFalse((self.root / mode / "001/result.png").exists())

    def test_filters_and_styles(self):
        source = Image.new("RGB", (64, 48), (0, 0, 0))
        source.paste((255, 0, 0), (0, 0, 16, 48))
        source.save(self.source)
        steps = [dict(op="clone", points=[[40, 24]], diameter=10, hardness=1),
                 dict(op="distort", corners=[[0, 0], [64, 0], [62, 47], [0, 48]]),
                 dict(op="smudge", points=[[14, 20], [19, 23]]),
                 dict(op="liquify", points=[[14, 20], [19, 23]]),
                 dict(op="progressiveBlur", start=[0, 0], end=[32, 24]),
                 dict(op="lens", distortion=10), dict(op="tonalContrast"),
                 dict(op="vignette"), dict(op="bloom"), dict(op="dither"),
                 dict(op="scanlines", glow=12), dict(op="dither", style="ASCII")]
        steps[0]["from"] = [8, 24]
        call("run", "-", self.output, recipe=dict(self.spec, steps=steps, sources=["clone"], exports=["comp"]))
        with Image.open(self.output / "source-0.png") as clone:
            self.assertEqual(clone.getpixel((40, 24))[:3], (255, 0, 0))
        overlay = dict(op="set", target="Base", effects=dict(overlay=dict(color="#00FF00")),
                       mask=dict(kind="wand", at=[4, 10], tolerance=0))
        out = self.root / "overlay"
        r = call("run", "-", out, recipe=dict(input=str(self.source), steps=[overlay], masks=["Base"]))
        self.assertEqual(r["selections"][0]["coverage"], .25)
        self.assertEqual(call("inspect", out / "result.comp")["stats"]["meanRGB"], [0, 255, 0])

    def test_sky_and_select(self):
        scene = Image.new("RGB", (64, 48), "green")
        scene.paste((80, 150, 240), (0, 0, 64, 12))
        scene.paste((80, 150, 240), (0, 20, 64, 32))
        scene.save(self.source)
        spec = dict(self.spec, steps=[dict(op="invert", name="Sky", mask=dict(kind="sky")),
                                      dict(op="select", target="Base")], masks=["Sky"])
        result = call("run", "-", self.output, recipe=spec)
        self.assertEqual(result["active"], result["layers"][0]["id"])
        self.assertEqual(result["selections"][0]["coverage"], .25)
        with Image.open(self.output / "result.png") as out:
            self.assertEqual(out.getpixel((15, 21))[:3], (80, 150, 240))
            self.assertEqual(out.getpixel((15, 1))[:3], (175, 105, 15))
        Image.new("RGB", (64, 48), "green").save(self.source)
        call("run", "-", self.root / "no-sky", recipe=spec, fail=True)

    def test_formats(self):
        import OpenEXR
        spec = dict(self.spec, exports=["pdf", "exr", "tiff", "tiff16", "png16"])
        call("run", "-", self.output, recipe=spec)
        with OpenEXR.File(str(self.output / "result.exr")) as image:
            rgba = image.channels()["RGBA"].pixels
            self.assertEqual(rgba.shape, (48, 64, 4))
            self.assertAlmostEqual(float(rgba[0, 0, 0]), ((68 / 255 + .055) / 1.055) ** 2.4, delta=.001)
        with Image.open(self.output / "result-16.tiff") as out:
            self.assertEqual(tuple(out.tag_v2[258]), (16, 16, 16, 16))
        self.assertTrue((self.output / "result.pdf").read_bytes().startswith(b"%PDF-"))

    def test_invalid_project_and_cleanup(self):
        import runpy
        functions = runpy.run_path(str(cli))
        def interrupt(path):
            (path / "partial").write_bytes(b"partial")
            raise KeyboardInterrupt
        with self.assertRaises(KeyboardInterrupt):
            functions["publish"](self.output, interrupt)
        self.assertFalse(self.output.exists())
        self.assertFalse(list(self.root.glob(".compositor-*")))
        # A different writer creates an empty directory after preflight.
        # Even an empty destination must survive the exclusive rename.
        occupied = self.root / "occupied"
        def competing_writer(path):
            (path / "unpublished").write_bytes(b"partial")
            occupied.mkdir()
            return {}
        with self.assertRaises(OSError):
            functions["publish"](occupied, competing_writer)
        self.assertEqual(list(occupied.iterdir()), [])
        self.assertFalse(list(self.root.glob(".compositor-*")))
        broken = self.root / "bad.png"
        broken.write_bytes(b"not a PNG")
        failure = call("batch", "-", self.output, self.source, broken, recipe={}, fail=True)
        self.assertEqual(failure["job"], 1)
        self.assertFalse(self.output.exists())
        self.assertFalse(list(self.root.glob(".compositor-*")))
        call("run", "-", self.output, recipe=dict(input=str(self.source)))
        project = self.output / "result.comp"
        manifest = project / "manifest.json"
        doc = json.loads(manifest.read_bytes())
        doc["layers"][0]["shape"] = {"kind": "Rectangle", "red": 2, "green": 0, "blue": 0, "cornerRadius": 0}
        manifest.write_text(json.dumps(doc), encoding="utf-8")
        call("layers", project, fail=True)
        call("inspect", project, fail=True)
        del doc["layers"][0]["shape"]
        doc["layers"][0]["imageFile"] = "../../bad.png"
        manifest.write_text(json.dumps(doc), encoding="utf-8")
        call("layers", project, fail=True)
        call("inspect", project, fail=True)

    def test_strict_input(self):
        for invalid in [dict(op="clone", points=[[300, 20]]), dict(op="camera", autoBalance=True, tint=2),
                        dict(op="set", target="Base", mask=dict(kind="face", expected=1)),
                        dict(op="set", target="Base", mask=dict(kind="object", at=[5, 5]))]:
            call("run", "-", self.output, recipe=dict(self.spec, steps=[invalid]), fail=True)
        for extra in [dict(exports=["png", "png"]), dict(raw={}), dict(preview=4097),
                      dict(steps=[dict(op="stamp")]*257), dict(canvas=dict(width=2, height=2))]:
            call("run", "-", self.output, recipe=dict(self.spec, **extra), fail=True)
        self.assertFalse(self.output.exists())

    def test_publish(self):
        recipe = self.root / "edit.json"
        recipe.write_text(json.dumps(self.spec), encoding="utf-8")
        jobs = [subprocess.Popen([sys.executable, cli, "run", recipe, self.output],
                                 stdout=subprocess.PIPE) for _ in range(4)]
        results = [json.loads(p.communicate(timeout=90)[0]) for p in jobs]
        self.assertEqual(sum(r["ok"] for r in results), 1)
        self.assertEqual(sum(p.returncode == 0 for p in jobs), 1)
        call("run", "-", self.source, recipe=self.spec, fail=True)
        bundle = self.root / "test.COMP"
        bundle.mkdir()
        call("run", "-", bundle / "bad", recipe=self.spec, fail=True)
        self.assertFalse(list(self.root.glob(".compositor-*")))


if __name__ == "__main__":
    import faulthandler
    faulthandler.dump_traceback_later(150, exit=True)
    unittest.main(verbosity=2)
