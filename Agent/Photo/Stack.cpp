#include "Geometry.hpp"
#include "Blur.hpp"
using namespace photo;

int32_t cp_inverse(H transform,H *out) { return inverse(transform,*out); }

int32_t cp_compose(H p,H q,H *out) {
    double z=p.g*q.c+p.h*q.f+1;
    if(abs(z)<1e-12) return 0;
    *out={(p.a*q.a+p.b*q.d+p.c*q.g)/z,(p.a*q.b+p.b*q.e+p.c*q.h)/z,(p.a*q.c+p.b*q.f+p.c)/z,
          (p.d*q.a+p.e*q.d+p.f*q.g)/z,(p.d*q.b+p.e*q.e+p.f*q.h)/z,(p.d*q.c+p.e*q.f+p.f)/z,
          (p.g*q.a+p.h*q.d+q.g)/z,(p.g*q.b+p.h*q.e+q.h)/z};
    return finite(*out);
}

int32_t cp_bounds(CPImage im,H transform,double *b) {
    H inv;
    if(!finite(transform) || !inverse(transform,inv)) return 0;
    b[0]=b[1]=1e8; b[2]=b[3]=-1.e8;
    for(double y:{-.5,im.h-.5}) for(double x:{-.5,im.w-.5}) {
        if(transform.g*x+transform.h*y+1<.01) return 0;
        auto p=project(transform,x,y);
        if(!(abs(p.x)<1.e7 && abs(p.y)<1.e7)) return 0;
        b[0]=min(b[0],p.x+.5); b[1]=min(b[1],p.y+.5);
        b[2]=max(b[2],p.x+.5); b[3]=max(b[3],p.y+.5);
    }
    return b[0]<b[2] && b[1]<b[3];
}

// Robust radiance ratio using mutually exposed samples only.
float cp_overlap_gain(CPImage a,CPImage b,H transform,float white) {
    std::vector<float> gains;
    int jump=max(1,max(b.w,b.h)/300);
    for(int y=0;y<b.h;y+=jump) for(int x=0;x<b.w;x+=jump) {
        auto q=project(transform,x,y);
        float p[4];
        if(!interpolate(a,q.x,q.y,p) || p[3]<.8f || at(b,x,y)[3]<.8f) continue;
        RGB s=read(p),t=sample(b,x,y);
        if(min(s.y(),t.y())>.002f && max(s.peak(),t.peak())<white*.97f) gains.push_back(s.y()/t.y());
    }
    if(gains.size()<16) return 0;
    auto mid=gains.begin()+gains.size()/2;
    std::nth_element(gains.begin(),mid,gains.end());
    return std::clamp(*mid,1.f/4096,4096.f);
}

void cp_cylindrical(CPImage a,CPImage out,float focal) {
    if(a.w!=out.w || a.h!=out.h) return;
    double cx=(a.w-1)*.5,cy=(a.h-1)*.5;
    rows(a.h,[&](int y) {
        for(int x=0;x<a.w;x++) {
            double theta=(x-cx)/focal;
            float *p=at(out,x,y);
            if(abs(theta)>=pi/2 || !interpolate(a,cx+focal*std::tan(theta),cy+(y-cy)/std::cos(theta),p))
                std::fill(p,p+4,0);
        }
    });
}

namespace {
std::vector<float> focusMap(CPImage a,int r) {
    std::vector<float> energy(size(a));
    rows(a.h,[&](int y) {
        for(int x=0;x<a.w;x++) {
            float center=sample(a,x,y).y(),value=0;
            for(int k=1;k<=2;k++) {
                float l=sample(a,x-k,y).y(),r=sample(a,x+k,y).y();
                float t=sample(a,x,y-k).y(),b=sample(a,x,y+k).y();
                float lap=abs(2*center-l-r)+abs(2*center-t-b);
                value+=lap/(.08f+4*abs(center)+abs(l)+abs(r)+abs(t)+abs(b))/k;
            }
            energy[y*a.w+x]=min(1.f,value);
        }
    });
    box(energy,a.w,a.h,r,2);
    return energy;
}
float reliability(RGB v,float white) {
    return ramp(.001f,.13f,v.y()/white)*(1-ramp(.7f,.995f,v.peak()/white));
}
}

int32_t cp_stack(CPImage base,CPImage a,CPImage out,float *weights,H transform,CPStack q) {
    H inv;
    double rect[4];
    if(!cp_bounds(a,transform,rect) || !inverse(transform,inv) ||
       (q.mode!=2 && (out.w!=base.w || out.h!=base.h))) return 0;
    int l=max(0,int(std::floor(rect[0]))),t=max(0,int(std::floor(rect[1])));
    int r=min(out.w,int(std::ceil(rect[2]))),b=min(out.h,int(std::ceil(rect[3])));
    if(l>=r || t>=b) return 0;
    auto focus=q.mode==1 ? focusMap(a,q.radius) : std::vector<float>();
    std::vector<uint8_t> visible(b-t);
    rows(b-t,[&](int j) {
        int y=t+j;
        bool intersects=false;
        for(int x=l;x<r;x++) {
            auto point=project(inv,x,y);
            float p[4];
            if(!interpolate(a,point.x,point.y,p)) continue;
            intersects=true;
            RGB c=read(p);
            float weight=1;
            if(q.mode==0) {
                // An unclipped exposure wins over any saturated exposure.
                // If all clip, prefer the shortest available exposure.
                float tail=c.peak()>=q.white*.995f ? q.gain : 1/q.gain;
                weight=reliability(c,q.white)+1e-6f*std::clamp(tail,.01f,100.f);
                if(!q.first && q.deghost>0 && at(base,x,y)[3]>.5f) {
                    RGB ref=sample(base,x,y);
                    RGB d=c*q.gain-ref;
                    float deviation=std::sqrt(d.dot(d))/(.03f+abs(ref.y())+abs(c.y()*q.gain));
                    float trust=ramp(.01f,.08f,ref.y()/q.white)*(1-ramp(.86f,.99f,ref.peak()/q.white));
                    weight*=1-q.deghost*trust*ramp(.06f,.23f,deviation);
                }
            } else if(q.mode==1) {
                int i=int(point.x+.5),j=int(point.y+.5);
                weight=std::pow(.008f+focus[j*a.w+i],q.sharpness);
            } else {
                double dist=min({point.x+.5,a.w-.5-point.x,point.y+.5,a.h-.5-point.y});
                weight=q.feather>0 ? max(.0001f,clamp(float(dist)/q.feather)) : 1;
            }
            auto dst=at(out,x,y);
            for(int k=0;k<3;k++) dst[k]+=p[k]*q.gain*weight;
            dst[3]+=p[3]*weight;
            weights[y*out.w+x]+=weight;
        }
        visible[j]=intersects;
    });
    return std::find(visible.begin(),visible.end(),1)!=visible.end();
}

int32_t cp_normalize(CPImage out,const float *weights) {
    size_t count=0;
    for(size_t i=0;i<size(out);i++) {
        if(weights[i]>0) {
            for(int j=0;j<4;j++) out.data[i*4+j]/=weights[i];
            count++;
        }
    }
    return count ? 1 : 0;
}
