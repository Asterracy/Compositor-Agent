#!/usr/bin/python3 -I
"""Local CLI for the native Compositor renderer. No network or background process."""
import ctypes
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

FROZEN = getattr(sys, "frozen", False)
ROOT = Path(sys.executable if FROZEN else __file__).resolve().parent
try:
    VERSION = (ROOT / "VERSION").read_text(encoding="ascii").strip()
except (OSError, UnicodeError):
    if __name__ == "__main__":
        print(json.dumps({"ok":False, "code":"incomplete_install", "error":"Missing or unreadable VERSION. Reinstall the complete package."}))
        sys.exit(1)
    raise
BINARY = "engine.exe" if os.name == "nt" else "engine"
ENGINE = ROOT / BINARY if FROZEN or (ROOT / BINARY).is_file() else ROOT.parent / "bin" / BINARY
HELP = f"""compositor-agent {VERSION} | Compositor 1.5.3 | native
  version                        release and protocol versions
  capabilities                   platform support and limits
  verify                         compare portable files to their inventory
  schema                         JSON recipe reference
  layers PROJECT.comp            read manifest without decoding pixels
  inspect INPUT                  dimensions, layer IDs, sampled histogram
  validate RECIPE                execute edits in memory without exporting
  run RECIPE NEW_DIR             verified outputs, preview, recipe, report
  proxy RECIPE NEW_DIR           draft RAW decode, full-size recipe for replay
  preview RECIPE NEW_DIR         just preview, regions and report
  proxy-variants RECIPE NEW_DIR  compare RAW drafts and keep final recipes
  proxy-batch RECIPE NEW_DIR INPUT...  preview RAW set at draft resolution
  batch RECIPE NEW_DIR INPUT...  apply the same steps to each input
  variants RECIPE NEW_DIR        compare named arrays of extra steps
  doctor                         native render and resource check
Use - for a UTF-8 JSON recipe on stdin. Paths inside a file resolve against
its directory. All writes go to a new directory. Steps use zero-based indexes.
"""

def capabilities():
    mac = sys.platform == "darwin"
    schema = json.loads((ROOT/"schema.json").read_text(encoding="utf-8"))
    return {
        "ok": True, "version": VERSION, "agentVersion": "2.0", "recipeVersion": schema["version"],
        "platform": sys.platform, "engineAvailable": ENGINE.is_file(), "projectFormat": 14,
        "commands": [line.split()[0] for line in HELP.splitlines() if line.startswith("  ")],
        "operations": list(schema["ops"]) + (schema["mac"]["operations"] if mac else []), "adjustments": list(schema["adjustments"]),
        "exports": ["comp","png","jpg","png16","tiff","tiff16","pdf","exr"],
        "masks": ["ellipse","rect","polygon","file","clear","colorRange","wand","sky"] +
                 (["person","face","skin","object","subject"] + schema["mac"]["masks"] if mac else []),
        "photo": schema["mac"]["photo"] if mac else None,
        "blendIf": mac, "scopes": schema["mac"]["scopes"] if mac else [],
        "limits": {"steps":256, "regions":32, "masks":32, "sources":32, "preview":[1,4096],
                   "proxy":[256,4096]},
        "raw": {"decoder":"Apple Core Image" if mac else "LibRaw",
                "temperature":[1000,50000] if mac else [2000,12000],
                "tint":[-200,200] if mac else [-150,150], "boost":mac, "check":"inspect.asShot"},
        "differences": (["Vision depends on OS and image content", "RAW support varies by camera"] if mac else
                        ["No Vision, face checks or selection refine", "SDR only, EXR export only",
                         "PSD/PSB merged 8-bit RGB only", "No B&W tint or preserveLuminosity:false",
                         "No shape smoothing, custom leading or inside stroke", "Sky is approximate"]),
        "guide":"Use validate for option combinations and doctor for a real render."
    }

def verify():
    manifest = json.loads((ROOT/"inventory.json").read_text(encoding="utf-8"))
    if manifest["version"] != VERSION:
        raise ValueError("Wrong inventory version")
    expected = manifest["files"]
    seen = set()
    for file in ROOT.rglob("*"):
        name = file.relative_to(ROOT).as_posix()
        if getattr(file, "is_junction", lambda: False)():
            raise ValueError("Unexpected junction")
        if file.is_symlink():
            value = "link:" + os.readlink(file)
        elif file.is_dir():
            value = "directory"
        elif name == "inventory.json":
            continue
        elif file.is_file():
            value = hashlib.sha256(file.read_bytes()).hexdigest()
        else:
            raise ValueError("Invalid package member")
        if expected.get(name) != value:
            raise ValueError("Extra or changed package member: " + name)
        seen.add(name)
    if seen != set(expected):
        raise ValueError("Incomplete installation")
    return {"ok": True, "version": VERSION, "verifiedEntries": len(seen)}

