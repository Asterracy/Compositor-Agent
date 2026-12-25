#include "Pixel.hpp"
using namespace photo;

namespace {
// Estimate foreground and background colours on both sides of an uncertain edge.
// Use the original full-resolution RGB, not the segmentation network's thumbnail.
struct Pair {
    RGB fg,bg;
    int fw,bw;
};
struct Colors {
    // Up to twelve rings, eight samples each. A robust color center avoids
    // treating one misplaced strand as representative background color.
    RGB samples[96];
    int n=0;
    RGB estimate() const {
        RGB avg{};
        if(!n) return avg;
        for(int i=0;i<n;i++) avg=avg+samples[i];
        avg=avg*(1.f/n);
        for(int iter=0;iter<5 && n>=3;iter++) {
            RGB sum{};
            float total=0;
            for(int i=0;i<n;i++) {
                auto delta=samples[i]-avg;
                float k=1/std::sqrt(delta.dot(delta)+.000004f);
                sum=sum+samples[i]*k;
                total+=k;
            }
            auto next=sum*(1/total),diff=avg-next;
            avg=next;
            if(diff.dot(diff)<1e-8f) break;
        }
        return avg;
    }
};
int seed(float alpha) { return alpha<=.1f ? 1 : alpha>=.9f ? 2 : 0; }
template<class Seeds>
Pair neighbours(CPImage image,Seeds lookup,int x,int y,int radius) {
    Colors foreground,background;
    radius=std::clamp(radius,1,128);
    for(int d=1;;d=min(radius,d+(d+1)/2)) {
        for(int v=-1;v<=1;v++) for(int u=-1;u<=1;u++) {
            if(!v && !u) continue;
            int i=x+u*d,j=y+v*d;
            if(i<0 || i>=image.w || j<0 || j>=image.h) continue;
            int label=lookup(j*image.w+i);
            auto p=at(image,i,j);
            if(p[3]<.05f || !label) continue;
            auto &set=label==1 ? background : foreground;
            set.samples[set.n++]=read(p);
        }
        if(d==radius || (foreground.n>=9 && background.n>=9)) break;
    }
    return {foreground.estimate(),background.estimate(),foreground.n,background.n};
}
}

void cp_matte(CPImage image,float *a,int32_t radius,float amount) {
    if(radius<1 || amount<=0) return;
    // The 256-pixel mask can contain a hard step and miss a whole strand.
    // Search a band with evidence for both classes, including hard zeros
    // and ones. The low two bits preserve the original seeds for all reads.
    std::vector<uint8_t> labels(size(image));
    int w=image.w,h=image.h;
    rows(h,[&](int y) {
        auto row=labels.data()+y*w;
        int bg=-1,fg=-1;
        for(int x=0;x<w+radius;x++) {
            if(x<w) {
                row[x]=uint8_t(seed(a[y*w+x]));
                if(row[x]==1) bg=x+radius;
                if(row[x]==2) fg=x+radius;
            }
            int i=x-radius;
            if(i>=0) row[i]|=uint8_t((bg>=i ? 4 : 0)|(fg>=i ? 8 : 0));
        }
    });
    auto lookup=[&](int i){return labels[i]&3;};
    // Each task owns a strip of columns. A rolling vertical window over the
    // horizontal evidence keeps work linear in the number of pixels.
    rows((w+31)/32,[&](int strip) {
        int first=strip*32,last=min(w,first+32);
        int bg[32]{},fg[32]{};
        for(int row=0;row<h+radius;row++) for(int x=first;x<last;x++) {
            int j=x-first;
            if(row<h) {
                auto bits=labels[row*w+x];
                if(bits&4) bg[j]=row+radius+1;
                if(bits&8) fg[j]=row+radius+1;
            }
            int y=row-radius;
            if(y<0 || y>=min(bg[j],fg[j])) continue;
            int i=y*w+x;
            if(at(image,x,y)[3]<=0) { a[i]=0; continue; }
            auto pair=neighbours(image,lookup,x,y,radius);
            if(pair.fw<=0 || pair.bw<=0) continue;
            RGB v=sample(image,x,y)-pair.bg,d=pair.fg-pair.bg;
            float contrast=d.dot(d);
            float t=clamp(v.dot(d)/(contrast+1e-8f));
            RGB residual=v-d*t;
            float weight=contrast/(contrast+.0005f+residual.dot(residual)*4);
            a[i]=mix(a[i],t,weight*amount);
        }
    });
}

void cp_extract(CPImage image,const float *a,int32_t radius,float amount) {
    if(amount>0) for(int y=0;y<image.h;y++) for(int x=0;x<image.w;x++) {
        float t=a[y*image.w+x];
        if(t<=.1f || t>=.999f) continue;
        auto pair=neighbours(image,[a](int i){return seed(a[i]);},x,y,radius);
        if(pair.bw<=0) continue;
        float *p=at(image,x,y);
        RGB color=read(p);
        auto clean=color+(color-pair.bg)*((1-t)/max(t,.25f));
        write(p,mix(color,clean,amount));
    }
    for(size_t i=0;i<size(image);i++) for(int j=0;j<4;j++) image.data[i*4+j]*=a[i];
}
