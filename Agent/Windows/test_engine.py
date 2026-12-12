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
        self.assertEqual(digest(source), before)
        print("LibRaw milliseconds (half/full)", proxy["rawDecodeMs"], full["rawDecodeMs"])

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
    unittest.main(verbosity=2)
