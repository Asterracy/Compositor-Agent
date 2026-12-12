"""Optional local RAW smoke test. The supplied fixture stays outside the repository."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import time

cli = Path(__file__).resolve().with_name("cli.py")
source = Path(sys.argv[1]).resolve(strict=True)
original = hashlib.sha256(source.read_bytes()).digest()
spec = {"input": str(source), "preview": 1200, "exports": ["jpg"],
        "steps": [{"op":"camera","highlights":-19,"shadows":8,"vibrance":5}]}

with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    for mode in ("proxy", "preview", "run"):
        out = root / mode
        recipe = root / "proxy" / "recipe.json" if mode == "run" else "-"
        start = time.monotonic()
        proc = subprocess.run([sys.executable,"-I",cli,mode,recipe,out], encoding="utf-8", input=json.dumps(spec),
                              capture_output=True, timeout=300)
        if proc.returncode:
            raise RuntimeError(proc.stdout)
        d = json.loads(proc.stdout)
        size = (d["width"], d["height"])
        print(mode, size, round(time.monotonic()-start, 3), "seconds")
        if mode == "proxy":
            assert max(size) <= spec["preview"]
            assert json.loads((out/"recipe.json").read_text(encoding="utf-8")) == spec
        elif mode == "preview":
            full = size
        else:
            assert size == full
        assert (out/"result.jpg").exists() == (mode == "run")
        assert (out/"preview.png").is_file()
assert hashlib.sha256(source.read_bytes()).digest() == original
