"""Assemble the portable CLI, keep the native runtime separate and audit the result."""
from hashlib import sha256
import importlib.metadata
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import zipfile

root = Path(__file__).resolve().parents[1]
version = (root / "Agent/VERSION").read_text().strip()
base = f"Compositor-Agent-{version}"
windows = sys.platform == "win32"
mac = sys.platform == "darwin"
asset = base + ("-windows-x64.zip" if windows else "-macos-arm64.tar.gz")
build = root / "build"
out = build / "assets"
stage = build / "portable/compositor"
secret = re.compile(rb"-----BEGIN (?:[A-Z0-9]+ )*PRIVATE KEY-----|(?:gh[pousr]_|github_pat_)[A-Za-z0-9_]{30,}|AKIA[0-9A-Z]{16}")


def scan(path, data):
    if (path.name.lower() in (".env", ".ds_store", "credentials", "id_rsa") or
            path.suffix.lower() in {".pem",".pfx",".key",".p12",".dng",".nef",".mov",".mp4",".jpg",".heic",".psd",".pdb"}):
        raise ValueError(f"Unexpected private or media file {path.name}")
    for value in [str(root), str(Path.home()), os.environ.get("RUNNER_TEMP", "")]:
        if len(value) < 4:
            continue
        for form in {value, value.replace("\\","/"), value.replace("\\","\\\\")}:
            if any(form.encode(enc) in data for enc in ("utf-8", "utf-16-le")):
                raise ValueError(f"Build path embedded in {path.name}")
    if secret.search(data):
        raise ValueError(f"Possible secret in {path.name}")


def inventory():
    files = {}
    size = 0
    for p in sorted(stage.rglob("*")):
        name = p.relative_to(stage).as_posix()
        if p.is_symlink():
            link = os.readlink(p)
            if os.path.isabs(link) or not p.resolve(strict=True).is_relative_to(stage.resolve()):
                raise ValueError("External link " + name)
            files[name] = "link:" + link
        elif p.is_dir():
            files[name] = "directory"
        elif p.is_file():
            data = p.read_bytes()
            scan(p, data)
            files[name] = sha256(data).hexdigest()
            size += len(data)
        else:
            raise ValueError("Unexpected file " + name)
    index = stage / "inventory.json"
    index.write_bytes(json.dumps(dict(version=version, files=files), sort_keys=True).encode())
    print("Installed file bytes", size + index.stat().st_size)


def checksums():
    entries = []
    for p in sorted(out.iterdir()):
        if p.name != "SHA256SUMS":
            digest = sha256(p.read_bytes()).hexdigest()
            print(p.name, p.stat().st_size, digest)
            entries.append(f"{digest}  {p.name}\n")
    (out / "SHA256SUMS").write_bytes("".join(entries).encode("ascii"))


def zip_tree(directory, dest, prefix=""):
    with zipfile.ZipFile(dest, "x", zipfile.ZIP_DEFLATED) as z:
        for file in sorted(directory.rglob("*")):
            if file.is_file():
                z.write(file, prefix + file.relative_to(directory).as_posix())
    with zipfile.ZipFile(dest) as z:
        if z.testzip() is not None:
            raise ValueError("Damaged ZIP")


def assemble():
    out.mkdir(parents=True, exist_ok=False)
    args = [sys.executable, "-m", "PyInstaller", "--onedir", "--noupx", "--name", "compositor",
            "--distpath", build / "portable", "--workpath", build / "freeze-work",
            "--specpath", build / "freeze-work"]
    for module in ("ssl", "_ssl", "_hashlib", "tkinter", "unittest", "pydoc", "doctest"):
        args.extend(["--exclude-module", module])
    subprocess.run([*args, root / "Agent/cli.py"], check=True, cwd=root)
    if windows:
        with zipfile.ZipFile(build / "package/Compositor-Agent-x64.zip") as z:
            z.extractall(stage)
        shutil.copyfile(build / "package/Sources.zip", out / (base + "-sources.zip"))
    else:
        for name in ["engine","CameraRawTables.bin","CameraRawShadows.bin","NikonZ.json","COPYING.CC_BY-SA_3.0"]:
            shutil.copy2(root / "bin" / name, stage)
    for name in ["cli.py", "server.py", "schema.json", "VERSION"]:
        shutil.copyfile(root / "Agent" / name, stage / name)
    for name in ["LICENSE","THIRD_PARTY_NOTICES.md","docs/installation.md","docs/platforms.md"]:
        shutil.copy(root / name, stage)
    licenses = stage / "licenses/runtime"
    shutil.copytree(root / "release/licenses", licenses)
    for dist, doc in [("pyinstaller","COPYING.txt"), ("pyinstaller-hooks-contrib","LICENSE")]:
        package = importlib.metadata.distribution(dist)
        path = next(x for x in package.files if x.name == doc and ".dist-info/" in str(x))
        shutil.copy(path.locate(), licenses / (dist + ".txt"))
    if not all(p.stat().st_size > 300 for p in licenses.iterdir()):
        raise ValueError("Missing runtime notices")
    inventory()
    if windows:
        zip_tree(stage, out / asset)
    elif mac:
        with tarfile.open(out / asset, "x:gz", compresslevel=9) as archive:
            def metadata(item):
                item.uid = item.gid = 0
                item.uname = item.gname = ""
                return item
            for p in sorted(stage.iterdir()):
                archive.add(p, arcname=p.name, filter=metadata)
    else:
        raise ValueError("Unsupported release target")
    installer = "install.ps1" if windows else "install.sh"
    if version not in (root / installer).read_text():
        raise ValueError("Installer version mismatch")
    shutil.copy(root / installer, out)
    if windows:
        for name in ("THIRD_PARTY_NOTICES.md", "RELEASE_NOTES.md"):
            shutil.copy(root / name, out)
        skill = root / "skills/compositor-agent"
        if (skill/"references/schema.json").read_bytes() != (root/"Agent/schema.json").read_bytes():
            raise ValueError("Update the skill schema")
        for folder in (skill, root / "examples"):
            for path in folder.rglob("*"):
                if path.is_file():
                    scan(path, path.read_bytes())
        zip_tree(skill, out / (base + "-skill.zip"), "compositor-agent/")
        zip_tree(root / "examples", out / (base + "-examples.zip"), "examples/")
    checksums()


if __name__ == "__main__":
    assemble()
