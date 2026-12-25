"""Synthetic DNG Camera Profiles. No vendor profiles or photographer data."""
import struct

CAMERA=[[.90,-.15,-.05],[-.30,1.20,.10],[-.05,.15,.65]]
FORWARD=[[.70,.15,.1142],[.12,.74,.14],[.03,.10,.6951]]


def profile(*, order="<", dual=False, forward=False, table=False, look=False, curve=False,
            offset=0, hdr=False, unknown=False, bad=False):
    def pack(name,*args):
        return struct.pack(order+name,*args)

    tags=[]
    def field(key,kind,values):
        types={3:"H",4:"I",11:"f"}
        if kind==10:
            data=b"".join(pack("ii",int(round(v*100000)),100000) for v in values)
        elif kind==7:
            data=values
        else:
            data=b"".join(pack(types[kind],v) for v in values)
        tags.append((key,kind,len(values),data))

    if offset:
        field(51109,10,[offset])
    for j in range(1+dual):
        field(50778+j,3,[21 if j else 17])
        field(50721+j,10,sum(CAMERA,[]))
        if forward:
            field(50964+j,10,sum(FORWARD,[]))
        if table:
            field(50938+j,11,[0,1,1,0,.9 if j else .5,1]*2)
    if table:
        field(50937,4,[2,2,1])
    if look:
        field(50981,4,[1,2,2])
        field(50982,11,[0,1,1,0,1,1,0,1,1,10,1,1])
        field(51108,4,[1])
    if curve:
        field(50940,11,[0,0,.25,.36,.2 if bad else .5,.58,1,1])
    if hdr:
        field(52551,7,pack("HHf",1,1,8))
    if unknown:
        field(52544,7,b"unsupported")
    header=(b"II" if order=="<" else b"MM")+pack("HIH",0x4352,8,len(tags))
    payload=b""
    offset=len(header)+12*len(tags)+4
    for key,kind,n,data in sorted(tags):
        header+=pack("HHI",key,kind,n)
        if len(data)>4:
            header+=pack("I",offset+len(payload))
            payload+=data
        else:
            header+=data.ljust(4,b"\0")
    return header+pack("I",0)+payload
