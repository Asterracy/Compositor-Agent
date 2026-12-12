"""Fetch immutable sources into the ignored build tree. No desktop build."""
from pathlib import Path
import hashlib
import subprocess
import sys
import urllib.request

root = Path(__file__).resolve().parents[2] / "build"
sources = {
    "reference": ("Cengokill/CompositorWindows", "95f2e8839686c3be665c7c5b763401b6cecb8653"),
    "raw": ("LibRaw/LibRaw", "b93f6e45c194f5df9b02a43b1af9a54b4f41f33f"),
    "json": ("nlohmann/json", "55f93686c01528224f448c19128836e7df245f72"),
}
qt = ("https://download.qt.io/online/qtsdkrepository/windows_x86/desktop/qt6_683/qt6_683/"
      "qt.qt6.683.win64_msvc2022_64/6.8.3-0-202503201308qtbase-Windows-Windows_11_23H2-"
      "MSVC2022-Windows-Windows_11_23H2-X86_64.7z")
digest = "41688269fac0565db956c66d9eecae777d16197e0c02cd81b88640c1f5d73d3f"

def checkout(sources):
    root.mkdir(exist_ok=True)
    for directory, (repo, sha) in sources.items():
        path = root / directory
        git = ["git", "-C", str(path)]
        if not path.exists():
            subprocess.run(["git", "init", str(path)], check=True)
        if subprocess.run(git + ["cat-file", "-e", sha], capture_output=True).returncode:
            subprocess.run(git + ["fetch", "--depth=1", f"https://github.com/{repo}.git", sha], check=True)
        if subprocess.run(git + ["rev-parse", "--verify", "HEAD"], capture_output=True).returncode:
            subprocess.run(git + ["checkout", "--detach", sha], check=True)
        if (subprocess.check_output(git + ["rev-parse", "HEAD"]).decode().strip() != sha
                or subprocess.check_output(git + ["status", "--porcelain"])):
            raise SystemExit(f"Expected clean {repo} at {sha} in {directory}")


def prepare():
    checkout(sources)
    if sys.platform == "win32":
        formats = qt.replace("qt.qt6.683.win64", "qt.qt6.683.addons.qtimageformats.win64").replace("qtbase-", "qtimageformats-")
        unpack("qtbase.7z", qt, digest)
        unpack("qtimageformats.7z", formats, "55f4d6aeb3270da0d3f88318e704aadf73dbd4c64b6dd17811cc5988062a5cd0")


def unpack(name, url, expected):
    archive = root / name
    if not archive.exists():
        urllib.request.urlretrieve(url, archive)
    if hashlib.sha256(archive.read_bytes()).hexdigest() != expected:
        raise SystemExit(f"Wrong {name} checksum")
    subprocess.run(["7z", "x", "-y", "-bso0", str(archive), "-o" + str(root / "qt")], check=True)


if __name__ == "__main__":
    prepare()
