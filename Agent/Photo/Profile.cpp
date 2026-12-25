// DNG 1.7.1, chapters 4 and 6. Relative color mapping for already white-balanced
// pictures, with profile tables evaluated in linear ProPhoto RGB (RIMM).
#include "DNG.hpp"
using namespace dng;
using namespace photo;

namespace {
float temperature(unsigned id) {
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
}

struct Profile {
    TIFF t;
    size_t dir;
    bool dual;
    float k=0;
    Profile(const uint8_t *bytes,size_t n,float kelvin):t{bytes,n,n && bytes[0]=='I'} {
        if(n<8 || bytes[0]!=bytes[1] || (!t.le && bytes[0]!='M')) throw Unsupported{};
        uint32_t magic=t.u16(2);
        if(magic!=42 && magic!=0x4352) throw Unsupported{};
        dir=t.u32(4);
        if(tag(52531) || tag(52532) || tag(52537)) throw Unsupported{};
        dual=tag(50722)!=0;
        if(dual) {
            float a=temperature(t.scalar(dir,50778)),b=temperature(t.scalar(dir,50779));
            if(a==b || !(kelvin>=1000 && kelvin<=50000)) throw Unsupported{};
            k=clamp((1/kelvin-1/a)/(1/b-1/a));
        }
    }
    size_t tag(int key) { return t.tag(dir,key); }
    void matrix(int key,float *m) {
        auto a=tag(key),b=tag(key+1);
        if(!a || t.u32(a+4)!=9 || (b && (!dual || t.u32(b+4)!=9))) throw Unsupported{};
        for(int i=0;i<9;i++) {
            m[i]=t.signedRatio(a,i);
            if(b) m[i]=mix(m[i],t.signedRatio(b,i),k);
            if(abs(m[i])>16) throw Unsupported{};
        }
    }
};

RGB rimm(RGB c) {
    return {c.dot({.63168692f,.21393038f,.1543827f}),c.dot({.08320371f,.88586515f,.03093114f}),
            c.dot({-.00127275f,.0507551f,.95051763f})};
}
RGB p3(RGB c) {
    return {c.dot({1.63257558f,-.37977160f,-.25280401f}),c.dot({-.15370039f,1.16670253f,-.01300213f}),
            c.dot({.01039321f,-.06280731f,1.05241412f})};
}
float encode(float v) { return v<=0 ? v : (v/(1+v))*(1+v/256); }
float decode(float v) {
    if(v<=0) return v;
    // Solve the positive root in double to avoid cancellation near black.
    double b=128.*(double(v)-1);
    return float(b+std::sqrt(b*b+256.*v));
}

struct Table {
    int h=0,s=0,v=0;
    bool encoded=false,hdr=false;
    std::vector<RGB> values;
    void load(Profile &p,bool look,bool high) {
        auto dims=p.tag(look?50981:50937),a=p.tag(look?50982:50938),b=look?0:p.tag(50939);
        if(!dims && !a && !b) return;
        auto &t=p.t;
        if(!dims || !a || t.u32(dims+4)!=3) throw Unsupported{};
        h=int(t.get(dims)); s=int(t.get(dims,1)); v=int(t.get(dims,2));
        if(h<1 || s<2 || v<1 || max({h,s,v})>4096 || size_t(h)*s*v>1024*1024) throw Unsupported{};
        auto n=unsigned(h*s*v);
        if(t.u32(a+4)!=3*n || (b && (!p.dual || t.u32(b+4)!=3*n))) throw Unsupported{};
        auto encoding=t.scalar(p.dir,look?51108:51107);
        if(encoding>1) throw Unsupported{};
        encoded=encoding==1 && v>1;
        hdr=high && v>1;
        values.resize(n);
        for(unsigned i=0;i<n;i++) {
            auto value=[&](int j) {
                auto u=t.real(a,3*i+j);
                return b ? mix(u,t.real(b,3*i+j),p.k) : u;
            };
            RGB delta{value(0),value(1),value(2)};
            if(!(abs(delta.r)<=360 && delta.g>=0 && delta.g<=64 && delta.b>=0 && delta.b<=64))
                throw Unsupported{};
            if(i%s==0 && abs(delta.b-1)>.0001f) throw Unsupported{};
            values[i]=delta;
        }
    }
    RGB apply(RGB c,bool high) const {
        if(!h || c.peak()<=0) return c;
        if(hdr) c={encode(c.r),encode(c.g),encode(c.b)};
        float angle=hue(c),sat=c.sat(),peak=encoded ? display(c.peak()) : c.peak();
        float x=angle*h,y=sat*(s-1),z=clamp(peak)*(v-1);
        int i=min(h-1,int(x)),j=min(s-2,int(y)),k=min(v-1,int(z));
        auto slice=[&](int plane) {
            auto row=[&](int l) {
                auto p=values.data()+(plane*h+l)*s+j;
                return mix(p[0],p[1],y-j);
            };
            return mix(row(i),row((i+1)%h),x-i);
        };
        auto d=slice(k);
        if(k+1<v) d=mix(d,slice(k+1),z-k);
        angle+=d.r/360; angle-=std::floor(angle);
        sat=clamp(sat*d.g);
        peak*=d.b;
        if(!high) peak=min(1.f,peak);
        if(encoded) peak=linear(peak);
        RGB tint{clamp(abs(angle*6-3)-1),clamp(2-abs(angle*6-2)),clamp(2-abs(angle*6-4))};
        RGB rgb=mix(grey(1),tint,sat)*peak;
        return hdr ? RGB{decode(rgb.r),decode(rgb.g),decode(rgb.b)} : rgb;
    }
};

struct Tone {
    std::vector<float> curve;
    float end=1,slope=1,final=1;
    bool hdr=false;
    int load(Profile &p,bool high) {
        auto tag=p.tag(50940);
        if(!tag) return 0;
        auto &t=p.t;
        size_t count=t.u32(tag+4);
        if(count<4 || count>16384 || count%2) throw Unsupported{};
        std::vector<float> xy(count);
        for(size_t i=0;i<count;i++) {
            xy[i]=t.real(tag,i);
            if(xy[i]<0 || xy[i]>1 || (i<2 && xy[i]!=0) || (i>=2 && i%2==0 && xy[i]-xy[i-2]<1e-8f))
                throw Unsupported{};
        }
        end=xy[count-2]; final=xy[count-1];
        if(!high && (end!=1 || final!=1)) throw Unsupported{};
        slope=(final-xy[count-3])/(end-xy[count-4]);
        hdr=high;
        curve.resize(4097);
        cp_curve(curve.data(),xy.data(),int(count/2),0);
        return int(count/2);
    }
    float map(float value) const {
        if(value<0) return value;
        float u=hdr ? encode(value) : value;
        if(u>=end) return hdr ? decode(final+(u-end)*slope) : 1;
        float x=u*4096;
        int i=min(4095,int(x));
        float t=mix(curve[i],curve[i+1],x-i);
        return hdr ? decode(t) : t;
    }
    RGB apply(RGB c) const {
        if(curve.empty()) return c;
        // Interpolate the middle channel to avoid hue rotation.
        float a=c.low(),b=c.peak(),lo=map(a),hi=map(b);
        if(b-a<1e-8f) return grey(lo);
        return grey(lo)+(c-grey(a))*((hi-lo)/(b-a));
    }
};
}