def unique(items):
    result = {}
    for k, v in items:
        if k in result:
            raise ValueError("Duplicate key " + k)
        result[k] = v
    return result

def path(value, base):
    if not isinstance(value, str) or not value.strip():
        raise ValueError("Expected a local file path")
    p = (base / Path(value).expanduser()).resolve(strict=True)
    if not p.is_file() and not (p.is_dir() and p.suffix.lower() == ".comp"):
        raise ValueError("Expected a regular file or .comp package")
    return str(p)

def resolve_paths(value, resolve):
    if isinstance(value, dict):
        for key, item in value.items():
            if key == "path":
                value[key] = resolve(item)
            else:
                resolve_paths(item, resolve)
    elif isinstance(value, list):
        for item in value:
            resolve_paths(item, resolve)


def prepare(spec, base):
    if not isinstance(spec, dict) or any(key.startswith("_") for key in spec):
        raise ValueError("Expected a recipe object")
    if "input" in spec:
        spec["input"] = path(spec["input"],base)
    if not isinstance(spec.get("steps", []), list):
        raise ValueError("Expected an array of steps")
    if len(spec.get("steps", [])) > 256:
        raise ValueError("Expected at most 256 steps")
    for i, s in enumerate(spec.get("steps", [])):
        if not isinstance(s, dict):
            raise ValueError("Expected an object at step " + str(i))
    resolve_paths(spec, lambda x: path(x,base))
    return spec

class EngineError(Exception):
    def __init__(self, detail):
        self.detail = detail

def engine(spec, mode, directory=None):
    proc = subprocess.run([str(ENGINE)], cwd=directory, capture_output=True, encoding="utf-8",
        input=json.dumps(dict(spec,_mode=mode),allow_nan=False), timeout=1800)
    try:
        answer = json.loads(proc.stdout)
    except ValueError:
        raise ValueError(f"Native engine exited {proc.returncode}. {proc.stderr[-500:]}")
    if proc.returncode or not answer.get("ok"):
        raise EngineError(answer)
    answer["version"] = VERSION
    return answer

def save(directory, name, obj):
    with (directory/name).open("x", encoding="utf-8") as f:
        json.dump(obj, f, ensure_ascii=False, indent=2, allow_nan=False)
        f.write("\n")

def adaptive_matches(report):
    return {node["id"]:node["match"] for node in report.get("nodes",[])
            if "id" in node and "plan" in node.get("match",{})}

def matched_recipe(spec, matches):
    # Freeze only automatic matches. Flatten the selected version so replay
    # cannot reintroduce removed reference paths through a history patch.
    def patch(base, changes):
        out = dict(base)
        for key, value in changes.items():
            if value is None:
                out.pop(key, None)
            elif isinstance(value,dict) and isinstance(base.get(key),dict):
                out[key] = patch(base[key], value)
            else:
                out[key] = value
        return out
    options = dict(spec["photo"])
    options.pop("cacheFrom",None)
    history = options.pop("history",[])
    version = options.pop("version",len(history))
    steps = list(spec["steps"])
    frozen = dict(spec,steps=steps,photo=options)
    ids = {s.get("id",f"node-{i+1}"):i for i,s in enumerate(steps)}
    for change in history[:version]:
        if change["node"] == "source":
            frozen = patch(frozen,change["changes"])
        else:
            i = ids[change["node"]]
            steps[i] = patch(steps[i],change["changes"])
    for node, result in matches.items():
        i = ids[node]
        steps[i] = {k:v for k,v in steps[i].items()
                    if k not in ("anchor","references","color","tone","texture","skin")}
        steps[i]["plan"] = result["plan"]
    return frozen

