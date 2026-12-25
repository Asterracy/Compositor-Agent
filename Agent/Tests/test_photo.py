"""Exercise the actual macOS CLI. Only synthetic inputs, never a photo library."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

import numpy as np
import OpenEXR
from PIL import Image

cli = Path(sys.argv.pop(1)).resolve() if len(sys.argv)>1 else Path(__file__).resolve().parents[1]/"cli.py"


class PhotoTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.source = self.root/"grey.png"
        ramp = np.tile(np.arange(256,dtype=np.uint8),(96,1))
        Image.fromarray(np.stack([ramp]*3,axis=2)).save(self.source)
        self.out = self.root/"render"

    def render(self, steps, *, fail=False, mode="run", **kwargs):
        recipe = dict(input=str(self.source),steps=steps,exports=["png"])
        recipe.update(kwargs)
        if recipe.get("input") is None:
            del recipe["input"]
        args = [sys.executable,"-I",cli] if cli.suffix == ".py" else [cli]
        result = subprocess.run([*args,mode,"-",self.out],input=json.dumps(recipe),encoding="utf-8",
                                capture_output=True,timeout=180)
        self.assertEqual(result.returncode==0,not fail,(result.stdout[-1500:],result.stderr[-1000:]))
        info = json.loads(result.stdout)
        self.assertEqual(info["ok"],not fail)
        if fail:
            self.assertFalse(self.out.exists())
            self.assertFalse(list(self.root.glob(".compositor-*")))
        return info

    def pixels(self, name="result.png"):
        with Image.open(self.out/name) as image:
            return np.array(image.convert("RGB"),dtype=float)

    def test_range(self):
        gate = dict(underlying=[0,.2,.8,1])
        mask = dict(kind="combine",mode="subtract",masks=[
            dict(kind="luminanceRange",range=[.2,.8],smoothness=.1),
            dict(kind="linearGradient",start=[0,16],end=[0,80])])
        self.render([dict(op="exposure",exposure=1,name="local",mask=mask,blendIf=gate)],
                    masks=["local"],exports=["comp","png"])
        levels = self.pixels("selection-0.png")[:,:,0]
        self.assertGreater(levels[8,110],250)
        self.assertLess(levels[90,110],2)
        self.assertLess(levels[:,10].max(),2)
        self.assertAlmostEqual(levels[48,128],126,delta=4)

    def test_quality_audit(self):
        Image.new("RGB",(128,80),(186,112,69)).save(self.source)
        step = dict(op="channelMixer",matrix=[[0,0,1],[0,1,0],[1,0,0]],
                    mask=dict(kind="rect",x=0,y=0,width=96,height=80),
                    maskCheck=dict(within=dict(kind="rect",x=0,y=0,width=64,height=80)))
        report = self.render([step],photo={})
        quality = report["quality"]
        self.assertIn("review_skin_color",quality["flags"])
        self.assertIn("review_mask_leakage",quality["flags"])
        self.assertAlmostEqual(quality["maskChecks"][0]["outsideFraction"],1/3,delta=.01)
        self.assertFalse((self.out/"selection-0.png").exists())

    def test_scopes(self):
        kinds = ["parade","vectorscope","waveform","gamut","falseColor","histogram"]
        report = self.render([dict(op="exposure",exposure=2)],scopes=kinds,exports=["png16","tiff16"])
        quality = report["quality"]
        self.assertIn("review_channel_limits",quality["flags"])
        self.assertEqual(report["outputChecks"]["png16"]["bits"],16)
        for name in kinds[:-1]:
            self.assertGreater(self.pixels("scope-"+name+".png").max(),0)
        hist = json.loads((self.out/"scope-histogram.json").read_text())
        self.assertEqual(len(hist["luma"]),4096)
        self.assertEqual(sum(hist["luma"]),256*96)
        self.assertLess(quality["baseline"]["channelWhite"][0],.01)

    def test_float(self):
        report = self.render([dict(op="exposure",exposure=3),dict(op="exposure",exposure=-3)],
                    photo=dict(output="displayP3",proof="adobeRGB"),exports=["exr","tiff16","png16","jpg"])
        with OpenEXR.File(str(self.out/"result.exr")) as file:
            rgb = file.channels()["RGBA"].pixels
            self.assertEqual(rgb.dtype,np.float32)
            self.assertAlmostEqual(rgb[0,128,0],.21586,delta=.004)
            self.assertAlmostEqual(file.header()["chromaticities"][0],.68,places=5)
        for fmt in ("png16","tiff16","jpg"):
            check = report["outputChecks"][fmt]
            self.assertEqual(check["profileTag"],"ICC",check)
            self.assertGreater(check["embeddedICCBytes"],128)
            self.assertTrue(check["profileMatches"],check)
            self.assertTrue(check["depthMatches"],check)
        for name in ("result-16.tiff","result-16.png","result.jpg"):
            with Image.open(self.out/name) as image:
                self.assertIn("icc_profile",image.info,name)
                self.assertIn(b"acsp",image.info["icc_profile"][:50])
        self.assertTrue((self.out/"proof.png").exists())

    def test_profiles(self):
        path=self.root/"profile.icc"
        self.render([],photo=dict(output="displayP3"),exports=["tiff16"])
        with Image.open(self.out/"result-16.tiff") as image:
            path.write_bytes(image.info["icc_profile"])
        for target in ["proPhoto","adobeRGB","customICC","sRGB"]:
            with self.subTest(target=target):
                self.out=self.root/target
                space = dict(outputICC=dict(path=str(path))) if target=="customICC" else dict(output=target)
                report = self.render([],photo=space,exports=["png16","tiff16"])
                for check in report["outputChecks"].values():
                    self.assertTrue(check["profileMatches"],check)
                    self.assertTrue(check["depthMatches"],check)

    def test_custom_gamut(self):
        self.render([],photo=dict(output="displayP3"),exports=["png16"])
        target = self.root/"p3.icc"
        with Image.open(self.out/"result-16.png") as image:
            target.write_bytes(image.info["icc_profile"])
        for red,expected in ((.92,0),(1.4,1)):
            self.out = self.root/f"check-{red}"
            info = self.render([],photo=dict(outputICC=dict(path=str(target))),input=None,
                canvas=dict(width=23,height=13,rgba=[red,.012,.015,1]),scopes=["gamut"],exports=[])
            analysis = info["quality"]["analysis"]
            self.assertEqual(analysis["gamutTarget"],"customICC")
            self.assertEqual(analysis["outOfGamut"],expected,analysis)
            self.assertEqual(analysis["channelWhite"][0],expected)
            self.assertEqual(self.pixels("scope-gamut.png")[0,0,0]>245,bool(expected))

    def test_exr_reopen(self):
        canvas = dict(width=73,height=51,rgba=[-.15312345,.2175911,3.144415,.3163])
        mask = dict(kind="linearGradient",start=[0,0],end=[73,51])
        self.render([dict(op="exposure",exposure=.3,mask=mask)],photo={},canvas=canvas,input=None,exports=["exr"])
        original = self.out/"result.exr"
        self.out = self.root/"second"
        self.render([],photo={},input=str(original),exports=["exr"])
        self.assertEqual(original.read_bytes(),(self.out/"result.exr").read_bytes())
        with OpenEXR.File(str(original)) as file:
            rgba = file.channels()["RGBA"].pixels
            self.assertLess(np.max(rgba[:,:,0]),0)
            self.assertGreater(np.max(rgba[:,:,2]),1)
            self.assertEqual(rgba[0,0,3],np.float32(canvas["rgba"][3]))
        self.out = self.root/"truncated"
        short = self.root/"short.exr"
        short.write_bytes(original.read_bytes()[:-80])
        self.render([],photo={},input=str(short),fail=True)

    def test_linear_blend(self):
        info = self.render([dict(op="exposure",exposure=1,opacity=.5)],photo={},
            canvas=dict(width=20,height=20,rgba=[-.1,.5,1.5,1]),input=None,exports=["exr"])
        self.assertEqual(info["photo"]["bits"],32)
        with OpenEXR.File(str(self.out/"result.exr")) as file:
            np.testing.assert_allclose(file.channels()["RGBA"].pixels[0,0],[-.15,.75,2.25,1],atol=1e-5)

    def test_raw_proxy(self):
        sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"Windows"))
        from fixture import dng
        path = self.root/"sensor.dng"
        dng(path,1024,768,orientation=1)
        info = self.render([dict(op="camera",exposure=-.2,highlights=-12)],mode="proxy",preview=256,
                           input=str(path),photo={},raw=dict(boost=0))
        self.assertEqual(info["proxy"]["original"],[1024,768])
        self.assertLessEqual(max(info["stats"]["sampleSize"]),256)

    def test_sensor(self):
        sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"Windows"))
        from fixture import dng
        path = self.root/"sensor.dng"
        dng(path,1024,768,orientation=1)
        original = path.read_bytes()
        info = self.render([],photo={},input=str(path),raw=dict(aiDenoise=dict(domain="bayer",sigma=.002)))
        self.assertEqual(info["asShot"]["aiDenoise"]["domain"],"bayer")
        self.assertEqual(original,path.read_bytes())

    def test_joint(self):
        sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"Windows"))
        from fixture import dng
        path = self.root/"ramp.dng"
        dng(path,512,384,orientation=6)
        original = path.read_bytes()
        raw=dict(aiDenoise=dict(domain="joint",sigma=.002,color=0))
        info = self.render([],photo={},input=str(path),raw=raw,exports=["exr"])
        self.assertEqual(info["asShot"]["aiDenoise"]["domain"],"jointBayer")
        self.assertEqual((info["width"],info["height"]),(384,512))
        with OpenEXR.File(str(self.out/"result.exr")) as file:
            image = file.channels()["RGBA"].pixels
            expected = (2000+np.arange(512)*23000/512)/65535
            np.testing.assert_allclose(image[:,120,0],expected,atol=.003)
            np.testing.assert_allclose(image[:,120,2],expected,atol=.003)
        self.assertEqual(original,path.read_bytes())
        self.out=self.root/"joint-proxy"
        draft = self.render([],photo={},input=str(path),raw=raw,mode="proxy",preview=256)
        self.assertEqual(draft["proxy"]["original"],[384,512])
        self.assertEqual((draft["width"],draft["height"]),(192,256))

    def test_neural(self):
        info = self.render([dict(op="aiDenoise",sigma=.02),dict(op="superResolution")],photo={})
        self.assertEqual(info["nodes"][0]["denoise"]["domain"],"linearRGB")
        self.assertEqual((info["width"],info["height"]),(512,192))

    def test_lens(self):
        info = self.render([dict(op="lensProfile",lens="NIKKOR Z 24-120mm f/4 S",focal=35,aperture=5.6),
                            dict(op="cameraProfile",matrix=np.eye(3).tolist(),matrix2=np.eye(3).tolist())],photo={})
        profile = info["nodes"][0]["profile"]
        self.assertEqual(len(profile["coefficients"]),12)
        self.assertTrue(profile["tca"])
        self.assertTrue(profile["vignetting"])

    def test_dcp(self):
        from profiles import profile,CAMERA
        path=self.root/"custom.dcp"
        path.write_bytes(profile(dual=True,forward=True,table=True,look=True,curve=True))
        step=dict(op="cameraProfile",path=str(path),baseMatrix=CAMERA,kelvin=4600)
        info=self.render([step],photo={})
        meta=info["nodes"][0]["profile"]
        self.assertEqual(meta["illuminants"],2)
        self.assertTrue(meta["lookTable"] and meta["hueSatMap"])
        self.assertEqual(meta["mode"],"relative ForwardMatrix")
        self.assertEqual(meta["tonePoints"],4)
        self.out=self.root/"bad-profile"
        path.write_bytes(profile(unknown=True))
        self.render([step],photo={},fail=True)
        self.render([dict(step,matrixOnly=True)],photo={})
        np.testing.assert_allclose(self.pixels()[:,:,0],np.tile(np.arange(256),(96,1)),atol=2)

    def test_chart(self):
        # A tilted 6x4 chart with a known linear cast. Only the patches are
        # opaque, so picking the wrong centers cannot accidentally pass.
        colors = bytes.fromhex("735244 c29682 627a9d 576c43 8580b1 67bdaa "
                               "d67e2c 505ba6 c15a63 5e3c6c 9dbc40 e0a32e "
                               "383d96 469449 af363c e7c71f bb5695 0885a1 "
                               "f3f3f2 c8c8c8 a0a0a0 7a7a79 555555 343434")
        rgb = np.frombuffer(colors,dtype="u1").reshape(24,3)/255
        linear = np.where(rgb<.04045,rgb/12.92,((rgb+.055)/1.055)**2.4)*[.72,1,.82]
        observed = np.where(linear<.0031308,linear*12.92,1.055*linear**(1/2.4)-.055)
        data = np.zeros((360,540,4),dtype=np.uint8)
        def place(u,v):
            p = np.array([[480,30,15],[40,280,16],[.4,.12,1]])@[u,v,1]
            return (p[:2]/p[2]).tolist()
        for i,color in enumerate(observed):
            x,y = map(int,place((i%6+.5)/6,(i//6+.5)/4))
            data[y-6:y+7,x-6:x+7,:3] = np.rint(color*255)
            data[y-6:y+7,x-6:x+7,3] = 255
        Image.fromarray(data).save(self.source)
        corners = [place(0,0),place(1,0),place(1,1),place(0,1)]
        info = self.render([dict(op="calibrate",corners=corners)],photo={})
        profile = info["nodes"][0]["profile"]
        fit = profile["fitDeltaE00"]
        self.assertEqual(len(fit["after"]),24)
        self.assertGreater(fit["meanBefore"],2)
        self.assertLess(fit["meanAfter"],.5)
        corrected = self.pixels()
        self.out = self.root/"profile"
        self.render([dict(op="cameraProfile",matrix=profile["matrix"])],photo={})
        np.testing.assert_allclose(corrected,self.pixels(),atol=1)
        self.out = self.root/"bad-corners"
        self.render([dict(op="calibrate",corners=corners[::-1])],photo={},fail=True)

    def test_calibration_failure(self):
        self.render([dict(op="calibrate",samples=[dict(at=[20,20],sRGB=[.1,.1,.1])]*4)],photo={},fail=True)

    def test_frequency(self):
        steps = [dict(op="frequency",id="low",mode="low"),dict(op="frequency",mode="high",id="hi",inputNode="source"),
                 dict(op="mix",inputNode="low",blend="LinearLight",**{"with":"hi"})]
        self.render(steps,photo={})
        self.assertLessEqual(np.abs(self.pixels()[:,:,0]-np.arange(256)).max(),2)

    def test_repair_layer(self):
        r = dict(op="repair",region=dict(kind="rect",x=40,y=40,width=16,height=12),
                 method="clone",offset=[50,0],layerOnly=True)
        self.render([r],photo={})
        with Image.open(self.out/"result.png") as image:
            rgba=np.array(image.convert("RGBA"))
            self.assertEqual(rgba[0,0,3],0)
            self.assertAlmostEqual(float(rgba[45,44,0]),94,delta=2)

    def test_hdr(self):
        shadow = self.root/"under.png"
        a = np.full((64,96,3),255,np.uint8)
        Image.fromarray(a).save(self.source)
        Image.fromarray(np.full_like(a,188)).save(shadow)
        step=dict(op="hdrMerge",alignment="none",frames=[dict(path=str(shadow),ev=-2)])
        report=self.render([step],photo={},exports=["exr"])
        self.assertEqual(report["nodes"][0]["stack"]["frames"][1]["gain"],4)
        with OpenEXR.File(str(self.out/"result.exr")) as file:
            self.assertAlmostEqual(file.channels()["RGBA"].pixels[0,0,0],2.01,delta=.03)

    def test_focus(self):
        right = self.root/"right.png"
        pattern = np.where(np.indices((100,150)).sum(axis=0)%2,238,24).astype(np.uint8)
        a,b = pattern.copy(),pattern.copy()
        a[:,75:]=126
        b[:,:75]=126
        Image.fromarray(a).convert("RGB").save(self.source)
        Image.fromarray(b).convert("RGB").save(right)
        self.render([dict(op="focusStack",frames=[dict(path=str(right),offset=[0,0])])],photo={})
        result = self.pixels()[:,:,0]
        np.testing.assert_allclose(result[:,10:60],pattern[:,10:60],atol=2)
        np.testing.assert_allclose(result[:,90:140],pattern[:,90:140],atol=2)

    def test_stitch(self):
        tile = self.root/"tile.png"
        strip = np.random.default_rng(25).integers(10,230,(144,384,3),dtype=np.uint8)
        Image.fromarray(strip[:,128:]).save(self.source)
        Image.fromarray(strip[:,:256]).save(tile)
        info=self.render([dict(op="panorama",frames=[dict(path=str(tile))])],photo={})
        self.assertEqual(info["nodes"][0]["stack"]["origin"],[128,0])
        self.assertEqual((info["width"],info["height"]),(384,144))
        np.testing.assert_allclose(self.pixels(),strip,atol=2)

    def test_stack_refusal(self):
        other = self.root/"empty.png"
        Image.new("RGB",(256,96),"white").save(other)
        for frame in [dict(path=str(other)),dict(path=str(other),transform=[0]*8)]:
            self.render([dict(op="panorama",frames=[frame])],photo={},fail=True)

        Image.new("RGBA",(256,96),(80,80,90,0)).save(other)
        self.render([dict(op="focusStack",alignment="none",frames=[dict(path=str(other))])],photo={},fail=True)

    def test_film(self):
        def negative(seed):
            self.out = self.root/str(seed)
            step = dict(op="film",grain=.5,seed=seed,grainCurve=[0,1,0],bloom=0,halation=0)
            self.render([step],photo={})
            return self.pixels()
        a,b=negative(42),negative(43)
        self.assertGreater(np.mean(np.abs(a[:,117]-b[:,117])),2)
        np.testing.assert_array_equal(a[:,0],b[:,0])

    def test_match(self):
        dark = self.root/"dark.png"
        Image.fromarray(np.arange(256,dtype=np.uint8)[None,:].repeat(96,0)//2).convert("RGB").save(dark)
        refs = [dict(path=str(p)) for p in [self.source,dark,dark]]
        step = dict(id="grade",op="match",references=refs,skin="off",tone=1)
        report = self.render([step],photo={})
        before = self.pixels()
        self.assertLess(report["nodes"][0]["match"]["exposureDelta"],-1.5)
        self.assertAlmostEqual(before[30,128,1],64,delta=4)
        frozen = json.loads((self.out/"matched.json").read_text())
        self.assertNotIn("references",frozen["steps"][0])
        self.assertGreater(len(frozen["steps"][0]["plan"]["steps"]),3)
        self.out = self.root/"replay"
        dark.unlink()
        steps = frozen.pop("steps")
        self.render(steps,**frozen)
        np.testing.assert_allclose(before,self.pixels(),atol=1)

    def test_group(self):
        dark = self.root/"dark.png"
        Image.fromarray(np.arange(256,dtype=np.uint8)[None,:].repeat(96,0)//3).convert("RGB").save(dark)
        template = dict(photo={},steps=[dict(op="match",references=[dict(path=str(self.source))])],exports=["png"])
        args = [sys.executable,"-I",cli] if cli.suffix == ".py" else [cli]
        result = subprocess.run([*args,"batch","-",self.out,self.source,dark],input=json.dumps(template),
                                encoding="utf-8",capture_output=True,timeout=180)
        self.assertEqual(result.returncode,0,(result.stdout[-1500:],result.stderr[-1000:]))
        report = json.loads((self.out/"consistency.json").read_text())
        self.assertEqual([x["label"] for x in report["review"]],["dark.png"])
        self.assertIn("node-1",report["anchors"])
        self.assertIn("references",json.loads((self.out/"001"/"recipe.json").read_text())["steps"][0])

    def test_graph(self):
        steps = [dict(id="left",op="exposure",exposure=1),
                 dict(id="right",op="exposure",inputNode="source",exposure=-1),
                 dict(id="out",op="mix",inputNode="left",**{"with":"right"},opacity=.5)]
        changes = [dict(node="left",changes=dict(exposure=2))]
        options = dict(history=changes,version=0,cacheMB=3)
        a = self.render(steps,photo=options,exports=["exr"])
        self.assertEqual(a["graph"]["version"],0)
        with OpenEXR.File(str(self.out/"result.exr")) as file:
            self.assertAlmostEqual(file.channels()["RGBA"].pixels[0,128,0],.21586*1.25,delta=.005)
        cache = self.out/"photo.cache"
        self.assertLessEqual(cache.stat().st_size,3*1024**2)
        self.out = self.root/"revised"
        options.update(version=1,cacheFrom=dict(path=str(cache)))
        b = self.render(steps,photo=options,exports=["exr"])
        self.assertEqual(b["cache"]["hits"],["right"])
        with OpenEXR.File(str(self.out/"result.exr")) as file:
            self.assertAlmostEqual(file.channels()["RGBA"].pixels[0,128,0],.21586*2.25,delta=.008)
        self.out = self.root/"broken"
        cache.write_bytes(cache.read_bytes()[:-100])
        self.render(steps,photo=options,fail=True)

    def test_cache_records(self):
        extra = self.root/"ref.png"
        Image.new("RGB",(64,48),(88,96,112)).save(extra)
        steps = [dict(id="tone",op="exposure",exposure=.4,mask=dict(kind="midtones")),
                 dict(id="color",op="match",references=[dict(path=str(extra))]),
                 dict(id="look",op="film",seed=196)]
        options = dict(cacheNodes=["source","tone","color"],cacheMB=2)
        first = self.render(steps,photo=options)
        self.assertEqual(first["cache"]["stored"],options["cacheNodes"])
        options.update(cacheFrom=dict(path=str(self.out/"photo.cache")))
        self.out=self.root/"cache-match"
        replay = self.render(steps,photo=options)
        self.assertEqual(replay["cache"]["hits"],options["cacheNodes"])
        self.assertEqual(first["quality"]["maskChecks"],replay["quality"]["maskChecks"])
        self.assertEqual(first["nodes"][1]["match"],replay["nodes"][1]["match"])
        self.assertTrue((self.out/"matched.json").exists())
        Image.new("RGB",(64,48),(160,170,180)).save(extra)
        self.out=self.root/"new-reference"
        changed=self.render(steps,photo=options)
        self.assertEqual(changed["cache"]["hits"],["source","tone"])
        self.out=self.root/"damaged"
        data=Path(options["cacheFrom"]["path"])
        payload=bytearray(data.read_bytes())
        payload[3000]^=1
        data.write_bytes(payload)
        self.render(steps,photo=options,fail=True)

    def test_graph_refusal(self):
        for steps in [[dict(id="a",op="camera",inputNode="a")],
                      [dict(id="a",op="camera"),dict(id="a",op="camera")],
                      [dict(op="mix",**{"with":"missing"})]]:
            self.render(steps,photo={},fail=True)

    def test_smart_object(self):
        obj = dict(op="smartObject",path=str(self.source),steps=[dict(op="exposure",exposure=1)],
                   x=40,y=20,w=100,h=40)
        self.render([obj],photo={})
        image = self.pixels()
        self.assertAlmostEqual(image[0,110,0],110,delta=2)
        self.assertGreater(image[40,110,0],195)

    def test_linked_profile(self):
        from profiles import profile
        sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"Windows"))
        from fixture import dng
        sensor = self.root/"linked.dng"
        dng(sensor,256,192,orientation=1)
        dcp = self.root/"target.dcp"
        dcp.write_bytes(profile())
        camera = dict(op="cameraProfile",path=str(dcp))
        linked = dict(op="smartObject",path=str(sensor),raw=dict(aiDenoise=dict(domain="joint"),
                      profileKelvin=4200),steps=[camera],w=128,h=96)
        after = dict(op="cameraProfile",matrix=np.eye(3).tolist(),matrix2=np.eye(3).tolist())
        report = self.render([linked,after],photo={})
        self.assertNotIn("asShot",report)
        self.assertEqual(report["nodes"][0]["profile"]["kelvin"],4200)
        self.assertEqual(report["nodes"][-1]["profile"]["kelvin"],6504)

    def test_matte(self):
        seed = dict(kind="linearGradient",start=[50,0],end=[200,0])
        step = dict(op="extract",name="cut",mask=dict(kind="matte",mask=seed,refine=4),decontaminate=.2)
        self.render([step],photo={},masks=["cut"])
        with Image.open(self.out/"result.png") as image:
            alpha = np.array(image.convert("RGBA"))[:,:,3]
            self.assertEqual(alpha[0,0],0)
            self.assertEqual(alpha[0,-1],255)
            self.assertAlmostEqual(alpha[0,125],128,delta=4)

    def test_bad_portrait(self):
        mask = dict(kind="portrait",part="hair",model=dict(path=str(self.source)))
        self.render([dict(op="extract",mask=mask)],photo={},fail=True)

    def test_grading(self):
        self.render([dict(op="colorCurves",satVsLuma=[[0,1],[1,0]],lumaVsSat=[[0,.5],[1,1]]),
                     dict(op="channelMixer",matrix=[[0,0,0],[0,1,0],[0,0,1]])])
        r,g,b = self.pixels()[32,120]
        self.assertLess(r,12)
        self.assertGreater(g,145)
        self.assertGreater(b,145)

    def test_cube_export(self):
        self.render([dict(op="exposure",exposure=-.5),dict(op="camera",saturation=15)],
                    photo=dict(lutSize=33))
        target = self.pixels()
        cube = self.out/"grade.cube"
        self.assertEqual(sum(1 for row in cube.read_text().splitlines() if row[0].isdigit() or row[0]=="-"),33**3)
        self.out = self.root/"imported"
        self.render([dict(op="lut3D",path=str(cube),strength=1)],photo={})
        np.testing.assert_allclose(self.pixels(),target,atol=2)
        self.out = self.root/"invalid"
        self.render([dict(op="blur",radius=2)],photo=dict(lutSize=17),fail=True)
        self.render([dict(op="film")],photo=dict(lutSize=17),fail=True)
        self.render([dict(op="camera",mask=dict(kind="lights"))],photo=dict(lutSize=17),fail=True)

    def test_examples(self):
        examples = Path(__file__).resolve().parents[2]/"examples"/"mac"
        sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"Windows"))
        from fixture import dng
        dng(self.root/"original.dng",512,384,orientation=1)
        tiles = np.random.default_rng(84).integers(35,126,(144,256,3),dtype=np.uint8)
        for name in ("portrait","base","short","long"):
            factor = {"short":0.5,"long":2}.get(name,1)
            Image.fromarray((tiles*factor).astype(np.uint8)).save(self.root/(name+".tif"))
        for i in (1,2,3):
            Image.fromarray(tiles).save(self.root/f"reference-{i}.jpg")
        args = [sys.executable,"-I",cli] if cli.suffix == ".py" else [cli]
        for sample in sorted(examples.glob("*.json")):
            with self.subTest(name=sample.stem):
                path = self.root/sample.name
                path.write_text(sample.read_text().replace("original.NEF","original.dng"))
                out = self.root/sample.stem
                batch = sample.stem=="series"
                command = ["batch",path,out,self.source,self.root/"base.tif"] if batch else ["run",path,out]
                proc = subprocess.run([*args,*command],capture_output=True,encoding="utf-8",timeout=180)
                self.assertEqual(proc.returncode,0,(proc.stdout[-1800:],proc.stderr[-600:]))
                if batch:
                    self.assertTrue((out/"consistency.json").is_file())
                    self.assertTrue((out/"compare.png").is_file())
                    out = out/"001"
                report = json.loads((out/"report.json").read_text())
                self.assertEqual(report["photo"]["bits"],32)
                self.assertTrue(report["outputChecks"])
                if sample.stem=="studio":
                    self.assertEqual(len(list(out.glob("scope-*"))),6)
                    self.assertTrue((out/"proof.png").is_file())
                    with Image.open(out/"preview.png") as result:
                        self.assertGreater(np.asarray(result.convert("RGB")).std(),15)
                if sample.stem=="negative":
                    self.assertTrue((out/"selection-0.png").is_file())
                    draft = self.root/"negative-proxy"
                    subprocess.run([*args,"proxy",path,draft],check=True,capture_output=True,timeout=180)
                    self.assertEqual(json.loads((draft/"recipe.json").read_text())["photo"]["version"],0)

    def test_bad_grade(self):
        for item in [dict(op="channelMixer",matrix=[[1]]),
                     dict(op="colorCurves",hueVsHue=[[0,2],[360,3]]),
                     dict(op="colorCurves",satVsSat=[[.1,2],[.1,3]])]:
            self.render([item],fail=True)

    def test_invalid_masks(self):
        for mask in [dict(kind="lights",level=6),dict(kind="linearGradient",start=[2,2],end=[2,2]),
                     dict(kind="luminanceRange",range=[.8,.1]),dict(kind="combine",masks=[])]:
            self.render([dict(op="invert",mask=mask)],fail=True)
        self.render([dict(op="invert",blendIf=dict(source=[0,.5,.4,1]))],fail=True)


if __name__ == "__main__":
    unittest.main(verbosity=2)