int32_t cp_profile(const uint8_t *bytes,size_t length,float kelvin,int32_t matrixOnly,float *matrix) {
    try {
        Profile p(bytes,length,kelvin);
        if(!matrixOnly) for(int key:{50938,50939,50940,50964,50965,50982,51109,52525,52543,52544})
            if(p.tag(key)) return -1;
        p.matrix(50721,matrix);
        return p.dual ? 2 : 1;
    } catch(const Unsupported &) { return 0; }
}

int32_t cp_dcp(const uint8_t *file,size_t length,float kelvin,int32_t only,
               const float *base,CPImage image,float *matrix,CPProfile *report) {
    try {
        Profile p(file,length,kelvin);
        *report={};
        report->lights=p.dual ? 2 : 1;
        float target[9];
        p.matrix(50721,target);
        if(!only && p.tag(50964)) {
            if(p.dual && !p.tag(50965)) return 0;
            p.matrix(50964,target);
            if(!cp_forward(base,target,matrix)) return 0;
            report->forward=1;
        } else if(!cp_relative(base,target,matrix)) return 0;
        Table hueSat,look;
        Tone tone;
        if(!only) {
            if(p.tag(52525) || p.tag(52543) || p.tag(52544)) return -1;
            if(p.tag(50965) && !p.tag(50964)) return 0;
            if(auto tag=p.tag(52551)) {
                auto start=p.t.u32(tag+8);
                if(p.t.u32(tag+4)!=8 || p.t.u16(start)!=1) return 0;
                report->hdr=p.t.u16(size_t(start)+2);
                if(report->hdr>1) return 0;
            }
            if(auto tag=p.tag(51109)) {
                report->offset=p.t.u16(tag+2)==10 ? p.t.signedRatio(tag,0) : p.t.rational(tag,0);
                if(abs(report->offset)>16) return 0;
            }
            hueSat.load(p,false,report->hdr);
            look.load(p,true,report->hdr);
            report->hueMap=hueSat.h>0;
            report->lookTable=look.h>0;
            report->points=tone.load(p,report->hdr);
        }
        float exposure=std::exp2(report->offset);
        matrix[9]=matrix[10]=matrix[11]=0;
        cp_matrix(image,matrix,0);
        if(!hueSat.h && !look.h && !report->points && !report->offset) return 1;
        rows(image.h,[&](int y) {
            for(int x=0;x<image.w;x++) {
                auto pixel=at(image,x,y);
                auto c=hueSat.apply(rimm(read(pixel)),report->hdr)*exposure;
                write(pixel,p3(tone.apply(look.apply(c,report->hdr))));
            }
        });
        return 1;
    } catch(const Unsupported &) { return 0; }
}
