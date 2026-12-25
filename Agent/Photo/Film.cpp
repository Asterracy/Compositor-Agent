#include "Blur.hpp"
using namespace photo;

namespace {
float noise(uint32_t x,uint32_t y,uint32_t seed) {
    uint32_t u=seed+0x7feb352du*x+0x846ca68bu*y;
    u^=u>>16; u*=0x7feb352du; u^=u>>15; u*=0x846ca68bu; u^=u>>16;
    // Sum three centered uniforms, unit variance.
    return ((u&1023)+float((u>>10)&1023)+float((u>>20)&1023)-1534.5f)/512;
}
float grain(float x,float y,uint32_t seed) {
    int i=int(x),j=int(y);
    float u=smooth(x-i),v=smooth(y-j);
    auto line=[&](int n){return mix(noise(i,n,seed),noise(i+1,n,seed),u);};
    float variance=(1-2*u*(1-u))*(1-2*v*(1-v));
    return mix(line(j),line(j+1),v)/std::sqrt(variance);
}

float density(float x,const CPFilm &q) {
    // Pivot both the straight section and the toe at 18% gray.
    float d=abs(x);
    if(q.contrast!=1) d=.18f*std::pow(d/.18f,q.contrast);
    if(q.toe>0) d*=d*(1+q.toe*.55f)/(d+.099f*q.toe);
    float knee=1-.8f*q.shoulder;
    if(q.shoulder>0 && d>knee) d=knee+(d-knee)*(1-knee)/(1-knee+d-knee);
    return q.base+(1-q.base)*std::copysign(d,x);
}
}

void cp_film(CPImage a,CPFilm q,const float *response) {
    const float gain=std::exp2(q.ev);
    auto bright=[&](const float *p) {
        float u=read(p).y()*gain-q.threshold;
        return p[3]*max(0.f,u)*ramp(0,.2f,u);
    };
    auto scatter=[&](float strength,float sigma) {
        std::vector<float> plane;
        if(strength==0) return plane;
        plane.resize(size(a));
        for(size_t i=0;i<size(a);i++) plane[i]=bright(a.data+4*i);
        box(plane,a.w,a.h,max(1,int(sigma)),3);
        return plane;
    };
    auto halo=scatter(q.halo,q.haloRadius), bloom=scatter(q.bloom,q.bloomRadius);
    rows(a.h,[&](int y) {
        for(int x=0;x<a.w;x++) {
            auto p=at(a,x,y);
            if(p[3]<=1e-8f) continue;
            size_t i=y*a.w+x;
            RGB c=read(p)*gain;
            if(!halo.empty()) c=c+RGB{1,.16f,.025f}*(q.halo*max(0.f,halo[i]-bright(p)));
            if(!bloom.empty()) c=c+grey(q.bloom*bloom[i]);
            float stop=std::log2(max(c.y(),1e-6f)/.18f);
            float low=1-ramp(-4,0,stop),high=ramp(0,3,stop);
            auto channel=[&](float input,int j) {
                float offset=low*response[j]+high*response[3+j];
                return density(input*std::exp2(offset),q);
            };
            c={channel(c.r,0),channel(c.g,1),channel(c.b,2)};
            auto cross=RGB{.76f*c.g+.24f*c.b,.48f*c.r+.52f*c.b,.20f*c.r+.80f*c.g};
            c=mix(c,cross,q.dye);
            if(q.grain>0) {
                float scale=q.grain*.055f*(low*response[6]+(1-low-high)*response[7]+high*response[8]);
                float u=x/q.grainSize,v=y/q.grainSize;
                float shared=grain(u,v,q.seed);
                auto color=[&](uint32_t k){ return grain(u,v,q.seed+0x9e3779b9u*k); };
                RGB n=grey(shared);
                if(q.chroma>0) n=mix(n,{color(1),color(2),color(3)},q.chroma);
                c=linear(display(c)+n*scale);
            }
            write(p,c);
        }
    });
}
