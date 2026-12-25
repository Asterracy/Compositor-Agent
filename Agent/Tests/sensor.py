"""Test the sensor reader independently of Apple RAW, using synthetic TIFF data."""
import ctypes as c
from pathlib import Path
import struct
import sys
import tempfile

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"Windows"))
from fixture import dng


class Settings(c.Structure):
    _fields_ = [(k,c.c_float) for k in "amount sigma texture banding color moire sharpen".split()] + [("iterations",c.c_int)]


class Report(c.Structure):
    _fields_ = [("sigma",c.c_float),("before",c.c_float),("loss",c.c_float),("samples",c.c_int)]


def check(path):
    data = bytearray(path.read_bytes())
    view = (c.c_char*len(data)).from_buffer(data)
    original = data[:]
    q = Settings(amount=0,sigma=.01,texture=.8)
    stats = Report()
    assert apply(view,len(data),q,c.byref(stats))==1 and data==original
    for length in [0,12,200,len(data)//2]:
        assert not apply(view,length,q,c.byref(stats)) and data==original
    q.amount = .8
    assert apply(view,len(data),q,c.byref(stats))==1
    assert stats.samples>500 and stats.loss<=stats.before
    for offset in (0,4,8):
        struct.pack_into("<I",data,offset,0xffffffff)
        assert not apply(view,len(data),q,c.byref(stats))
        data[:] = original
    print("Sensor plane and bounds verified",stats.samples)


apply = c.CDLL(sys.argv[1]).cp_bayer
apply.argtypes = [c.c_void_p,c.c_size_t,Settings,c.POINTER(Report)]
with tempfile.TemporaryDirectory() as folder:
    source=Path(folder)/"mosaic.dng"
    dng(source,256,192)
    check(source)
for filename in sys.argv[2:]:
    check(Path(filename))
