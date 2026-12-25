// Narrow TIFF/DNG reader for replacing a strip-based, unsigned 16-bit Bayer
// plane in a private in-memory copy. Other layouts stay with the system decoder.
#include "Pixel.hpp"
#include <array>

namespace {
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
    float rational(size_t entry,size_t index) {
        if(!entry || index>=u32(entry+4)) throw Unsupported{};
        if(u16(entry+2)!=5) return float(get(entry,index));
        size_t location=size_t(u32(entry+8))+index*8;
        uint32_t d=u32(location+4);
        if(!d) throw Unsupported{};
        return float(u32(location))/float(d);
    }
};

struct Mosaic {
    size_t root,dir,w,h,rows;
    std::array<int,4> color{};
    std::vector<size_t> starts;
    float white;

    explicit Mosaic(TIFF &t) {
        if(t.length<8 || (t.data[0]!='I' && t.data[0]!='M') || t.data[0]!=t.data[1]) throw Unsupported{};
        if(t.u16(2)!=42) throw Unsupported{};
        root=t.u32(4); dir=root;
        if(!t.tag(root,50706)) throw Unsupported{};
        if(t.scalar(root,262)!=32803) {
            auto sub=t.tag(root,330);
            if(!sub) throw Unsupported{};
            for(size_t i=0;i<std::min(16u,t.u32(sub+4));i++) {
                auto offset=t.get(sub,i);
                if(t.scalar(offset,262)==32803) { dir=offset; break; }
            }
        }
        w=t.scalar(dir,256); h=t.scalar(dir,257);
        if(w<8 || h<8 || w>30000 || h>30000 || w*h>100000000 || t.scalar(dir,258)!=16 ||
           t.scalar(dir,262)!=32803 || t.scalar(dir,259,1)!=1 || t.scalar(dir,277,1)!=1 ||
           t.scalar(dir,339,1)!=1 || t.tag(dir,50712) || t.tag(dir,324)) throw Unsupported{};
        auto repeat=t.tag(dir,33421),pattern=t.tag(dir,33422);
        if(t.get(repeat)!=2 || t.get(repeat,1)!=2) throw Unsupported{};
        std::array<int,3> colors{};
        for(int i=0;i<4;i++) {
            auto c=t.get(pattern,i);
            if(c>2) throw Unsupported{};
            color[i]=int(c);
            colors[c]++;
        }
        if(colors!=std::array<int,3>{1,2,1}) throw Unsupported{};
        rows=t.scalar(dir,278,h);
        auto offsets=t.tag(dir,273), sizes=t.tag(dir,279);
        if(!rows || !offsets || !sizes || t.u32(offsets+4)!=(h+rows-1)/rows) throw Unsupported{};
        size_t last=8;
        for(size_t i=0;i*rows<h;i++) {
            size_t first=t.get(offsets,i),len=std::min(rows,h-i*rows)*w*2;
            if(first<last || len!=t.get(sizes,i)) throw Unsupported{};
            t.check(first,len);
            starts.push_back(first);
            last=first+len;
        }
        white=float(t.scalar(dir,50717,65535));
        if(white<255 || white>65535) throw Unsupported{};
        if((color[0]==1)!=(color[3]==1)) throw Unsupported{};
        if(auto e=t.tag(dir,50710))
            for(int i=0;i<3;i++) if(t.get(e,i)!=unsigned(i)) throw Unsupported{};
    }

    size_t row(size_t y) const { return starts[y/rows]+(y%rows)*2*w; }

    CPSensor info(TIFF &t) const {
        int orientation=int(t.scalar(root,274,1));
        if(orientation<1 || orientation>8) throw Unsupported{};
        auto neutral=t.tag(root,50728);
        float r=t.rational(neutral,0),g=t.rational(neutral,1),b=t.rational(neutral,2);
        if(std::min({r,g,b})<=0 || std::max({r,g,b})>16 || g/r>16 || g/b>16) throw Unsupported{};
        int width=orientation>=5 ? int(h) : int(w);
        int height=orientation>=5 ? int(w) : int(h);
        return {width,height,orientation,white,g/r,1,g/b};
    }
};
}

int32_t cp_sensor(const uint8_t *data,size_t length,CPSensor *info) {
    try {
        TIFF t{data,length,length && data[0]=='I'};
        Mosaic frame(t);
        *info=frame.info(t);
        return 1;
    } catch(const Unsupported &) { return 0; }
}

