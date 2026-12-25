#pragma once
#include "Pixel.hpp"
#include <cstring>

namespace dng {
struct Unsupported {};
struct TIFF {
    const uint8_t *data;
    size_t length;
    bool le;
    void check(size_t i,size_t n) {
        if(i>length || n>length-i) throw Unsupported{};
    }
    uint16_t u16(size_t i) {
        check(i,2);
        return le ? data[i] | data[i+1]<<8 : data[i]<<8 | data[i+1];
    }
    uint32_t u32(size_t i) {
        uint32_t a=u16(i),b=u16(i+2);
        return le ? a|(b<<16) : (a<<16)|b;
    }
    size_t tag(size_t dir,int key) {
        int n=u16(dir);
        if(n>4096) throw Unsupported{};
        check(dir+2,n*12);
        for(int i=0;i<n;i++) if(u16(dir+2+12*i)==key) return dir+2+12*i;
        return 0;
    }
    uint32_t get(size_t entry,size_t index=0) {
        if(!entry) throw Unsupported{};
        size_t count=u32(entry+4),type=u16(entry+2);
        size_t width=type==1 ? 1 : type==3 ? 2 : type==4 || type==13 ? 4 : 0;
        if(index>=count || !width) throw Unsupported{};
        size_t pos=(count*width>4 ? u32(entry+8) : entry+8)+index*width;
        check(pos,width);
        return width==1 ? data[pos] : width==2 ? u16(pos) : u32(pos);
    }
    uint32_t scalar(size_t dir,int key,uint32_t fallback=0) {
        auto e=tag(dir,key);
        return e ? get(e) : fallback;
    }
    float real(size_t entry,size_t i) {
        if(!entry || u16(entry+2)!=11 || i>=u32(entry+4)) throw Unsupported{};
        size_t start=u32(entry+4)>1 ? u32(entry+8) : entry+8;
        uint32_t bits=u32(start+4*i);
        float value;
        std::memcpy(&value,&bits,4);
        if(!std::isfinite(value)) throw Unsupported{};
        return value;
    }
    float signedRatio(size_t entry,size_t i) {
        if(!entry || u16(entry+2)!=10 || i>=u32(entry+4)) throw Unsupported{};
        size_t start=size_t(u32(entry+8))+8*i;
        double den=int32_t(u32(start+4));
        if(!den) throw Unsupported{};
        return float(int32_t(u32(start))/den);
    }
    float rational(size_t entry,size_t index) {
        if(!entry || index>=u32(entry+4)) throw Unsupported{};
        if(u16(entry+2)!=5) return float(get(entry,index));
        size_t location=size_t(u32(entry+8))+index*8;
        uint32_t d=u32(location+4);
        if(!d) throw Unsupported{};
        return float(u32(location))/float(d);
    }
};

} // namespace dng