def render(spec, directory, mode="run", anchors=None):
    request = dict(spec)
    if "exports" in spec:
        formats = spec["exports"]
        allowed = {"comp","png","png16","tiff","tiff16","jpg","exr","pdf"}
        if (not isinstance(formats,list) or any(not isinstance(x,str) or x not in allowed for x in formats)
                or len(formats) != len(set(formats))):
            raise ValueError("Unknown or duplicate export format")
    if mode in ("proxy","preview"):
        request["exports"] = []
    if mode=="proxy":
        request["_proxy"] = request.get("preview",1200)
        for field in ("regions", "sources"):
            values = request.pop(field, [])
            if not isinstance(values, list) or len(values) > 32:
                raise ValueError(f"Expected at most 32 {field}")
            if field == "sources" and not all(isinstance(x, str) and x for x in values):
                raise ValueError("Invalid source reference")
            if field == "regions" and not all(isinstance(r, list) and len(r) == 4
                    and all(type(n) is int and 0 <= n <= 30000 for n in r) and min(r[2:]) > 0 for r in values):
                raise ValueError("Invalid replay region")
    if (spec.get("steps") or "photo" in spec) and "input" in spec:
        request.setdefault("assess",True)
    # One set of reference measurements per batch. Never modify recipe.json.
    reusable = anchors is not None and isinstance(spec.get("photo"),dict) and not spec["photo"].get("history")
    if reusable and anchors:
        request["steps"] = list(spec.get("steps",[]))
        for i, step in enumerate(request["steps"]):
            key = step.get("id",f"node-{i+1}")
            if key in anchors and step.get("op") == "match" and "references" in step:
                node = dict(step,anchor=anchors[key])
                del node["references"]
                request["steps"][i] = node
    result = engine(request,"run",directory)
    matches = adaptive_matches(result)
    if matches:
        save(directory,"matched.json",matched_recipe(spec,matches))
        if reusable:
            anchors.update({k:v["anchor"] for k,v in matches.items()})
    if mode == "proxy" and (spec.get("regions") or spec.get("sources")):
        result.setdefault("warnings", []).append("Regions and sources are deferred to full replay.")
    save(directory,"recipe.json",spec)
    result["files"] = sorted([x.name for x in directory.iterdir()] + ["report.json"])
    save(directory,"report.json",result)
    return result

def publish(destination, generate):
    dest = Path(destination).expanduser().absolute()
    if dest.name in ("", ".", "..") or (os.name == "nt" and
            (":" in dest.name or dest.name.rstrip(" .") != dest.name or dest.is_reserved())):
        raise ValueError("Invalid output directory")
    dest = dest.parent.resolve(strict=True) / dest.name
    if os.path.lexists(dest):
        raise ValueError("Output exists. Choose a fresh directory: "+str(dest))
    parent = dest.parent.resolve(strict=True)
    if any(p.suffix.lower()==".comp" for p in (parent,*parent.parents)):
        raise ValueError("Refusing to write inside a .comp package")
    temp = Path(tempfile.mkdtemp(dir=parent,prefix=".compositor-"))
    try:
        answer = generate(temp)
        # All three operations are same-volume and exclusive even for empty directories.
        if os.name == "nt":
            os.rename(temp, dest)  # MoveFileExW without MOVEFILE_REPLACE_EXISTING
        else:
            libc = ctypes.CDLL(None, use_errno=True)
            src, dst = os.fsencode(temp), os.fsencode(dest)
            if sys.platform == "darwin":
                status = libc.renamex_np(src, dst, 4)  # RENAME_EXCL
            else:
                status = libc.renameat2(-100, src, -100, dst, 1)  # RENAME_NOREPLACE
            if status:
                raise OSError(ctypes.get_errno(), os.strerror(ctypes.get_errno()))
        temp = None
        return dict(answer,output=str(dest))
    finally:
        if temp is not None:
            shutil.rmtree(temp,ignore_errors=True)

