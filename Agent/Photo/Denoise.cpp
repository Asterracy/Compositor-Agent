#include "Pixel.hpp"
using namespace photo;

namespace {
// Buffer only one band and the overlapping rows needed by the next band.
// Reads of the original neighbourhood finish before any of it is overwritten.
template<typename T,typename Compute,typename Store>
void inPlace(int w,int first,int end,int radius,Compute compute,Store store) {
    constexpr int band=256;
    const int height=min(end-first,band+radius);
    std::vector<T> buffer(size_t(height)*w);
    auto line=[&](int y) { return buffer.data()+size_t(y%height)*w; };
    int saved=first;
    for(int start=first;start<end;start+=band) {
        int stop=min(start+band,end);
        rows(stop-start,[&](int i) { compute(start+i,line(start+i)); });
        int ready=stop==end ? stop : stop-radius;
        rows(ready-saved,[&](int i) { store(saved+i,line(saved+i)); });
        saved=ready;
    }
}

struct Seed {
    uint32_t s=4901;
    uint32_t next() { s=s*1664525u+1013904223u; return s; }
};
struct Features {
    float mean,spread;
    float v[10];
};

// Blind spot: the centre pixel is never in the input. Four opposing pairs on
// the same CFA phase provide directional predictions and evidence of edges.
Features features(const float *p,int stride,int d,float sigma) {
    float c[4],s[4],sum=0,spread=0;
    const int offset[]={d,d*stride,d*(stride-1),d*(stride+1)};
    for(int j=0;j<4;j++) {
        float lo=p[-offset[j]],hi=p[offset[j]];
        c[j]=.5f*(lo+hi);
        s[j]=.5f*abs(lo-hi);
        sum+=c[j];
    }
    Features f{};
    f.mean=sum*.25f;
    for(int j=0;j<4;j++) {
        float diff=(c[j]-f.mean)/sigma,t=s[j]/sigma;
        f.v[j]=std::clamp(diff,-4.f,4.f);
        f.v[j+4]=min(4.f,t);
        spread+=diff*diff+t*t;
    }
    f.spread=spread*.25f;
    f.v[8]=min(4.f,std::sqrt(f.spread));
    f.v[9]=1;
    return f;
}

// A small two-layer residual network trained afresh on this frame. Hold out
// a disjoint set of centres and select the best checkpoint against a mean prior.
struct Model {
    static constexpr int hidden=10;
    float weights[hidden][10]{}, output[hidden]{};
    float predict(const Features &f,float *state=nullptr) const {
        float y=0;
        for(int j=0;j<hidden;j++) {
            float v=0;
            for(int k=0;k<10;k++) v+=f.v[k]*weights[j][k];
            float a=max(0.f,v);
            if(state) state[j]=a;
            y+=output[j]*a;
        }
        return y;
    }
    void train(const Features &f,float target,float rate) {
        float a[hidden];
        float error=std::clamp(predict(f,a)-target,-2.f,2.f);
        for(int j=0;j<hidden;j++) if(a[j]>0) {
            float step=rate*error*output[j];
            for(int k=0;k<10;k++) weights[j][k]-=step*f.v[k];
            output[j]-=rate*error*a[j];
        }
    }
};

struct Example { Features f; float target; };
Model fit(const float *p,int w,int h,int d,CPNoiseStats &stats) {
    Model net{},best{};
    Seed seed;
    for(auto &row:net.weights) for(auto &v:row) v=(float(seed.next()>>8)/16777216-.5f)*.48f;
    std::vector<Example> set;
    int stride=max(1,int(std::sqrt(double(w-2*d)*(h-2*d)/40000)));
    for(int y=d;y<h-d;y+=stride) for(int x=d;x<w-d;x+=stride) {
        int px=min(w-d-1,x+int((seed.next()>>8)%stride));
        int py=min(h-d-1,y+int((seed.next()>>8)%stride));
        auto center=p+py*w+px;
        auto f=features(center,w,d,stats.sigma);
        set.push_back({f,std::clamp((*center-f.mean)/stats.sigma,-5.f,5.f)});
    }
    stats.samples=int(set.size());
    if(set.size()<128) return best;
    auto loss=[&](const Model &model){
        double sum=0;
        for(size_t i=0;i<set.size();i+=7) {
            float e=model.predict(set[i].f)-set[i].target;
            sum+=e*e;
        }
        return float(sum/((set.size()+6)/7));
    };
    stats.baseline=stats.loss=loss(best);
    for(int epoch=0;epoch<4;epoch++) {
        for(size_t i=0;i<set.size();i++) {
            size_t j=(seed.next()>>4)%set.size();
            if(j%7!=0) net.train(set[j].f,set[j].target,.0015f/(epoch+1));
        }
        float score=loss(net);
        if(score<stats.loss) { stats.loss=score; best=net; }
    }
    return best;
}

float estimate(const float *p,int w,int h,int d) {
    std::vector<float> residual;
    int stride=max(1,int(std::sqrt(double(w)*h/100000)));
    for(int y=d;y<h;y+=stride) for(int x=d;x<w;x+=stride) {
        int i=y*w+x;
        residual.push_back(abs(p[i]-p[i-d]-p[i-d*w]+p[i-d*w-d]));
    }
    auto mid=residual.begin()+residual.size()/2;
    std::nth_element(residual.begin(),mid,residual.end());
    return std::clamp(*mid/1.34898f,.0001f,.25f);
}

void band(float *p,int w,int h,int d,float sigma,float amount) {
    std::vector<float> bias(h*d);
    for(int y=d;y<h-d;y++) for(int phase=0;phase<d;phase++) {
        float sum=0, n=0;
        for(int x=phase;x<w;x+=d) {
            float *center=p+y*w+x;
            float v=center[0]-.5f*(center[-w*d]+center[w*d]);
            if(abs(v)<3*sigma) { sum+=v; n++; }
        }
        if(n>16) bias[y*d+phase]=std::clamp(sum/n,-sigma,sigma)*amount*.67f;
    }
    for(int i=0;i<h;i++) for(int x=0;x<w;x++) p[i*w+x]-=bias[i*d+x%d];
}

void blurPlane(const float *in,float *out,int w,int h) {
    rows(h,[&](int y) {
        for(int x=0;x<w;x++) {
            int l=max(0,x-1),r=min(w-1,x+1);
            auto row=[&](int k){ auto p=in+k*w; return p[l]+2*p[x]+p[r]; };
            out[y*w+x]=(row(max(0,y-1))+2*row(y)+row(min(h-1,y+1)))/16;
        }
    });
}
}

