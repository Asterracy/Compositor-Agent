"""Test the sensor reader independently of Apple RAW, using synthetic TIFF data."""
import ctypes as c
from pathlib import Path
import struct
import sys
import tempfile
import numpy as np

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"Windows"))
from fixture import dng


class Settings(c.Structure):
    _fields_ = [(k,c.c_float) for k in "amount sigma texture banding color moire sharpen".split()] + [("iterations",c.c_int)]


class Report(c.Structure):
    _fields_ = [("sigma",c.c_float),("before",c.c_float),("loss",c.c_float),("samples",c.c_int)]


class Sensor(c.Structure):
    _fields_ = [(k,c.c_int) for k in ("w","h","orientation")] + [(k,c.c_float) for k in ("white","r","g","b")]


class Frame(c.Structure):
    _fields_ = [("data",c.c_void_p),("w",c.c_int),("h",c.c_int)]


def reconstruct(path,check_ramp,amount=.8,sigma=.002):
    data=path.read_bytes()
    meta = Sensor()
    assert sensor(data,len(data),c.byref(meta))
    wb = np.array([meta.r,meta.g,meta.b],dtype="f")
    q = Settings(amount=amount,sigma=sigma,texture=.8)
    stats = Report()
    rgb = np.zeros((meta.h,meta.w,4),dtype="f")
    out = Frame(rgb.ctypes.data,meta.w,meta.h)
    assert joint(data,len(data),out,q,6504,wb.ctypes.data,c.byref(stats))
    assert np.isfinite(rgb).all() and np.all(rgb[:,:,3]==1)
    assert path.read_bytes()==data
    if check_ramp:
        ramp=np.broadcast_to((2000+np.arange(256)*23000/256)/65535,(192,256))
        target = [ramp,ramp[:,::-1],ramp[::-1,::-1],ramp[::-1],ramp.T,ramp.T[:,::-1],
                  ramp.T[::-1,::-1],ramp.T[::-1]][meta.orientation-1]
        for k in range(3):
            np.testing.assert_allclose(rgb[:,:,k],target,atol=.003)
    return rgb


