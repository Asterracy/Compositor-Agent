#include "Pixel.hpp"
using namespace photo;

namespace {
RGB transform(RGB v,const float *m) {
    return {v.dot({m[0],m[1],m[2]}),v.dot({m[3],m[4],m[5]}),v.dot({m[6],m[7],m[8]})};
}
bool outside(RGB c) { return c.peak()>1.0001f || c.low() < -.0001f; }
int bin(float value,int count) { return int(clamp(value)*(count-1)+.5f); }
}

CPReview cp_review(CPImage input,const float *m,uint32_t *hist) {
    CPReview a{};
    std::vector<float> y(size(input),-1);
    for(size_t i=0;i<size(input);i++) {
        const float *p=input.data+4*i;
        if (p[3]<=1e-8f) continue;
        RGB lin=read(p), out=transform(lin,m), v=display(lin);
        if(!a.visible) { a.low=lin.low(); a.peak=lin.peak(); }
        a.visible++; a.red+=out.r>=.99999f; a.green+=out.g>=.99999f; a.blue+=out.b>=.99999f;
        a.negative+=lin.low()<-.0001f; a.superwhite+=lin.peak()>1.0001f;
        a.black+=out.peak()<=.00061f; a.gamut+=outside(out);
        a.low=min(lin.low(),a.low); a.peak=max(lin.peak(),a.peak);
        a.chroma+=v.sat()>.98f;
        y[i]=clamp(v.y());
        if(hist) {
            hist[bin(v.r,4096)]++; hist[4096+bin(v.g,4096)]++;
            hist[8192+bin(v.b,4096)]++; hist[12288+bin(v.y(),4096)]++;
        }
    }
    // Look along both axes. An isolated stair between two flat runs is a candidate,
    // as is a bright or dark rim that reverses direction next to a high contrast edge.
    for(int j=0;j<input.h;j++) for(int i=0;i<input.w;i++) {
        int k=j*input.w+i;
        for(int dir=0;dir<2;dir++) {
            int pos=dir ? j : i, d=dir ? input.w : 1, n=dir ? input.h : input.w;
            if(pos<2 || pos+2>=n) continue;
            float p=y[k-2*d],q=y[k-d],r=y[k],s=y[k+d],t=y[k+2*d];
            if(min(min(p,q),min(r,min(s,t)))<0) continue;
            float diff=abs(r-q);
            a.transitions++;
            a.detail+=abs(q-2*r+s);
            if(diff>.006f && diff<.055f && abs(q-p)<.0015f && abs(s-r)<.0015f && abs(t-s)<.0015f)
                a.steps++;
            if(diff>.12f) {
                a.edges++;
                if((r-q)*(r-s)>.004f && abs(s-t)<.025f) a.halos++;
                else if((q-r)*(q-p)>.004f && abs(s-t)<.025f) a.halos++;
            }
        }
    }
    return a;
}

// For a custom ICC, compare the actual relative-colorimetric 16-bit conversion
// back to the working pixels. Recycle the proof as the optional warning overlay.
void cp_proof_review(CPImage input,CPImage proof,const uint16_t *encoded,CPReview *a) {
    a->red=a->green=a->blue=a->gamut=a->black=0;
    for(size_t i=0;i<size(input);i++) {
        auto p=input.data+4*i, q=proof.data+4*i;
        const auto codes=encoded+4*i;
        if(p[3]<=1e-8f || codes[3]==0) { std::fill(q,q+4,0); continue; }
        int white=codes[3];
        a->red+=codes[0]>=white;
        a->green+=codes[1]>=white;
        a->blue+=codes[2]>=white;
        a->black+=max({codes[0],codes[1],codes[2]})<=.008f*white;
        auto v=read(p), delta=v-read(q);
        // Tolerate color transform precision and 16-bit premultiplication error.
        bool warn=max({abs(delta.r),abs(delta.g),abs(delta.b)})>max(.001f,4.f/white);
        a->gamut+=warn;
        q[3]=1;
        write(q,warn ? RGB{1,0,.55f} : grey(clamp(v.y())*.6f));
    }
}

void cp_scope(CPImage image, CPImage out, int32_t mode,const float *m) {
    int w=out.w,h=out.h;
    std::fill_n(out.data,size(out)*4,0.f);
    // 0 waveform, 1 parade, 2 vectorscope, 3 false colour, 4 gamut
    for(int j=0;j<image.h;j++) for(int i=0;i<image.w;i++) {
        const float *p=at(image,i,j);
        if(p[3]<=1e-8f) continue;
        RGB lin=read(p), v=display(lin);
        float y=v.y(),u=(i+.5f)/image.w;
        if(mode>=3) {
            RGB c=grey(clamp(lin.y())*.6f);
            if(mode==4) {
                if(outside(transform(lin,m))) c={1,0,.55f};
            } else {
                c=y<=.01f ? RGB{.32f,0,.64f} : y<.12f ? RGB{.02f,.12f,.92f} :
                  y<.4f ? RGB{.08f,.42f,.62f} : y<.5f ? RGB{0,.65f,.18f} :
                  y<.75f ? RGB{.65f,.36f,.28f} : y<.98f ? RGB{1,.73f,.02f} : RGB{1,.025f,.01f};
            }
            float *dst=at(out,i,j);
            dst[3]=1; write(dst,c);
        } else if(mode==2) {
            float b=(v.b-y)/1.84143f,r=(v.r-y)/1.54205f;
            auto a=at(out,bin(.5f+b,w),bin(.5f-r,h));
            a[0]+=.25f+clamp(v.r); a[1]+=.25f+clamp(v.g); a[2]+=.25f+clamp(v.b);
        } else if(mode==1) {
            for(int k=0;k<3;k++) {
                float val=k==0?v.r:k==1?v.g:v.b;
                at(out,bin((k+u)/3,w),bin(1-val,h))[k]+=1;
            }
        } else {
            auto a=at(out,bin(u,w),bin(1-y,h));
            a[0]+=.6f; a[1]+=1; a[2]+=.8f;
        }
    }
    if(mode>=3) return;
    for(int j=0;j<h;j++) for(int i=0;i<w;i++) {
        float *p=at(out,i,j);
        float x=i/float(w-1)-.5f, y=.5f-j/float(h-1);
        bool line=mode==2 ? (abs(x)<.002f || abs(y)<.002f || abs(std::hypot(x,y)-.45f)<.0015f)
                          : (j%((h-1)/4)==0 || (mode==1 && i%(w/3)==0));
        bool skin=mode==2 && x<0 && abs(y+1.65f*x)<.0025f;
        for(int k=0;k<3;k++) {
            float bg=skin ? (k==0?.55f:k==1?.25f:.09f) : line?.075f:.008f;
            p[k]=min(1.f,bg+.22f*std::log1p(p[k]));
        }
        p[3]=1;
    }
}