int32_t cp_bayer(uint8_t *file,size_t bytes,CPNoise q,CPNoiseStats *stats) {
    try {
        TIFF t{file,bytes,bytes && file[0]=='I'};
        Mosaic frame(t);
        size_t w=frame.w,h=frame.h;
        float white=frame.white;
        std::vector<float> samples(w*h);
        for(size_t y=0;y<h;y++) {
            size_t src=frame.row(y);
            for(size_t x=0;x<w;x++) samples[y*w+x]=t.u16(src+2*x)/white;
        }
        *stats=cp_blind(samples.data(),int(w),int(h),2,q);
        for(size_t y=0;y<h;y++) {
            auto dst=file+frame.row(y);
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
        TIFF t{bytes,length,bytes[0]=='I'};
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

// Joint color-difference reconstruction for the deliberately narrow DNG
// interchange path. Missing samples and observed chroma share an edge-aware
// estimator, using the learned mosaic noise scale and reconstructed green.
int32_t cp_joint(const uint8_t *data,size_t length,CPImage out,CPNoise q,
                 float kelvin,const float *gains,CPNoiseStats *stats) {
    using namespace photo;
    try {
        TIFF t{data,length,length && data[0]=='I'};
        Mosaic m(t);
        auto info=m.info(t);
        if(out.w!=info.width || out.h!=info.height) return 0;
        int w=int(m.w),h=int(m.h);
        // Alternate layouts, optical black borders and per-row/column offsets
        // need a camera-specific decoder. Never approximate their geometry.
        if(t.scalar(m.dir,50711,1)!=1 || t.tag(m.dir,50715) || t.tag(m.dir,50716)) return 0;
        if(auto e=t.tag(m.dir,50829))
            if(t.get(e)!=0 || t.get(e,1)!=0 || t.get(e,2)!=m.h || t.get(e,3)!=m.w) return 0;
        if(auto e=t.tag(m.dir,50719)) if(t.rational(e,0)!=0 || t.rational(e,1)!=0) return 0;
        if(auto e=t.tag(m.dir,50720)) if(t.rational(e,0)!=w || t.rational(e,1)!=h) return 0;
        float profile[9],conversion[9];
        if(cp_profile(data,length,kelvin,1,profile)<=0 || !cp_camera_matrix(profile,conversion)) return 0;
        float black[4]{};
        if(auto e=t.tag(m.dir,50714)) {
            size_t n=t.u32(e+4);
            if(n!=1 && n!=4) return 0;
            if(n==4) {
                auto repeat=t.tag(m.dir,50713);
                if(t.get(repeat)!=2 || t.get(repeat,1)!=2) return 0;
            }
            for(int i=0;i<4;i++) {
                black[i]=t.rational(e,i%n);
                if(black[i]>=m.white) return 0;
            }
        }
        auto phase=[](int x,int y){return 2*(y&1)+(x&1);};
        auto color=[&](int x,int y){return m.color[phase(x,y)];};
        std::vector<float> plane(size(out));
        for(int y=0;y<h;y++) for(int x=0;x<w;x++) {
            float b=black[phase(x,y)];
            plane[y*w+x]=(t.u16(m.row(y)+2*x)-b)/(m.white-b);
        }
        *stats=cp_blind(plane.data(),w,h,2,q);
        for(int y=0;y<h;y++) for(int x=0;x<w;x++) plane[y*w+x]*=gains[color(x,y)];
        auto mirror=[](int i,int n) { return i<0 ? -i : i>=n ? 2*n-2-i : i; };
        auto index=[&](int x,int y){return mirror(y,h)*w+mirror(x,w);};
        std::vector<float> green(plane.size());
        float sigma=stats->sigma;
        rows(h,[&](int y) {
            for(int x=0;x<w;x++) {
                int i=y*w+x;
                if(color(x,y)==1) { green[i]=plane[i]; continue; }
                float acc=0,total=0;
                for(int dx=0;dx<=1;dx++) {
                    int dy=1-dx;
                    float l=plane[index(x-dx,y-dy)],r=plane[index(x+dx,y+dy)];
                    float lap=2*plane[i]-plane[index(x-2*dx,y-2*dy)]-plane[index(x+2*dx,y+2*dy)];
                    float k=1/(sigma+.0001f+abs(l-r)+.45f*abs(lap));
                    float confidence=abs(lap)/(abs(lap)+sigma*q.amount*4+1e-12f);
                    acc+=k*(.5f*(l+r)+.25f*confidence*lap);
                    total+=k;
                }
                green[i]=acc/total;
            }
        });
        rows(h,[&](int y) {
            for(int x=0;x<w;x++) {
                int i=y*w+x,channel=color(x,y);
                float g=green[i];
                auto fill=[&](int target) {
                    bool measured=target==channel;
                    if(measured && q.amount==0) return plane[i];
                    float s=sigma*(1+gains[target])+.001f,acc=0,weight=0;
                    int stride=measured ? 2 : 1;
                    for(int dy=-stride;dy<=stride;dy+=stride) for(int dx=-stride;dx<=stride;dx+=stride) {
                        if((!dx && !dy) || color(x+dx,y+dy)!=target) continue;
                        int j=index(x+dx,y+dy);
                        float contrast=(green[j]-g)/s;
                        float k=1/(1+contrast*contrast);
                        acc+=k*(plane[j]-green[j]); weight+=k;
                    }
                    float estimate=g+acc/max(1e-20f,weight);
                    if(!measured) return estimate;
                    float diff=(estimate-plane[i])/s;
                    float strength=q.amount*.8f*clamp(weight*.5f)/(1+q.texture*diff*diff);
                    return mix(plane[i],estimate,strength);
                };
                RGB camera{fill(0),g,fill(2)};
                int u=x,v=y;
                switch(info.orientation) {
                    case 2:u=w-1-x;break;
                    case 3:u=w-1-x;v=h-1-y;break;
                    case 4:v=h-1-y;break;
                    case 5:u=y;v=x;break;
                    case 6:u=h-1-y;v=x;break;
                    case 7:u=h-1-y;v=w-1-x;break;
                    case 8:u=y;v=w-1-x;break;
                }
                auto dst=at(out,u,v);
                for(int c=0;c<3;c++) {
                    auto p=conversion+3*c;
                    dst[c]=camera.dot({p[0],p[1],p[2]});
                }
                dst[3]=1;
            }
        });
        return 1;
    } catch(const Unsupported &) { return 0; }
}
