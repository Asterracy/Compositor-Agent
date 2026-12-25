#include "Pixel.hpp"
using namespace photo;

namespace {
// Soft orange sector, with no assumption about average skin brightness.
// This is an optional color prior. A supplied portrait mask takes precedence.
float skin(RGB v) {
    float h=abs(360*hue(v)-26),s=v.sat();
    return (1-ramp(12,32,min(h,360-h)))*ramp(.05f,.17f,s)*(1-ramp(.62f,.88f,s))
        *ramp(.018f,.09f,v.y());
}
struct Mean {
    double sum[3]{},weight=0;
    void add(RGB v,float k) {
        sum[0]+=v.r*k; sum[1]+=v.g*k; sum[2]+=v.b*k; weight+=k;
    }
    void get(float *p,const float *fallback) const {
        for(int i=0;i<3;i++) p[i]=weight>1.e-5 ? float(sum[i]/weight) : fallback ? fallback[i] : 0;
    }
};
}

int32_t cp_style(CPImage a,float *p) {
    if(size(a)>1024*1024) return 0;
    std::vector<float> levels,sats;
    Mean neutral,tone[3],faces;
    double detail=0,sums[3]{},counts[3]{},mass[12]{},positions[12]{};
    for(int y=0;y<a.h;y++) for(int x=0;x<a.w;x++) {
        if(at(a,x,y)[3]<.5f) continue;
        RGB c=sample(a,x,y),v=display(c);
        float l=std::clamp(c.y(),0.f,64.f),s=v.sat();
        levels.push_back(l); sats.push_back(s);
        if(x && y && at(a,x-1,y)[3]>.5f && at(a,x,y-1)[3]>.5f) {
            auto contrast=[l](float other) { return min(1.f,abs(l-other)/(.02f+l+abs(other))); };
            detail+=.5f*(contrast(sample(a,x-1,y).y())+contrast(sample(a,x,y-1).y()));
        }
        if(l<.001f) continue;
        auto logRatio=[l](float val) { return std::clamp(std::log2(max(val,.0001f)/l),-2.f,2.f); };
        RGB cast{logRatio(c.r),logRatio(c.g),logRatio(c.b)};
        float n=1-ramp(.04f,.35f,s);
        neutral.add(cast,n);
        faces.add(cast,skin(v));
        int bin=l<.045f ? 0 : l<.55f ? 1 : 2;
        tone[bin].add(cast,.1f+.9f*n);
        sums[bin]+=s; counts[bin]++;
        float h=12*hue(v);
        int k=int(h+.5f);
        double wt=s*ramp(.02f,.2f,s);
        mass[k%12]+=wt; positions[k%12]+=(h-k)*30*wt;
    }
    if(levels.empty()) return 0;
    std::sort(levels.begin(),levels.end());
    std::sort(sats.begin(),sats.end());
    const size_t last=levels.size()-1;
    constexpr float q[]={.01f,.10f,.25f,.50f,.75f,.95f,.995f};
    for(int j=0;j<7;j++) p[j]=levels[size_t(last*q[j]+.5f)];
    neutral.get(p+7,nullptr);
    for(int j=0;j<3;j++) {
        tone[j].get(p+10+3*j,p+7);
        p[19+j]=float(sums[j]/max(1.,counts[j]));
        p[51+j]=sats[size_t(last*(.1+.4*j)+.5)];
    }
    for(int j=0;j<12;j++) {
        p[22+j]=float(mass[j]/levels.size());
        p[34+j]=float(positions[j]/max(mass[j],1.e-9));
    }
    faces.get(p+46,nullptr);
    p[49]=float(faces.weight/levels.size());
    p[50]=float(detail/levels.size());
    p[54]=float(neutral.weight/levels.size());
    p[55]=float(levels.size())/size(a);
    return 1;
}

void cp_luma_map(CPImage a,const float *points,int32_t n) {
    rows(a.h,[&](int y) {
        for(int x=0;x<a.w;x++) {
            auto p=at(a,x,y);
            auto c=read(p);
            float l=c.y();
            if(l<=0) continue;
            int j=0;
            while(j<n-1 && l>points[2*j]) j++;
            float hi=points[2*j],to=points[2*j+1];
            if(!j || l>=hi) write(p,c*(to/hi));
            else {
                float lo=points[2*j-2],from=points[2*j-1];
                float target=mix(from,to,(l-lo)/(hi-lo));
                write(p,c*(target/l));
            }
        }
    });
}

void cp_local_contrast(CPImage a,CPImage low,float amount) {
    for(size_t i=0;i<size(a);i++) {
        auto p=a.data+i*4;
        auto c=read(p),b=read(low.data+i*4);
        float detail=(c.y()-b.y())/(.025f+abs(c.y())+abs(b.y()));
        write(p,c*std::exp2(amount*detail*2));
    }
}

void cp_skin_balance(CPImage a,CPImage old,const float *mask,const float *gains,float amount) {
    RGB gain{gains[0],gains[1],gains[2]};
    rows(a.h,[&](int y) {
        for(int x=0;x<a.w;x++) {
            auto p=at(a,x,y);
            RGB before=read(at(old,x,y)),after=read(p),corrected=before*gain;
            float weight=(mask ? mask[y*a.w+x] : skin(display(before)))*amount;
            if(corrected.y()>.0001f && after.y()>0)
                write(p,mix(after,corrected*(after.y()/corrected.y()),weight));
        }
    });
}

// Measure the same pixels before and after. A strong cast can move a pixel
// entirely outside the original hue sector, so do not reselect on the result.
CPSkinShift cp_skin_shift(CPImage a,CPImage b) {
    CPSkinShift stats{};
    if(a.w!=b.w || a.h!=b.h) return stats;
    int k=max(1,max(a.w,a.h)/512);
    int count=0;
    for(int y=0;y<a.h;y+=k) for(int x=0;x<a.w;x+=k) {
        if(at(a,x,y)[3]<.5f || at(b,x,y)[3]<.5f) continue;
        count++;
        RGB v=display(sample(a,x,y));
        float weight=skin(v);
        if(weight<=0) continue;
        RGB after=display(sample(b,x,y));
        float angle=abs(hue(after)-hue(v));
        float shift=min(angle,1-angle)*360*ramp(.04f,.12f,after.sat());
        stats.mass+=weight;
        stats.shifted+=weight*(shift>15);
        stats.degrees+=weight*shift;
        stats.saturation+=weight*(after.sat()-v.sat());
    }
    if(stats.mass>0) {
        stats.shifted/=stats.mass;
        stats.degrees/=stats.mass;
        stats.saturation/=stats.mass;
        stats.mass/=count;
    }
    return stats;
}