CPNoiseStats cp_blind(float *p,int32_t w,int32_t h,int32_t d,CPNoise q) {
    CPNoiseStats result{};
    if(w<2*d+1 || h<2*d+1) return result;
    result.sigma=q.sigma>0 ? q.sigma : estimate(p,w,h,d);
    if(q.banding>0) band(p,w,h,d,result.sigma,q.banding);
    if(q.amount==0) return result;
    auto model=fit(p,w,h,d,result);
    inPlace<float>(w,d,h-d,d,[&](int y,float *dst) {
        for(int x=d;x<w-d;x++) {
            size_t i=y*w+x;
            auto f=features(p+i,w,d,result.sigma);
            float flat=1/(1+q.texture*max(0.f,f.spread-1.1f)*.25f);
            float target=f.mean+model.predict(f)*result.sigma;
            float delta=std::clamp(target-p[i],-3*result.sigma,3*result.sigma);
            dst[x]=p[i]+q.amount*flat*delta;
        }
    },[&](int y,const float *src) {
        std::copy(src+d,src+w-d,p+y*w+d);
    });
    return result;
}

CPNoiseStats cp_denoise(CPImage image,CPNoise q) {
    int w=image.w,h=image.h;
    std::vector<float> luma(size(image));
    for(size_t i=0;i<size(image);i++) luma[i]=read(image.data+4*i).y();
    auto stats=cp_blind(luma.data(),w,h,1,q);
    if(q.sharpen>0) {
        // Bounded Richardson-Lucy updates, with a symmetric separable 3x3 PSF.
        std::vector<float> v=luma, blurred(v.size()),ratio(v.size());
        for(int it=0;it<q.iterations;it++) {
            blurPlane(v.data(),blurred.data(),w,h);
            for(size_t i=0;i<v.size();i++)
                ratio[i]=blurred[i]>.0001f ? std::clamp(luma[i]/blurred[i],.5f,2.f) : 1;
            blurPlane(ratio.data(),blurred.data(),w,h);
            for(size_t i=0;i<v.size();i++) v[i]*=blurred[i];
        }
        for(size_t i=0;i<v.size();i++) luma[i]=mix(luma[i],v[i],q.sharpen);
    }
    if(q.color>0 || q.moire>0) {
        int radius=q.moire>0 ? 3 : 1;
        inPlace<RGB>(w,0,h,radius,[&](int y,RGB *dest) {
            for(int x=0;x<w;x++) {
                size_t i=size_t(y)*w+x;
                RGB a=sample(image,x,y), chroma=a-grey(a.y()), sum{};
                float weight=0;
                for(int j=max(y-radius,0);j<=min(y+radius,h-1);j++)
                    for(int k=max(x-radius,0);k<=min(x+radius,w-1);k++) {
                        auto p=at(image,k,j);
                        if(p[3]<=0) continue;
                        auto b=read(p);
                        float diff=(b.y()-a.y())/(stats.sigma*4+.012f);
                        float u=p[3]/(1+diff*diff+.2f*((y-j)*(y-j)+(x-k)*(x-k)));
                        sum=sum+(b-grey(b.y()))*u; weight+=u;
                    }
                RGB avg=weight>0 ? sum*(1/weight) : chroma;
                RGB diff=chroma-avg;
                float artifact=smooth(std::sqrt(diff.dot(diff))/(stats.sigma*6+.02f));
                float amount=mix(q.color,max(q.color,q.moire),artifact);
                dest[x]=grey(luma[i])+mix(chroma,avg,amount);
            }
        },[&](int y,const RGB *src) {
            for(int x=0;x<w;x++) write(at(image,x,y),src[x]);
        });
    } else for(size_t i=0;i<size(image);i++) {
        auto p=image.data+4*i;
        RGB a=read(p); write(p,a+grey(luma[i]-a.y()));
    }
    return stats;
}

// Edge-directed twofold reconstruction with a per-footprint conservation pass.
void cp_super(CPImage src,CPImage out,float strength) {
    rows(src.h,[&](int y) {
        for(int x=0;x<src.w;x++) {
            auto v=sample(src,x,y);
            RGB average{};
            for(int dy=0;dy<2;dy++) for(int dx=0;dx<2;dx++) {
                int i=x+(dx?1:-1), j=y+(dy?1:-1);
                auto a=sample(src,i,y),b=sample(src,x,j),c=sample(src,i,j);
                float u=1/(abs(v.y()-a.y())+.005f),t=1/(abs(v.y()-b.y())+.005f);
                auto along=(a*u+b*t)*(1/(u+t));
                auto bilinear=(v*9+(a+b)*3+c)*(1.f/16);
                RGB result=mix(bilinear,mix(v,along,.44f),strength);
                float *p=at(out,2*x+dx,2*y+dy);
                p[3]=at(src,x,y)[3]; write(p,result);
                average=average+result*.25f;
            }
            for(int dy=0;dy<2;dy++) for(int dx=0;dx<2;dx++) {
                auto p=at(out,2*x+dx,2*y+dy);
                write(p,read(p)+(v-average));
            }
        }
    });
}
