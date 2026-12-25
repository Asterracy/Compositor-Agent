"""Run against the exact archives, outside the checkout, with real local inputs."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import signal
import subprocess
import sys
import tempfile
import time
from PIL import Image
from package import asset, base, mac, out, root, version, windows

sys.path.insert(0, str(root / "Agent/Windows"))
from fixture import dng
from exchange import exchange


def run(args, *, fail=False, data=None, env=None):
    p = subprocess.run(args, input=data, capture_output=True, encoding="utf-8", errors="replace",
                       timeout=240, env=env)
    if (p.returncode == 0) == fail:
        raise AssertionError((args[1:3], p.returncode, p.stdout[-1600:], p.stderr[-1600:]))
    return p.stdout


def command(cli, *args, recipe=None, fail=False):
    result = run([cli, *args], data=json.dumps(recipe) if recipe is not None else None, fail=fail)
    data = json.loads(result)
    assert (data.get("ok", True) is not False) != fail, data
    return data


def smoke(cli, tmp):
    assert command(cli, "doctor")["version"] == version
    caps = command(cli, "capabilities")
    schema = command(cli, "schema")
    extensions = schema["mac"]["operations"] if mac else []
    assert caps["engineAvailable"] and len(schema["ops"]) == 40 and len(caps["adjustments"]) == 12
    assert caps["operations"] == list(schema["ops"]) + extensions
    assert ("face" in caps["masks"]) == mac
    source = tmp / ("long-path-" * 12)
    source.mkdir()
    # Each component is shorter than 255 characters. The absolute path exceeds 260.
    source = source / ("中文照片 A B " + "z" * 115 + ".png")
    assert len(str(source)) > 260
    Image.new("RGB", (96, 72), (136, 136, 136)).save(source)
    before = hashlib.sha256(source.read_bytes()).digest()
    spec = dict(input=str(source), steps=[dict(op="camera", exposure=.5)],
                exports=["png","jpg","tiff","comp"], before=True)
    command(cli, "validate", "-", recipe=spec)
    dest = tmp / "成品 preview"
    command(cli, "run", "-", dest, recipe=spec)
    for suffix in ("png","jpg","tiff"):
        with Image.open(dest / ("result." + suffix)) as image:
            assert image.size == (96,72)
            assert image.convert("RGB").getpixel((40,32))[0] > 136
    replay = tmp / "回放"
    command(cli, "run", dest/"recipe.json", replay)
    with Image.open(dest/"result.png") as first, Image.open(replay/"result.png") as second:
        assert first.convert("RGBA").tobytes() == second.convert("RGBA").tobytes()
    for existing in (dest, source, dest/"result.comp"/"nested"):
        command(cli, "run", "-", existing, recipe=spec, fail=True)
    failure = command(cli, "run", "-", tmp/"bad", recipe=dict(spec,steps=[dict(op="unavailable")]), fail=True)
    assert failure["step"] == 0 and failure["error"]
    assert not (tmp/"bad").exists() and not list(tmp.glob(".compositor-*"))
    assert before == hashlib.sha256(source.read_bytes()).digest()
    print("Portable CLI OK, long path characters",len(str(source)),flush=True)
    if mac:
        # Interrupt the actual running CLI once its exclusive staging folder exists.
        interrupted = tmp / "interrupted"
        group = tmp / "interrupt.json"
        group.write_text(json.dumps({"exports": ["jpg"]}))
        process = subprocess.Popen([cli, "batch", group, interrupted, *([source]*50)],
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        try:
            deadline = time.monotonic() + 30
            while not list(tmp.glob(".compositor-*")):
                assert process.poll() is None and time.monotonic() < deadline
                time.sleep(.01)
            process.send_signal(signal.SIGINT)
            stdout, stderr = process.communicate(timeout=30)
            assert process.returncode == 130 and json.loads(stdout)["code"] == "interrupted", (stdout, stderr)
            assert not interrupted.exists() and not list(tmp.glob(".compositor-*"))
            print("Real SIGINT cleanup OK", flush=True)
        finally:
            if process.poll() is None:
                process.kill()
                process.wait()
    for example in (root/"examples").glob("*.json"):
        obj = json.loads(example.read_text(encoding="utf-8"))
        if example.stem == "batch":
            command(cli,"batch","-",tmp/"batch",source,dest/"result.jpg",recipe=obj)
        elif example.stem == "raw":
            continue
        else:
            if "input" in obj:
                obj["input"] = str(source)
            command(cli,"variants" if "variants" in obj else "run","-",tmp/example.stem,recipe=obj)
    raw = tmp/"传感器 RAW.dng"
    dng(raw, 2048, 1536, orientation=1)
    original = hashlib.sha256(raw.read_bytes()).digest()
    spec = json.loads((root/"examples/raw.json").read_text())
    spec.update(input=str(raw),preview=512)
    for mode in ("proxy","run"):
        target = tmp/mode
        start = time.monotonic()
        report = (command(cli,mode,"-",target,recipe=spec) if mode=="proxy" else
                  command(cli,mode,tmp/"proxy/recipe.json",target))
        size = report["width"],report["height"]
        print("Synthetic DNG",mode,size,round(time.monotonic()-start,3),"seconds",flush=True)
        if mode=="proxy":
            assert max(size)==512 and not (target/"result.jpg").exists()
            assert report["proxy"]["original"] == [2048, 1536], report["proxy"]
        else:
            assert size==(2048,1536) and (target/"result.jpg").is_file()
    # Keep output work comparable and alternate order after the first pair.
    # Every measurement includes a new CLI and engine process.
    for i, mode in enumerate(("preview","proxy","proxy","preview")):
        target = tmp / f"review-{i}"
        start = time.monotonic()
        report = command(cli, mode, "-", target, recipe=spec)
        elapsed = time.monotonic()-start
        expected = [512,384] if mode == "proxy" else [2048,1536]
        assert [report["width"],report["height"]] == expected
        assert report["stats"]["sampleSize"] == [512,384]
        assert (target/"preview.png").exists() and not list(target.glob("result*"))
        print("Synthetic DNG repeated",mode,round(elapsed,3),"seconds",flush=True)
    assert hashlib.sha256(raw.read_bytes()).digest()==original


def check(tmp):
    home = tmp/"工具 空格 Agent"
    dest = home/version
    cli = dest/("compositor.exe" if windows else "compositor")
    script = out/("install.ps1" if windows else "install.sh")
    def install(action, folder=out, fail=False):
        args = (["pwsh","-NoProfile","-File",script,"-Action",action,"-From",folder] if windows else
                ["/bin/bash",script,action,folder])
        run(args,fail=fail,env=dict(os.environ,COMPOSITOR_HOME=str(home)))
    broken = tmp/"corrupt"
    broken.mkdir()
    (broken/asset).write_bytes(b"not an archive")
    shutil.copy(out/"SHA256SUMS", broken)
    install("install",broken,fail=True)
    assert not dest.exists() and not list(home.glob(".staging.*"))
    old = home/"previous"
    old.mkdir()
    sentinel = old/"keep.txt"
    sentinel.write_bytes(b"previous installation")
    install("install")
    install("install",fail=True)
    install("verify")
    print("Installed portable package",version,flush=True)
    if sys.argv[1:] == ["exchange"]:
        exchange(cli, root/"build/exchange",root/"build/import.comp")
        install("uninstall")
        return
    smoke(cli,tmp)
    subprocess.run([sys.executable,root/"Agent/test.py",cli],check=True,timeout=360)
    subprocess.run([sys.executable,root/"Agent/test_mcp.py",dest/"server.py"],check=True,timeout=180)
    if mac:
        subprocess.run(["bash",root/"Agent/Tests/kernels.sh"],check=True,timeout=180)
        subprocess.run(["bash",root/"Agent/Tests/sensor.sh"],env=dict(os.environ,PYTHON=sys.executable),check=True,timeout=180)
        subprocess.run([sys.executable,root/"Agent/Tests/test_photo.py",cli],check=True,timeout=600)
    if windows:
        subprocess.run([sys.executable,root/"Agent/Windows/test_engine.py",dest/"cli.py"],check=True,timeout=240)
    exchange(cli, root/"build/exchange")
    unknown = dest/"private.txt"
    unknown.write_bytes(b"never remove user files")
    install("uninstall",fail=True)
    assert unknown.read_bytes() == b"never remove user files"
    unknown.unlink()
    install("uninstall")
    assert not dest.exists() and sentinel.read_bytes()==b"previous installation"
    install("install")
    install("uninstall")
    print("Install, hash refusal, coexistence, uninstall and reinstall OK",flush=True)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as temp:
        check(Path(temp).resolve())