def color_noise(folder):
    w,h=384,256
    y,x=np.mgrid[:h,:w]
    # Synthetic linear P3 patches with sharp boundaries, ramps and a fine texture.
    target=np.stack([.14+.35*(x//73%2),.22+.15*y/h,.2+.33*(y//59%2)],axis=-1)
    target+=.03*np.sin(x[:,:,None]*.35+y[:,:,None]*.08)
    xyz=np.array([[.48657095,.26566769,.19821729],[.22897456,.69173852,.07928691],[0,.04511338,1.04394437]])
    camera=np.array([[.9,-.15,-.05],[-.3,1.2,.1],[-.05,.15,.65]])@xyz
    camera /= camera.sum(axis=1,keepdims=True)
    codes = (target@camera.T)*np.array([.5,1,2/3])
    rng = np.random.default_rng(1443)
    sigma=.012
    for i,pattern in enumerate(([0,1,1,2],[1,0,2,1],[1,2,0,1],[2,1,1,0])):
        source=folder/f"color-{i}.dng"
        dng(source,w,h,1)
        data=bytearray(source.read_bytes())
        pos=data.index(struct.pack("<HHI4B",33422,1,4,0,1,1,2))+8
        data[pos:pos+4]=bytes(pattern)
        channel=np.asarray(pattern)[2*(y%2)+x%2]
        values=codes[y,x,channel]+rng.normal(0,sigma,(h,w))
        data[-w*h*2:]=np.clip(np.rint(values*65535),0,65535).astype("<u2").tobytes()
        source.write_bytes(data)
        a,b=[reconstruct(source,False,amount,sigma)[:,:,:3] for amount in (0,.85)]
        error=np.mean((a-target)**2)
        result=np.mean((b-target)**2)
        gain=10*np.log10(error/result)
        interior=np.logical_and(x%73>5,x%73<67)&(y%59>5)&(y%59<53)
        bias=np.max(abs((b-target)[interior].mean(axis=0)))
        print("Joint CFA",i,"SNR gain %.2f dB, absolute interior bias %.6f"%(gain,bias))
        assert gain>1 and bias<.005
        assert np.mean(b[:,68:71,0])+.22<np.mean(b[:,76:79,0])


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


def check_profile(lib):
    from profiles import profile,CAMERA
    class Details(c.Structure):
        _fields_=[(k,c.c_int) for k in ("lights","forward","hueMap","look","points","hdr")]+[("offset",c.c_float)]
    apply=lib.cp_dcp
    apply.argtypes=[c.c_char_p,c.c_size_t,c.c_float,c.c_int,c.c_void_p,Frame,c.c_void_p,c.POINTER(Details)]
    base=np.array(CAMERA,dtype="f")
    chart=np.array([[[.25,.25,.25,1],[.5,.5,.5,1],[2,2,2,1],[.60,.25,.04,1]]],dtype="f")
    def run(data,kelvin=6504,only=0,code=1):
        image=chart.copy()
        matrix=np.zeros(12,dtype="f")
        report=Details()
        status=apply(data,len(data),kelvin,only,base.ctypes.data,Frame(image.ctypes.data,4,1),matrix.ctypes.data,c.byref(report))
        assert status==code,(code,status)
        if code!=1:
            np.testing.assert_array_equal(image,chart)
        return image,report
    for order in ["<",">"]:
        data=profile(order=order,curve=True)
        image,report=run(data)
        np.testing.assert_allclose(image[0,:3,1],[.36,.58,1],atol=1e-5)
        assert report.points==4
        for k in range(len(data)):
            run(data[:k],code=0)
        run(profile(order=order,curve=True,bad=True),code=0)
        run(profile(order=order,unknown=True),code=-1)
        image,_=run(profile(order=order,unknown=True),only=1)
        np.testing.assert_allclose(image,chart,atol=1e-6)
    image,_=run(profile(offset=-1))
    np.testing.assert_allclose(image[:,:,:3],chart[:,:,:3]*.5,atol=1e-6)
    data=profile(dual=True,table=True)
    a,rep=run(data,2856)
    b,_=run(data,6504)
    mid,_=run(data,2/(1/2856+1/6504))
    assert rep.lights==2 and rep.hueMap==1 and a[0,3,2]>b[0,3,2]
    np.testing.assert_allclose(mid,(a+b)/2,atol=1e-5)
    image,rep=run(profile(forward=True,dual=True,table=True,look=True,curve=True,hdr=True))
    assert rep.forward and rep.look and rep.hdr and np.isfinite(image).all()
    np.testing.assert_allclose(image[0,:3,0],image[0,:3,2],atol=1e-4)
    assert image[0,2,0]>1
    print("DCP byte orders, truncation, profile matrices, tables, curve, exposure and HDR verified")


lib=c.CDLL(sys.argv[1])
check_profile(lib)
joint = lib.cp_joint
joint.argtypes = [c.c_char_p,c.c_size_t,Frame,Settings,c.c_float,c.c_void_p,c.POINTER(Report)]
sensor = lib.cp_sensor
sensor.argtypes = [c.c_char_p,c.c_size_t,c.POINTER(Sensor)]
apply = lib.cp_bayer
apply.argtypes = [c.c_void_p,c.c_size_t,Settings,c.POINTER(Report)]
with tempfile.TemporaryDirectory() as folder:
    source=Path(folder)/"mosaic.dng"
    dng(source,256,192)
    check(source)
    for orientation in range(1,9):
        target=Path(folder)/f"orientation-{orientation}.dng"
        dng(target,256,192,orientation)
        reconstruct(target,True)
    print("Joint ramp and 8 TIFF orientations verified")
    color_noise(Path(folder))
for filename in sys.argv[2:]:
    check(Path(filename))
    reconstruct(Path(filename),False)
