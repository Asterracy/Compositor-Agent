"""Stage in a fresh directory, verify notices and build a pair of ZIPs."""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import zipfile

from setup import checkout, root, sources

qt_sources = {
    "qtbase-src": ("qt/qtbase", "c07c2d5a527a644d36e7853d55132ae38921682f"),
    "qtimageformats-src": ("qt/qtimageformats", "3b6b1fb96041f1bc85a8f42593bef2ee7bcdca6c"),
}
here = Path(__file__).resolve().parent


def qt_notices():
    # Include Qt's own per-component notices, even for optional features.
    for module in qt_sources:
        for path in sorted((root / module / "src").rglob("qt_attribution.json")):
            records = json.loads(path.read_text(encoding="utf-8"), strict=False)
            for row in records if isinstance(records, list) else [records]:
                if row.get("QDocModule") not in ("qtcore", "qtgui", "qtimageformats"):
                    continue
                yield row["Name"]
                for field in ("Copyright", "License", "Homepage"):
                    if field in row:
                        value = row[field]
                        yield "\n".join(value) if isinstance(value, list) else value
                for name in row.get("LicenseFiles", []) + [row.get("LicenseFile"), row.get("CopyrightFile")]:
                    if name:
                        yield (path.parent / name).read_text(encoding="utf-8")
                yield "\n"


def archive(folder, dest):
    with zipfile.ZipFile(dest, "x", compression=zipfile.ZIP_DEFLATED) as z:
        for path in sorted(folder.rglob("*")):
            if path.is_file():
                info = zipfile.ZipInfo(path.relative_to(folder).as_posix())
                info.compress_type = zipfile.ZIP_DEFLATED
                z.writestr(info, path.read_bytes())
    with zipfile.ZipFile(dest) as z:
        if z.testzip() is not None:
            raise ValueError("Damaged ZIP")
    print(dest.name, dest.stat().st_size, hashlib.sha256(dest.read_bytes()).hexdigest())


def package(output):
    checkout({**sources, **qt_sources})
    output.mkdir(parents=True, exist_ok=False)
    with tempfile.TemporaryDirectory(dir=root) as tmp:
        stage = Path(tmp) / "runtime"
        source = Path(tmp) / "sources"
        source.mkdir()
        subprocess.run(["cmake", "--install", root / "native", "--config", "Release", "--prefix", stage],
                       check=True)
        for file in ("engine.exe", "Qt6Core.dll", "Qt6Gui.dll", "platforms/qoffscreen.dll",
                     "imageformats/qjpeg.dll", "imageformats/qtiff.dll", "msvcp140.dll", "vcruntime140.dll"):
            if not (stage / file).is_file():
                raise ValueError("Missing " + file)
        print("engine.exe bytes", (stage / "engine.exe").stat().st_size)
        licenses = stage / "licenses"
        licenses.mkdir()
        reference = root / "reference"
        shutil.copytree(reference / "dependencies/packaging/notices/Qt", licenses / "Qt")
        # The SDK-wide SBOM contains vendor build paths and unrelated modules.
        # Keep per-component attribution and the full applicable license texts.
        (licenses / "Qt-components.txt").write_text("\n".join(qt_notices()), encoding="utf-8")
        for item in ("LICENSE", "src/retouch/LICENSE", "src/editing_transform/LICENSE", "src/graphics/upstream/LICENSE"):
            shutil.copyfile(reference / item, licenses / ("CompositorWindows-" + item.replace("/", "-")))
        (licenses / "LibRaw").mkdir()
        for name in ("COPYRIGHT", "LICENSE.CDDL"):
            shutil.copy(root / "raw" / name, licenses / "LibRaw")
        shutil.copy(root / "json/LICENSE.MIT", licenses / "json-MIT.txt")
        for path in (here / "NOTICES.md", root.parent / "LICENSE", root.parent / "docs/windows.md"):
            shutil.copy(path, stage)
        # Exclude upstream test keys, test photos and unrelated desktop demos.
        scope = {
            "reference": ["LICENSE", "src", "scripts/libraw", "dependencies/packaging/notices", "dependencies.lock.json"],
            "json": ["single_include", "LICENSE.MIT", "LICENSES"],
            "qtbase-src": [".", ":(exclude)tests", ":(exclude)examples", ":(exclude).github"],
            "qtimageformats-src": [".", ":(exclude)tests"],
        }
        for name, (_, sha) in {**sources, **qt_sources}.items():
            subprocess.run(["git", "-C", root / name, "archive", "--format=tar",
                            "--output", source / (name + ".tar"), sha, "--", *scope.get(name, ["."])], check=True)
        subprocess.run(["git", "-C", root.parent, "archive", "--format=tar",
                        "--output", source / "agent.tar", "HEAD"], check=True)
        print("Installed bytes", sum(p.stat().st_size for p in stage.rglob("*") if p.is_file()))
        archive(stage, output / "Compositor-Agent-x64.zip")
        archive(source, output / "Sources.zip")


if __name__ == "__main__":
    package(Path(sys.argv[1]).resolve())
