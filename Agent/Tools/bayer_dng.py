# /// script
# requires-python = ">=3.10,<3.14"
# dependencies = ["rawpy==0.25.1","numpy==2.3.2","tifffile==2025.6.11"]
# ///
"""Optional local bridge for LibRaw-supported compressed Bayer files.
Write a new uncompressed sensor DNG. Keep the source for maker notes, lens
profiles, masked pixels, other native metadata and camera-specific corrections.
"""
import argparse
import json
from pathlib import Path
import numpy as np
import rawpy
import tifffile


def make(source, output, matrix=None):
    with rawpy.imread(str(source)) as raw:
        pattern = raw.raw_colors_visible[:2,:2].copy()
        colors = [b"RGB".find(raw.color_desc[i:i+1]) for i in pattern.flat]
        if raw.raw_pattern is None or raw.raw_pattern.shape != (2,2) or sorted(colors)!=[0,1,1,2]:
            raise ValueError("Need a three-color Bayer raw")
        data = raw.raw_image_visible.copy()
        if data.ndim!=2 or data.dtype!=np.uint16 or not raw.white_level:
            raise ValueError("Expected 16-bit unpacked samples with a white point")
        cm = np.asarray(matrix if matrix is not None else raw.rgb_xyz_matrix[:3],dtype=float)
        if cm.shape!=(3,3) or not np.isfinite(cm).all() or abs(np.linalg.det(cm))<1e-7 or np.max(np.abs(cm))>16:
            raise ValueError("Supply a valid D65 XYZ-to-camera matrix with --matrix")
        wb = np.array(raw.camera_whitebalance[:3])
        if not np.isfinite(wb).all() or min(wb)<=0:
            raise ValueError("Missing as-shot white balance")
        orientation = {0:1,3:3,5:8,6:6}[raw.sizes.flip]
        black = [raw.black_level_per_channel[i] for i in pattern.flat]
        white = raw.white_level
    def rational(values):
        return tuple(n for v in values for n in (int(round(v*1000000)),1000000))
    model = "Compositor Bayer"
    primary = [(274,"H",1,orientation),(50706,"B",4,(1,4,0,0)),(50707,"B",4,(1,1,0,0)),
               (50708,"s",0,model),(50721,"2i",9,rational(cm.flat)),(50778,"H",1,21),
               (50728,"2I",3,rational(wb[1]/wb))]
    sensor = [(33421,"H",2,(2,2)),(33422,"B",4,colors),(50710,"B",3,(0,1,2)),
              (50711,"H",1,1),(50713,"H",2,(2,2)),(50714,"H",4,black),(50717,"I",1,white)]
    stride = max(1,max(data.shape)//320)*2
    thumb = np.sqrt(data[::stride,::stride].astype(float)/white)
    preview = np.repeat(np.clip(thumb*255,0,255).astype("u1")[:,:,None],3,axis=2)
    with output.open("xb") as stream, tifffile.TiffWriter(stream,byteorder="<") as writer:
        writer.write(preview,photometric="rgb",metadata=None,subfiletype=1,subifds=1,extratags=primary)
        writer.write(data,photometric=32803,metadata=None,extratags=sensor,rowsperstrip=128)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source",type=Path)
    parser.add_argument("output",type=Path)
    parser.add_argument("--matrix",type=Path,help="D65 XYZ-to-camera 3x3 matrix JSON file")
    args = parser.parse_args()
    if args.output.suffix.lower() != ".dng":
        parser.error("Use a new .dng destination")
    make(args.source,args.output,json.loads(args.matrix.read_text()) if args.matrix else None)
