"""Exchange one synthetic layered project between real engines, without user paths."""
import json
from pathlib import Path
import subprocess
import sys
from PIL import Image


def manifest(project):
    doc = json.loads((project / "manifest.json").read_bytes())
    assert doc["version"] == 14 and doc["colorSpace"] == "sRGB"
    base, adjustment = doc["layers"]
    assert base["name"] == "Paper" and base["imageFile"]
    assert adjustment["name"] == "反相" and adjustment["maskFile"] and adjustment["adjustment"]
    assert adjustment["id"] == doc["activeLayerID"]
    return [layer["id"] for layer in doc["layers"]]


def exchange(cli, output, source=None):
    recipe = dict(exports=["png", "comp"], masks=["反相"])
    if source:
        recipe["input"] = str(source.resolve())
    else:
        recipe.update(canvas=dict(width=64, height=48), steps=[
            dict(op="shape", name="Paper", color="#000000"),
            dict(op="invert", name="反相", mask=dict(kind="rect", x=0, y=0, width=32, height=48))
        ])
    command = [sys.executable, "-I", cli] if cli.suffix == ".py" else [cli]
    process = subprocess.run([*command, "run", "-", output],
                             input=json.dumps(recipe), capture_output=True, encoding="utf-8", timeout=90)
    assert process.returncode == 0, (process.stdout, process.stderr)
    report = json.loads(process.stdout)
    assert report["selections"][0]["coverage"] == 0.5, report
    ids = manifest(output / "result.comp")
    if source:
        assert ids == manifest(source)
    with Image.open(output / "result.png") as image:
        assert image.size == (64, 48)
        assert image.convert("RGBA").tobytes() == (b"\xff" * 128 + b"\x00\x00\x00\xff" * 32) * 48
    print(report["engine"], "v14 project OK, live masked invert and exact RGBA")


if __name__ == "__main__":
    exchange(*map(Path, sys.argv[1:]))
