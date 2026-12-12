#!/usr/bin/python3
"""End-to-end checks using a disposable synthetic project."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

cli = Path(sys.argv.pop(1)).resolve() if len(sys.argv)>1 else Path(__file__).resolve().with_name('cli.py')

def call(*args, recipe=None, fail=False):
    command = [sys.executable, "-I", str(cli)] if cli.suffix == ".py" else [str(cli)]
    p = subprocess.run([*command, *args], encoding="utf-8", input=json.dumps(recipe) if recipe is not None else None,
                       capture_output=True, timeout=45)
    info = json.loads(p.stdout)
    assert (p.returncode == 0) != fail and (info.get("ok",True) != fail), (p.stdout,p.stderr)
    return info

def canvas(*steps, **more):
    return dict(canvas={"width":240,"height":160},steps=[{"op":"shape","color":"#446688","name":"Sky"},*steps],**more)

class Integration(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.out = self.root/"中文 空格"

    def test_doctor(self):
        self.assertTrue(call("doctor")["cameraRaw"])
        self.assertEqual(len(call("schema")["adjustments"]),12)

    def test_roundtrip(self):
        r = canvas({"op":"shape","kind":"Ellipse","name":"Ball","x":38,"y":26,"width":64,"height":64,"color":"#ffd875"},
                   {"op":"text","content":"Test","name":"Label","size":26,"y":84},
                   {"op":"exposure","name":"Light","exposure":0.4,"mask":{"kind":"rect","x":0,"y":0,"width":100,"height":80}},
                   exports=["comp","jpg","png","png16","tiff","tiff16","pdf","exr"],regions=[[20,10,50,40]],preview=120)
        result = call("run","-",self.out,recipe=r)
        self.assertTrue(result["projectReloaded"])
        self.assertEqual(result["stats"]["sampleSize"],[120,80])
        self.assertEqual(len(result["files"]),12)
        for ext in ("png","tiff"):
            self.assertEqual(call("inspect",self.out/("result-16."+ext))["layers"][0]["bits"],16)
        self.assertEqual(call("inspect",self.out/"region-0.png")["width"],50)
        proj = self.out/"result.comp"
        layers = call("layers",proj)
        self.assertEqual(layers["projectFormat"],14)
        self.assertEqual([l["kind"] for l in layers["layers"]],["shape","shape","text","Exposure"])
        self.assertEqual(call("inspect",proj)["width"],240)
        same = self.root/"repeat"
        call("run", "-",same, recipe={"input":str(proj),"exports":["png"]})
        self.assertEqual((same/"result.png").read_bytes(), (self.out/"result.png").read_bytes())
        digest = hashlib.sha256((proj/"manifest.json").read_bytes()).digest()
        edit = {"input":str(proj),"before":True,"steps":[
            {"op":"set","target":"Ball","name":"Orb","rotation":30,"blend":"Screen","opacity":0.7},
            {"op":"move","target":"Label","below":"Orb"},
            {"op":"replace","target":"Light","kind":"exposure","exposure":-1},
            {"op":"remove","target":"Label"},{"op":"crop","x":3,"y":2,"width":120,"height":140},
            {"op":"resize","width":60,"height":70}]}
        info = call("run","-",self.root/"edit",recipe=edit)
        self.assertEqual(info["width"],60)
        self.assertEqual(info["layers"][1]["name"],"Orb")
        self.assertEqual(digest,hashlib.sha256((proj/"manifest.json").read_bytes()).digest())

    def test_mask_position_and_files(self):
        r=canvas({"op":"set","target":"Sky","mask":{"kind":"rect","x":0,"y":0,"width":240,"height":60}},
                 regions=[[10,10,20,20],[10,120,20,20]],sources=["Sky"])
        call("run","-",self.out,recipe=r)
        self.assertEqual(call("inspect",self.out/"region-0.png")["stats"]["visiblePixels"],400)
        self.assertEqual(call("inspect",self.out/"region-1.png")["stats"]["visiblePixels"],0)
        r=canvas({"op":"set","target":"Sky","mask":{"kind":"file","path":str(self.out/"mask-0.png"),"invert":True}})
        item=call("run","-",self.root/"reverse",recipe=r)
        self.assertEqual(item["stats"]["visiblePixels"],24000)

    def test_filters(self):
        steps=[{"op":"camera","shadows":10,"highlights":-18,"vibrance":6,"sharpen":10,"denoise":5,
                "mixer":{"Blues":{"hue":-10}},"grading":{"shadows":{"hue":208,"saturation":10}}},
               {"op":"heal","region":{"x":70,"y":55,"width":18,"height":24}},
               {"op":"group","name":"G"},{"op":"levels","black":4,"white":244,"parent":"G"},
               {"op":"hsl","saturation":12},{"op":"curves","points":[[0,3],[90,95],[255,252]]},
               {"op":"bw"},{"op":"balance","midCyanRed":-7},{"op":"blur","radius":1.3},
               {"op":"motion","distance":4},{"op":"noise","amount":2},{"op":"invert"},
               {"op":"gradient","shadows":"#132440","highlights":"#fafafa"},{"op":"grain","amount":2},
               {"op":"exposure","exposure":-0.3},{"op":"stamp","name":"Merged"}]
        result=call("run","-",self.out,recipe=canvas(*steps))
        self.assertEqual(len(result["layers"]),len(steps)+1)
        self.assertTrue(result["projectReloaded"])
        self.assertEqual(len(result["warnings"]),3)

    def test_deep(self):
        r=canvas({"op":"camera","deep":True,"exposure":0.4,"clipTo":"Sky"},exports=["comp","png16"])
        info=call("run","-",self.out,recipe=r)
        self.assertEqual(info["layers"][1]["bits"],16)
        self.assertEqual(info["layers"][1]["clipTo"],info["layers"][0]["id"])
        self.assertTrue(info["projectReloaded"])

    def test_psd(self):
        call("run","-",self.out,recipe=canvas(exports=["png"]))
        file=self.root/"fixture.psd"
        if sys.platform != "darwin":
            # Same solid composite as the canvas above, three planar RGB channels.
            import struct
            file.write_bytes(struct.pack(">4sH6xHIIHH12xH", b"8BPS", 1, 3, 160, 240, 8, 3, 0)
                             + b"".join(bytes([v]) * (240*160) for v in [68, 102, 136]))
        else:
            subprocess.run(["/usr/bin/sips","-s","format","psd",self.out/"result.png","--out",file],capture_output=True,check=True)
        info=call("inspect",file)
        self.assertEqual(info["stats"]["visiblePixels"],240*160)
        self.assertEqual(info["width"],240)

    def test_invalid(self):
        for item in ({"op":"unknown"},{"op":"camera","contrsat":20},{"op":"shape","width":-1},
                     {"op":"set","target":"absent"},{"op":"set","target":"Sky","opacity":2},
                     {"op":"curves","points":[[0,0],[28,255]]},{"op":"camera","sharpen":160},
                     {"op":"exposure","exposure":50},{"op":"set","target":"Sky","visible":"true"}):
            result=call("run","-",self.out,recipe=canvas(item),fail=True)
            self.assertEqual(result["step"],1)
            self.assertFalse(self.out.exists())
        self.assertEqual(list(self.root.iterdir()),[])
        self.out.mkdir()
        call("run","-",self.out,recipe=canvas(),fail=True)
        self.assertEqual(list(self.out.iterdir()),[])

    def test_batch(self):
        call("run","-",self.out,recipe=canvas(exports=["png","jpg"]))
        r={"steps":[{"op":"exposure","exposure":0.6}],"exports":[]}
        info=call("batch","-",self.root/"many",self.out/"result.png",self.out/"result.jpg",recipe=r)
        self.assertEqual(len(info["jobs"]),2)
        self.assertTrue((self.root/"many"/"compare.png").is_file())
        r["steps"].append({"op":"invert","bad":1})
        call("batch","-",self.root/"bad",self.out/"result.png",recipe=r,fail=True)
        self.assertFalse((self.root/"bad").exists())

    def test_variants_and_replay(self):
        r=canvas(variants={"dark":[{"op":"exposure","exposure":-1}],"light":[{"op":"exposure","exposure":1}]},exports=[])
        jobs = call("variants","-",self.out,recipe=r)["jobs"]
        self.assertLess(jobs[0]["stats"]["meanRGB"][0],jobs[1]["stats"]["meanRGB"][0])
        self.assertTrue((self.out/"compare.png").exists())
        original = self.out/"001"
        call("preview",original/"recipe.json",self.root/"replay")
        self.assertEqual((original/"preview.png").read_bytes(),(self.root/"replay"/"preview.png").read_bytes())

    def test_layer_commands(self):
        result=call("run","-",self.out,recipe=canvas(
            {"op":"shape","kind":"Line","name":"Line","width":90,"height":100,"lineWidth":9},
            {"op":"duplicate","target":"Line","name":"Copy"},
            {"op":"wrap","targets":["Line","Copy"],"name":"Folder"},
            {"op":"ungroup","target":"Folder"},{"op":"merge","targets":["Line","Copy"],"name":"Both"},
            {"op":"turn"},{"op":"flip"},{"op":"trim"},{"op":"autoLevels"}))
        self.assertEqual([l["name"] for l in result["layers"]],["Sky","Both","Auto Levels"])
        self.assertEqual([result["width"],result["height"]],[160,240])

    def test_selection_operations(self):
        result=call("run","-",self.out,recipe=canvas(
            {"op":"set","target":"Sky","mask":{"kind":"colorRange","include":[[68,102,136]]}},
            {"op":"set","target":"Sky","mask":{"kind":"polygon","points":[[0,0],[120,0],[120,160],[0,160]],"combine":"subtract"}},
            {"op":"duplicate","target":"Sky","name":"Other"},
            {"op":"copyMask","target":"Other","from":"Sky"},{"op":"toggleMaskLink","target":"Other"},
            masks=["Sky","Other"]))
        self.assertAlmostEqual(result["selections"][0]["coverage"],0.5,places=2)
        self.assertEqual((self.out/"selection-0.png").read_bytes(),(self.out/"selection-1.png").read_bytes())

    def test_retouch(self):
        result=call("run","-",self.out,recipe=canvas(
            {"op":"stamp","name":"Retouch"},
            {"op":"gradientFill","target":"Retouch","points":[[0,0],[140,120]]},
            {"op":"brush","target":"Retouch","points":[[55,54],[90,95]],"color":"#ffffff"},
            {"op":"spot","target":"Retouch","points":[[53,49],[63,57]],"diameter":17},
            {"op":"blurBrush","target":"Retouch","points":[[80,90]]},
            {"op":"erase","target":"Retouch","points":[[120,80]],"strength":1,"hardness":1},
            sources=["Retouch"]))
        self.assertTrue(result["projectReloaded"])
        count=call("inspect",self.out/"source-0.png")["stats"]["visiblePixels"]
        self.assertLess(count,240*160)
        self.assertGreater(count,32000)

    def test_quality(self):
        r=canvas({"op":"shape","color":"#ffffff"},before=True,exports=[])
        r.pop("canvas")
        original=self.root/"photo"
        call("run","-",original,recipe=canvas(exports=["png"]))
        r["input"]=str(original/"result.png")
        d=call("preview","-",self.out,recipe=r)
        self.assertIn("review_highlight_clipping",d["quality"]["flags"])
        self.assertEqual(d["quality"]["deltaChannel255PercentagePoints"],100)

    def test_advanced(self):
        result=call("run","-",self.out,recipe=canvas(
            {"op":"camera","pointColors":[{"hue":210,"hueShift":5}],"curve":{"rgb":[[0,0],[0.4,0.48],[1,1]]},
             "optics":{"distortion":2},"geometry":{"horizontal":2},"calibration":{"blueHue":8}}))
        self.assertTrue(result["projectReloaded"])
        self.assertEqual(result["layers"][-1]["bits"],8)

    def test_rejection(self):
        for bad in [{"op":"distort","corners":[[1,2],[2,2],[3,2],[4,2]]},{"op":"brush","points":[]},
                    {"op":"set","target":"Sky","effects":{"stroke":{"typo":5}}},
                    {"op":"clone","points":[[5,5]],"from":[-30,0]},
                    {"op":"camera","curve":{"blue":[[0,0],[1,4]]}}]:
            self.assertEqual(call("run","-",self.out,recipe=canvas(bad),fail=True)["step"],1)
            self.assertFalse(self.out.exists())
        call("proxy","-",self.out,recipe=canvas(),fail=True)
        self.assertFalse(self.out.exists())


if __name__=="__main__":
    unittest.main(verbosity=2)
