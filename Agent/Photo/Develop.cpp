#include "Pixel.hpp"
using namespace photo;

namespace {
float power(float x,float e) { return e==1 ? x : std::copysign(std::pow(abs(x),e),x); }
}

void cp_develop(CPImage in, CPDevelop q) {
    float t=q.temperature*.005f, k=q.tint*.0025f;
    RGB wb{std::exp2(t+k),std::exp2(-k),std::exp2(-t+k)};
    wb=wb*(std::exp2(q.ev)/wb.y());
    const float gamma=1/q.gamma;
    const bool tone=q.shadows!=0 || q.highlights!=0 || q.whites!=0 || q.blacks!=0 || q.contrast!=0;
    for(size_t i=0;i<size(in);i++) {
        auto p=in.data+4*i;
        RGB a=read(p)*wb+grey(q.offset);
        float y=a.y();
        if(tone && y>0) {
            float stops=std::log2(y/.18f), high=ramp(-.5f,2,stops), white=ramp(1,3,stops);
            float shadow=1-ramp(-3,.2f,stops), black=1-ramp(-6,-2,stops);
            float ev=((q.shadows*shadow*(1-black)+q.highlights*high)*1.6f
                      +q.whites*white+q.blacks*black+q.contrast*std::clamp(stops,-5.f,5.f)*.35f)/100;
            a=a*std::exp2(ev);
        }
        if(q.saturation!=0 || q.vibrance!=0) {
            float sat=max(0.f,1+.01f*(q.saturation+q.vibrance*(1-a.sat())));
            a=mix(grey(a.y()),a,sat);
        }
        write(p,{power(a.r,gamma),power(a.g,gamma),power(a.b,gamma)});
    }
}

void cp_tone(CPImage in,const float *table,int32_t channel) {
    for(size_t i=0;i<size(in);i++) {
        auto p=in.data+4*i;
        if(p[3]<=1e-8f) continue;
        for(int j=0;j<3;j++) if(!channel || channel==j+1) {
            float v=display(p[j]/p[3]), x=clamp(v)*4096;
            int k=min(4095,int(x));
            float value=mix(table[k],table[k+1],x-k);
            p[j]=linear(value+v-clamp(v))*p[3];
        }
    }
}

// Mode 0 interpolates whole filtered pixels. All other modes are source-over
// in linear light with independent source and backdrop alpha.
void cp_composite(CPImage base,CPImage top,const float *mask,float opacity,int32_t mode) {
    for(size_t i=0;i<size(base);i++) {
        auto p=base.data+4*i,q=top.data+4*i;
        float t=(mask ? mask[i] : 1)*opacity;
        if(t==0) continue;
        if(mode==0) {
            for(int j=0;j<4;j++) p[j]=mix(p[j],q[j],t);
            continue;
        }
        float af=q[3]*t, ab=p[3];
        auto b=read(p),f=read(q),c=f;
        if(mode==2) c=b*f;
        if(mode==3) c=f+b-b*f;
        if(mode==4) c=f+b;
        if(mode==5) c=b+grey(f.y()-b.y());
        if(mode==6) c=f+grey(b.y()-f.y());
        if(mode==7) c=b+(f-grey(.5f))*2;
        if(mode==8) c=b*std::exp2(std::clamp((f.y()-.5f)*4,-12.f,12.f));
        RGB result=b*(ab*(1-af))+f*(af*(1-ab))+c*(ab*af);
        p[0]=result.r; p[1]=result.g; p[2]=result.b; p[3]=af+ab*(1-af);
    }
}

void cp_shoulder(CPImage in,float knee) {
    for(size_t i=0;i<size(in);i++) {
        auto p=in.data+4*i;
        RGB v=read(p);
        float x=v.peak(), u=x-knee, span=1-knee;
        if(u>0) write(p,v*((knee+span*u/(u+span))/x));
    }
}

void cp_warp(CPImage in,CPImage out,float cx,float cy,float dx,float dy,float radius,float pressure) {
    int x0=max(0,int(std::floor(cx-radius))),y0=max(0,int(std::floor(cy-radius)));
    int x1=min(in.w,int(std::ceil(cx+radius))),y1=min(in.h,int(std::ceil(cy+radius)));
    for(int y=y0;y<y1;y++) for(int x=x0;x<x1;x++) {
        float u=x+.5f-cx,v=y+.5f-cy;
        float a=pressure*smooth(1-(u*u+v*v)/(radius*radius));
        if(a<=0) continue;
        float sx=std::clamp(x-dx*a,0.f,float(in.w-1)), sy=std::clamp(y-dy*a,0.f,float(in.h-1));
        int l=int(sx),r=min(in.w-1,l+1),b=int(sy),t=min(in.h-1,b+1);
        for(int j=0;j<4;j++) at(out,x,y)[j]=mix(
            mix(at(in,l,b)[j],at(in,r,b)[j],sx-l),mix(at(in,l,t)[j],at(in,r,t)[j],sx-l),sy-b);
    }
}

int32_t cp_finite(CPImage in) {
    for(size_t i=0;i<size(in);i++) {
        auto p=in.data+4*i;
        // Allow small round-off in interpolated alpha, never HDR coverage.
        if(!(p[3]>=-1.e-5f && p[3]<=1.00001f)) return 0;
        for(int j=0;j<3;j++) if(!(abs(p[j])<=1e12f)) return 0;
    }
    return 1;
}
