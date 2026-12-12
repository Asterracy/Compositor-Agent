"""Lower the two local C kernels' Apple dispatch blocks to serial C11 loops.

Keep the original PatchMatch bands (including band-specific RNG seeds). A
failed allocation exits only its own band. Never edit the Mac sources.
"""
from pathlib import Path
import re
import sys


def convert(source, output):
    code = source.read_text(encoding="utf-8").replace("#include <dispatch/dispatch.h>", "")
    code = re.sub(r"static void in_(row_)?bands\(.*?\n}", "", code, flags=re.S)
    code = code.replace("__block int failed", "int failed").replace("failed = 1; return;", "failed = 1; continue;")
    code = re.sub(r"in_row_bands\(([^,]+), \^\(int band, int start, int end\) {", r"""
        for (int band=0;band<((\1)<32?1:16);++band) {
            int rows=\1, bands=rows<32?1:16, span=(rows+bands-1)/bands;
            int start=band*span,end=start+span<rows?start+span:rows;
            if(start>=end)continue;""", code)
    code = re.sub(r"in_bands\((\w+), \^\(size_t (\w+), size_t (\w+)\) {", r"""
        for (size_t band=0;band<((\1)<64?1:32);++band) {
            size_t bands=(\1)<64?1:32, span=((\1)+bands-1)/bands;
            size_t \2=band*span,\3=\2+span<(\1)?\2+span:(\1);
            if(\2>=\3)continue;""", code)
    code = re.sub(r"(?m)^(\s*)}\);$", r"\1}", code)
    if "dispatch_apply" in code or "^(" in code:
        raise ValueError(f"Untranslated block in {source.name}")
    (output / source.name).write_text(code, encoding="utf-8")


for name in ("PatchPixels.c", "DitherPixels.c"):
    convert(Path(sys.argv[1]) / name, Path(sys.argv[2]))
