// Narrow TIFF/DNG reader for replacing a strip-based, unsigned 16-bit Bayer
// plane in a private in-memory copy. Other layouts stay with the system decoder.
#include "Pixel.hpp"
#include <array>

namespace {
struct Unsupported {};
struct TIFF {
    uint8_t *data;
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
};
}

int32_t cp_bayer(uint8_t *file,size_t bytes,CPNoise q,CPNoiseStats *stats) {
    try {
        if(bytes<8 || (file[0]!='I' && file[0]!='M') || file[0]!=file[1]) return 0;
        TIFF t{file,bytes,file[0]=='I'};
        if(t.u16(2)!=42) return 0;
        size_t root=t.u32(4),dir=root;
        if(!t.tag(root,50706)) return 0;
        if(t.scalar(root,262)!=32803) {
            auto sub=t.tag(root,330);
            if(!sub) return 0;
            for(size_t i=0;i<std::min(16u,t.u32(sub+4));i++) {
                auto offset=t.get(sub,i);
                if(t.scalar(offset,262)==32803) { dir=offset; break; }
            }
        }
        size_t w=t.scalar(dir,256),h=t.scalar(dir,257);
        if(w<8 || h<8 || w>30000 || h>30000 || w*h>100000000 || t.scalar(dir,258)!=16 ||
           t.scalar(dir,262)!=32803 || t.scalar(dir,259,1)!=1 || t.scalar(dir,277,1)!=1 ||
           t.scalar(dir,339,1)!=1 || t.tag(dir,50712) || t.tag(dir,324)) return 0;
        auto repeat=t.tag(dir,33421),pattern=t.tag(dir,33422);
        if(t.get(repeat)!=2 || t.get(repeat,1)!=2) return 0;
        std::array<int,3> colors{};
        for(int i=0;i<4;i++) {
            auto c=t.get(pattern,i);
            if(c>2) return 0;
            colors[c]++;
        }
        if(colors!=std::array<int,3>{1,2,1}) return 0;
        size_t rows=t.scalar(dir,278,h);
        auto offsets=t.tag(dir,273), sizes=t.tag(dir,279);
        if(!rows || !offsets || !sizes || t.u32(offsets+4)!=(h+rows-1)/rows) return 0;
        std::vector<size_t> starts;
        size_t last=8;
        for(size_t i=0;i*rows<h;i++) {
            size_t first=t.get(offsets,i),len=std::min(rows,h-i*rows)*w*2;
            if(first<last || len!=t.get(sizes,i)) return 0;
            t.check(first,len);
            starts.push_back(first);
            last=first+len;
        }
        const float white=float(t.scalar(dir,50717,65535));
        if(white<255 || white>65535) return 0;
        std::vector<float> samples(w*h);
        for(size_t y=0;y<h;y++) {
            size_t src=starts[y/rows]+(y%rows)*2*w;
            for(size_t x=0;x<w;x++) samples[y*w+x]=t.u16(src+2*x)/white;
        }
        *stats=cp_blind(samples.data(),int(w),int(h),2,q);
        for(size_t y=0;y<h;y++) {
            auto dst=file+starts[y/rows]+(y%rows)*2*w;
            for(size_t x=0;x<w;x++) {
                auto v=uint16_t(std::clamp(std::round(samples[y*w+x]*white),0.f,65535.f));
                dst[2*x+(!t.le)]=uint8_t(v);
                dst[2*x+t.le]=uint8_t(v>>8);
            }
        }
        return 1;
    } catch(const Unsupported &) { return 0; }
}

// ColorMatrix tags from a standalone DCP or a DNG. Matrix-only projection is
// explicit when a profile also specifies a look, forward matrix or tone curve.
int32_t cp_profile(const uint8_t *bytes,size_t length,float kelvin,int32_t matrixOnly,float *matrix) {
    try {
        if(length<8 || bytes[0]!=bytes[1] || (bytes[0]!='I' && bytes[0]!='M')) return 0;
        TIFF t{const_cast<uint8_t *>(bytes),length,bytes[0]=='I'};
        uint32_t magic=t.u16(2);
        if(magic!=42 && magic!=0x4352) return 0;
        auto dir=t.u32(4);
        for(int key:{50938,50939,50940,50964,50965,50982,51109})
            if(!matrixOnly && t.tag(dir,key)) return -1;
        auto readMatrix=[&](size_t tag,int i) {
            if(!tag || t.u16(tag+2)!=10 || t.u32(tag+4)!=9) throw Unsupported{};
            size_t pos=size_t(t.u32(tag+8))+i*8;
            double den=int32_t(t.u32(pos+4));
            if(!den) throw Unsupported{};
            double v=int32_t(t.u32(pos))/den;
            if(std::abs(v)>16) throw Unsupported{};
            return float(v);
        };
        auto temperature=[](int id) -> float {
            switch(id) {
            case 17: case 3: return 2856;
            case 18: return 4874;
            case 19: return 6774;
            case 20: case 1: case 4: return 5503;
            case 21: case 9: return 6504;
            case 22: case 10: return 7504;
            case 23: return 5003;
            case 24: return 3200;
            default: throw Unsupported{};
            }
        };
        auto first=t.tag(dir,50721),second=t.tag(dir,50722);
        float k=0;
        if(second) {
            float a=temperature(t.scalar(dir,50778)),b=temperature(t.scalar(dir,50779));
            if(a==b || kelvin<=0) return 0;
            k=photo::clamp((1/kelvin-1/a)/(1/b-1/a));
        }
        for(int i=0;i<9;i++) {
            matrix[i]=readMatrix(first,i);
            if(second) matrix[i]=photo::mix(matrix[i],readMatrix(second,i),k);
        }
        return second ? 2 : 1;
    } catch(const Unsupported &) { return 0; }
}
