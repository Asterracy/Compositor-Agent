#include "Pixel.hpp"
using namespace photo;

namespace {
// Estimate foreground and background colours on both sides of an uncertain edge.
// Use the original full-resolution RGB, not the segmentation network's thumbnail.
struct Pair {
    RGB fg{},bg{};
    float fw=0,bw=0;
};
Pair neighbours(CPImage image,const float *alpha,int x,int y,int radius) {
    Pair result;
    for(int d=1;d<=radius;d*=2) {
        for(int v=-1;v<=1;v++) for(int u=-1;u<=1;u++) {
            if(!v && !u) continue;
            int i=x+u*d,j=y+v*d;
            if(i<0 || i>=image.w || j<0 || j>=image.h) continue;
            float t=alpha[j*image.w+i];
            auto p=at(image,i,j);
            if(p[3]<.05f || (t>.1f && t<.9f)) continue;
            float wt=p[3]/(1+d*.125f);
            if(t<=.1f) { result.bg=result.bg+read(p)*wt; result.bw+=wt; }
            if(t>=.9f) { result.fg=result.fg+read(p)*wt; result.fw+=wt; }
        }
        if(result.fw>2 && result.bw>2) break;
    }
    if(result.fw>0) result.fg=result.fg*(1/result.fw);
    if(result.bw>0) result.bg=result.bg*(1/result.bw);
    return result;
}
}

void cp_matte(CPImage image,float *a,int32_t radius,float amount) {
    std::vector<float> prior(a,a+size(image));
    for(int y=0;y<image.h;y++) for(int x=0;x<image.w;x++) {
        int i=y*image.w+x;
        if(a[i]<.001f || a[i]>.999f) continue;
        auto pair=neighbours(image,prior.data(),x,y,radius);
        if(pair.fw<=0 || pair.bw<=0) continue;
        RGB v=sample(image,x,y)-pair.bg,d=pair.fg-pair.bg;
        float contrast=d.dot(d);
        float t=clamp(v.dot(d)/(contrast+1e-8f));
        RGB residual=v-d*t;
        float weight=contrast/(contrast+.0005f+residual.dot(residual)*4);
        a[i]=mix(a[i],t,weight*amount);
    }
}

void cp_extract(CPImage image,const float *a,int32_t radius,float amount) {
    if(amount>0) for(int y=0;y<image.h;y++) for(int x=0;x<image.w;x++) {
        float t=a[y*image.w+x];
        if(t<=.1f || t>=.999f) continue;
        auto pair=neighbours(image,a,x,y,radius);
        if(pair.bw<=0) continue;
        float *p=at(image,x,y);
        RGB color=read(p);
        auto clean=color+(color-pair.bg)*((1-t)/max(t,.25f));
        write(p,mix(color,clean,amount));
    }
    for(size_t i=0;i<size(image);i++) for(int j=0;j<4;j++) image.data[i*4+j]*=a[i];
}
