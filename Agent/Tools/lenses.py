"""Regenerate the separately licensed compact Nikon Z table, using a local XML copy."""
from pathlib import Path
import hashlib
import json
import sys
import xml.etree.ElementTree as ET

REVISION = "4305b30012fc9fff7fe167dafd140116837be698"
DIGEST = "c8361885b002681e3cee4cf91d47938033f11f5a4d5ff0ef60d062a71cd1a03b"
source = Path(sys.argv[1]).read_bytes()
if hashlib.sha256(source).hexdigest()!=DIGEST:
    raise SystemExit("Expected Lensfun data/db/mil-nikon.xml at "+REVISION)
lenses = {}
for lens in ET.fromstring(source).findall("lens"):
    if lens.findtext("mount")!="Nikon Z":
        continue
    name = lens.findtext("model")
    assert name not in lenses
    entry = dict(crop=float(lens.findtext("cropfactor")),distortion=[],tca=[],vignetting=[])
    for el in lens.find("calibration"):
        model,attrs = {"distortion":("ptlens","focal a b c"),"tca":("poly3","focal br cr vr bb cb vb"),
                       "vignetting":("pa","focal aperture distance k1 k2 k3")}[el.tag]
        assert el.attrib["model"] == model
        entry[el.tag].append([float(el.get(k,1 if k in ("vr","vb") else 0)) for k in attrs.split()])
    lenses[name] = entry
document = dict(source="Lensfun contributors, mil-nikon.xml "+REVISION,license="CC BY-SA 3.0",lenses=lenses)
path = Path(__file__).resolve().parents[1]/"Profiles"/"NikonZ.json"
path.write_text(json.dumps(document,separators=(",",":"),sort_keys=True)+"\n",encoding="utf-8")
