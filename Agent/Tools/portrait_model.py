"""Opt-in download of the supported, external MediaPipe segmentation model."""
import hashlib
from pathlib import Path
import sys
import urllib.request

NAME = "selfie_multiclass_256x256.tflite"
URL = "https://storage.googleapis.com/mediapipe-models/image_segmenter/selfie_multiclass_256x256/float32/1/" + NAME
SHA = "c6748b1253a99067ef71f7e26ca71096cd449baefa8f101900ea23016507e0e0"

if __name__ == "__main__":
    path = Path(sys.argv[1] if len(sys.argv)>1 else NAME)
    with urllib.request.urlopen(URL,timeout=90) as response:
        model = response.read(16371838)
    if hashlib.sha256(model).hexdigest()!=SHA:
        raise SystemExit("Unexpected model digest")
    with path.open("xb") as file:
        file.write(model)
    print(path.resolve())