def main(args):
    if not args or args[0] in ("-h","--help","help"):
        print(HELP)
        return
    if args in (["version"], ["--version"]):
        return {"ok":True, "version":VERSION, "agentVersion":"2.0", "recipeVersion":2}
    if args == ["capabilities"]:
        return capabilities()
    if args == ["verify"]:
        return verify()
    draft_group = args[0] in ("proxy-batch","proxy-variants")
    cmd = args[0].removeprefix("proxy-") if draft_group else args[0]
    if cmd == "schema" and len(args)==1:
        return json.loads((ROOT/"schema.json").read_text(encoding="utf-8"))
    if cmd == "doctor" and len(args)==1:
        spec = {"canvas":{"width":32,"height":24},"steps":[{"op":"shape","color":"#888888"},{"op":"camera","exposure":0.5}]}
        result = engine(spec,"inspect")
        if result["stats"]["meanRGB"][0] <= 136:
            raise ValueError("Camera Raw self-test failed")
        return {"ok":True,"version":VERSION,"agentVersion":result["agentVersion"],"engine":result["engine"],"projectFormat":result["projectFormat"],"cameraRaw":True}
    if cmd == "layers" and len(args)==2:
        local = path(args[1],Path.cwd())
        if not local.lower().endswith(".comp"):
            raise ValueError("layers expects a .comp project")
        return engine({"input":local},"layers")
    if cmd == "inspect" and len(args)==2:
        return engine({"input":path(args[1],Path.cwd())},"inspect")
    if not ((cmd=="validate" and len(args)==2) or (cmd in ("run","preview","proxy","variants") and len(args)==3)
            or (cmd=="batch" and len(args)>=4)):
        raise ValueError(HELP)
    source = args[1]
    base = Path.cwd() if source=="-" else Path(source).resolve().parent
    spec = json.loads(sys.stdin.read() if source=="-" else Path(source).read_text(encoding="utf-8"),object_pairs_hook=unique)
    if not isinstance(spec,dict):
        raise ValueError("Expected a recipe object")
    if cmd in ("batch","variants"):
        jobs = []
        if cmd=="batch":
            if "input" in spec or "canvas" in spec:
                raise ValueError("Omit input and canvas in a batch template")
            for arg in args[3:]:
                jobs.append((Path(arg).name,dict(spec,input=path(arg,Path.cwd()))))
        else:
            variants = spec.pop("variants",None)
            if not isinstance(variants,dict) or not variants:
                raise ValueError("Expected variants mapping names to arrays of steps")
            if not isinstance(spec.get("steps", []), list):
                raise ValueError("Expected an array of steps")
            for label, extra in variants.items():
                if not isinstance(extra, list):
                    raise ValueError("Each variant must contain an array of steps")
                jobs.append((label,dict(spec,steps=spec.get("steps",[])+extra)))
        def group(directory):
            summary = []
            anchors = {} if cmd=="batch" else None
            reviewed = []
            for i,(label,job) in enumerate(jobs):
                child = directory/f"{i:03}"
                child.mkdir()
                try:
                    item = render(prepare(job,base),child,"proxy" if draft_group else "run",anchors)
                except (OSError, ValueError) as exc:
                    raise EngineError({"ok":False, "job":i, "error":str(exc)}) from exc
                except EngineError as exc:
                    exc.detail["job"] = i
                    raise
                summary.append({"label":label,"directory":child.name,"stats":item["stats"],"warnings":item["warnings"],"quality":item.get("quality")})
                matches = adaptive_matches(item)
                if matches:
                    summary[-1]["matches"] = {k:{field:v[field] for field in ("exposureDelta","reviewScore","flags")}
                                               for k,v in matches.items()}
                    flags = sorted({flag for value in matches.values() for flag in value["flags"]})
                    reviewed.append({"label":label, "directory":child.name,"flags":flags,
                                     "score":max(value["reviewScore"] for value in matches.values())})
            if reviewed:
                save(directory,"consistency.json",{"anchors":anchors,"photos":reviewed,
                     "review": sorted([row for row in reviewed if row["flags"]],key=lambda row:-row["score"])})
            if len(summary) <= 20:
                # Use Compositor itself to assemble the numbered contact sheet.
                columns = min(3,len(summary))
                steps = [{"op":"shape","color":"#15171b"}]
                for i, info in enumerate(summary):
                    x,y = (i % columns)*480,(i // columns)*360
                    w,h = info["stats"]["sampleSize"]
                    scale = min(456/w,300/h)
                    steps.extend([{"op":"place","path":str(directory/info["directory"]/"preview.png"),
                                   "x":x+(480-w*scale)/2,"y":y+12+(300-h*scale)/2,"w":max(1,w*scale),"h":max(1,h*scale)},
                                  {"op":"text","content":info["directory"],"x":x+4,"y":y+308,
                                   "font":"Helvetica-Bold","size":16}])
                sheet = {"canvas":{"width":columns*480,"height":360*((len(summary)+columns-1)//columns)},
                         "exports":[],"steps":steps,"preview":3000}
                with tempfile.TemporaryDirectory(dir=directory) as tmp:
                    engine(sheet,"run",Path(tmp))
                    (Path(tmp)/"preview.png").rename(directory/"compare.png")
            save(directory,"index.json",summary)
            return {"ok":True,"version":VERSION,"jobs":summary}
        return publish(args[2],group)
    prepare(spec,base)
    if cmd=="validate":
        return engine(spec,"validate")
    return publish(args[2],lambda directory:render(spec,directory,cmd))

if __name__=="__main__":
    if sys.stdin is not None:
        sys.stdin.reconfigure(encoding="utf-8")
    sys.stdout.reconfigure(encoding="utf-8")
    try:
        data = main(sys.argv[1:])
        if data is not None:
            print(json.dumps(data,ensure_ascii=False,allow_nan=False))
    except KeyboardInterrupt:
        print(json.dumps({"ok":False, "code":"interrupted", "version":VERSION, "error":"Operation interrupted"}))
        sys.exit(130)
    except Exception as e:
        failure = e.detail if isinstance(e,EngineError) else {"ok":False,"error":str(e)}
        failure.setdefault("version", VERSION)
        failure.setdefault("code", "engine_error" if isinstance(e, EngineError) else
                           "io_error" if isinstance(e, OSError) else "invalid_request")
        print(json.dumps(failure,ensure_ascii=True))
        sys.exit(1)
