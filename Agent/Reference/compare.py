"""Run against the separate upstream executable built by Reference/build.sh."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

stock = Path(sys.argv[1]).resolve()
cli = Path(sys.argv[2]).resolve() if len(sys.argv)>2 else Path(__file__).resolve().parents[1]/"cli.py"
rows=[]
def run(directory, spec):
    out = subprocess.run([cli,"run","-",directory],input=json.dumps(spec),capture_output=True,text=True,timeout=60)
    assert out.returncode == 0, out.stdout
    assert json.loads(out.stdout)["projectReloaded"]
def compare(case, path, image, *options):
    p = subprocess.run([stock,path,image,*options],capture_output=True,text=True,timeout=60)
    if p.returncode: raise RuntimeError(p.stderr[:500])
    result = dict(case=case,**json.loads(p.stdout))
    rows.append(result)
    print(result,file=sys.stderr)

with tempfile.TemporaryDirectory() as tmp:
    root=Path(tmp)
    doc = {"canvas":{"width":240,"height":160},"steps":[
        {"op":"shape","color":"#1c3764","name":"background"},
        {"op":"shape","kind":"Ellipse","width":108,"height":90,"x":30,"y":20,"color":"#ea9015","name":"disk"},
        {"op":"shape","width":48,"height":91,"x":120,"y":59,"rotation":15,"name":"card","color":"#9de9e1"}]}
    run(root/"base",doc)
    base = root/"base"/"result.png"
    common = {"diameter":26,"hardness":0.55,"strength":0.85,"points":[[45,38],[72,57]]}
    for op,display,fields in [
        ("clone","clone",dict(common,**{"from":[20,20]})),("brush","brush",dict(common,color="#ff0000")),
        ("liquify","liquify",common),("smudge","smudge",common),
        ("distort","distort",{"corners":[[0,0],[210,10],[240,160],[5,150]]}),
        ("camera","camera",{"highlights":-22,"shadows":10,"clarity":7}),
        ("lens","Lens Correction",{"distortion":14}),("bloom","Bloom / Glow",{}),
        ("progressiveBlur","Progressive Blur",{"start":[0,0],"end":[240,160]}),
        ("tonalContrast","Tonal Contrast",{}),("dither","Dither",{}),("scanlines","Scanlines",{}),
        ("vignette","Vignette",{})]:
        out=root/op
        run(out,{"input":str(base),"steps":[dict(op=op,name="test",**fields)],"sources":["test"]})
        compare("direct/"+op,base,out/"source-0.png",display)
        compare("project/"+op,out/"result.comp",out/"result.png")
    cases = {"exposure":{"exposure":0.7},"hsl":{"saturation":15},"levels":{"black":10},
        "curves":{"points":[[0,2],[125,148],[255,250]]},"balance":{"midCyanRed":10},
        "bw":{},"gradient":{"shadows":"#110820"},"grain":{"amount":12,"seed":2},
        "blur":{"radius":1},"motion":{"distance":6},"noise":{"amount":2},"invert":{}}
    for op, fields in cases.items():
        out=root/op
        run(out,{"input":str(base),"steps":[dict(op=op,opacity=0.7,**fields)]})
        compare("project/"+op,out/"result.comp",out/"result.png")
    others = {
        "mask":[{"op":"exposure","exposure":0.7,"mask":{"kind":"polygon","points":[[5,5],[105,10],[55,140]],"feather":6}}],
        "text":[{"op":"text","size":18,"content":"Layer","font":"Helvetica-Bold"}],
        "cloneOffset":[{"op":"place","path":str(base),"x":40,"rotation":12,"opacity":0.5,"blend":"Screen"}],
        "group":[{"op":"group","name":"G","opacity":0.4},{"op":"set","target":"card","parent":"G"}],
        "crop":[{"op":"crop","width":145,"height":105,"x":35,"y":18}],
        "resize":[{"op":"resize","width":140,"height":95}]}
    others.update({
        "turn":[{"op":"turn"}],
        "flip":[{"op":"flip","horizontal":False}],
        "duplicate":[{"op":"duplicate","target":"card","name":"B"}],
        "wrap":[{"op":"wrap","targets":["disk","card"],"name":"G"}],
        "merge":[{"op":"merge","targets":["disk","card"],"name":"Both"}],
        "autoLevels":[{"op":"autoLevels","mode":"Color"}],
        "line":[{"op":"shape","kind":"Line","width":160,"height":110,"lineWidth":7}],
        "colorRange":[{"op":"exposure","exposure":-1,"mask":{"kind":"colorRange","include":[[234,144,21]]}}],
        "magicWand":[{"op":"bw","mask":{"kind":"wand","at":[75,60]}}],
        "spot":[{"op":"spot","points":[[48,60],[52,63]],"diameter":12}],
        "gradientFill":[{"op":"gradientFill","points":[[50,80],[150,90]]}],
        "blurBrush":[{"op":"blurBrush","points":[[120,51],[155,77]],"radius":4}],
        "erase":[{"op":"stamp","name":"Edit"},{"op":"erase","target":"Edit","points":[[80,80]]}],
        "trim":[{"op":"set","target":"background","visible":False},{"op":"trim"}],
        "combo":[{"op":"bw","name":"Mono","mask":{"kind":"rect","x":0,"y":0,"width":100,"height":150}},
            {"op":"set","target":"Mono","mask":{"kind":"ellipse","x":50,"y":20,"width":100,"height":70,"combine":"subtract"}}]})
    for effect in ["stroke","shadow","innerShadow","innerGlow","outerGlow","overlay"]:
        others[effect]=[{"op":"set","target":"disk","effects":{effect:{"color":"#7121bc","opacity":0.7}}}]
    for name, steps in others.items():
        out=root/name
        run(out,dict(doc,steps=doc["steps"]+steps))
        compare("project/"+name,out/"result.comp",out/"result.png")
print(json.dumps(rows,indent=2))
sys.exit(int(any(r["different"] for r in rows)))
