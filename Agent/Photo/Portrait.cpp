// Fixed-model evaluation for the optional MediaPipe Selfie Multiclass v1.
// Verify the exact bytes before interpreting any model offsets. No model
// bytes are shipped. NHWC throughout. Accelerate on Mac, scalar in Linux tests.
#include "Pixel.hpp"
#include <cstring>
#ifdef __APPLE__
#define ACCELERATE_NEW_LAPACK
#include <Accelerate/Accelerate.h>
#include <CommonCrypto/CommonDigest.h>
#else
#include <openssl/sha.h>
#endif
using namespace photo;

namespace {
using Addr=const uint8_t *;
template<typename T=int> T value(Addr p) {
    T x;
    std::memcpy(&x,p,sizeof x);
    return x;
}
Addr ref(Addr p) { return p+value(p); }
Addr field(Addr table,int index) {
    auto vt=table-value(table);
    int key=4+index*2;
    if (key>=value<uint16_t>(vt)) return nullptr;
    int delta=value<uint16_t>(vt+key);
    return delta ? table+delta : nullptr;
}
int number(Addr table,int index) {
    auto p=field(table,index);
    return p ? value(p) : 0;
}
Addr list(Addr table,int index) { return ref(field(table,index))+4; }
Addr entry(Addr table,int fieldIndex,int i) { return ref(list(table,fieldIndex)+4*i); }

struct Tensor {
    int n=1,h=1,w=1,c=1,uses=0;
    std::vector<float> v;
    int count() const { return n*h*w*c; }
    float *pixel(int y,int x) { return v.data()+(y*w+x)*c; }
    float *edge(int y,int x) { return pixel(std::clamp(y,0,h-1),std::clamp(x,0,w-1)); }
};

void conv(Tensor &a, Tensor &weight, Tensor &bias, Tensor &out, int op, bool relu) {
    int k=weight.w, step=max(1,a.h/out.h);
    int off=max(0,(out.h-1)*step+k-a.h)/2;
    auto W=weight.v.data();
    if(op==4) {
        for(int y=0;y<out.h;y++) for(int x=0;x<out.w;x++) {
            float *q=out.pixel(y,x);
            for(int j=0;j<k;j++) for(int i=0;i<k;i++) {
                int sy=y*step+j-off,sx=x*step+i-off;
                if(sy<0 || sy>=a.h || sx<0 || sx>=a.w) continue;
                float *p=a.pixel(sy,sx);
                for(int l=0;l<a.c;l++) q[l]+=p[l]*W[(j*k+i)*a.c+l];
            }
        }
    } else if(op==67) {
        for(int y=0;y<out.h;y++) for(int x=0;x<out.w;x++) {
            auto p=a.pixel(y/2,x/2), q=out.pixel(y,x);
            for(int l=0;l<out.c;l++) {
                auto f=W+((l*2+y%2)*2+x%2)*a.c;
                for(int c=0;c<a.c;c++) q[l]+=p[c]*f[c];
            }
        }
    } else {
        std::vector<float> patches;
        const int m=out.h*out.w, depth=k*k*a.c;
        auto data=a.v.data();
        if(k>1) {
            patches.resize(m*depth);
            for(int y=0;y<out.h;y++) for(int x=0;x<out.w;x++)
                for(int j=0;j<k;j++) for(int i=0;i<k;i++) {
                    int sy=y*step+j-off,sx=x*step+i-off;
                    if(sy<0 || sy>=a.h || sx<0 || sx>=a.w) continue;
                    std::copy_n(a.pixel(sy,sx),a.c,patches.data()+(y*out.w+x)*depth+(j*k+i)*a.c);
                }
            data=patches.data();
        }
#ifdef __APPLE__
        cblas_sgemm(CblasRowMajor,CblasNoTrans,CblasTrans,m,out.c,depth,1,data,depth,W,depth,0,out.v.data(),out.c);
#else
        for(int i=0;i<m;i++) for(int j=0;j<out.c;j++) {
            float s=0;
            for(int l=0;l<depth;l++) s+=data[i*depth+l]*W[j*depth+l];
            out.v[i*out.c+j]=s;
        }
#endif
    }
    for(int i=0;i<out.count();i++) {
        auto x=out.v[i]+bias.v[i%out.c];
        out.v[i]=relu ? max(0.f,x) : x;
    }
}
}

int32_t cp_verified_portrait_v1(const uint8_t *bytes,size_t length,const float *rgb,float *logits) {
    if(length!=16371837 || !bytes || std::memcmp(bytes+4,"TFL3",4)!=0) return 0;
    static const uint8_t expected[]={
        0xc6,0x74,0x8b,0x12,0x53,0xa9,0x90,0x67,0xef,0x71,0xf7,0xe2,0x6c,0xa7,0x10,0x96,
        0xcd,0x44,0x9b,0xae,0xfa,0x8f,0x10,0x19,0x00,0xea,0x23,0x01,0x65,0x07,0xe0,0xe0
    };
    uint8_t digest[32];
#ifdef __APPLE__
    CC_SHA256(bytes,CC_LONG(length),digest);
#else
    SHA256(bytes,length,digest);
#endif
    if(std::memcmp(digest,expected,sizeof digest)!=0) return 0;
    auto model=ref(bytes),graph=entry(model,2,0);
    std::vector<Tensor> tensors(373);
    for(int i=0;i<373;i++) {
        auto t=entry(graph,0,i);
        auto dims=list(t,0);
        int rank=value(dims-4);
        auto &a=tensors[i];
        if(rank==4) { a.n=value(dims); a.h=value(dims+4); a.w=value(dims+8); }
        if(rank>0) a.c=value(dims+4*(rank-1));
        auto buffer=entry(model,4,number(t,2));
        if(field(buffer,0)) {
            a.v.resize(a.count());
            std::memcpy(a.v.data(),list(buffer,0),a.count()*4);
        }
    }
    tensors[0].v.assign(rgb,rgb+256*256*3);
    for(int i=0;i<175;i++) {
        auto inputs=list(entry(graph,3,i),1);
        for(int j=0;j<value(inputs-4);j++) tensors[value(inputs+4*j)].uses++;
    }
    for(int i=0;i<175;i++) {
        auto op=entry(graph,3,i),inputs=list(op,1);
        auto code=number(entry(model,1,number(op,0)),3);
        auto &out=tensors[value(list(op,2))];
        auto arg=[&](int j)->Tensor& { return tensors[value(inputs+4*j)]; };
        auto &a=arg(0);
        out.v.resize(out.count());
        if(code==3 || code==4 || code==67) {
            auto opt=ref(field(op,4)), activation=field(opt,code==4?4:3);
            bool relu=activation && *activation==1;
            if(code==67) conv(arg(2),arg(1),arg(3),out,code,false);
            else conv(a,arg(1),arg(2),out,code,relu);
        } else if(code==0 || code==18) {
            auto &b=arg(1);
            for(int j=0;j<out.count();j++) {
                int row=j/out.c;
                int idx=((row/out.w)%b.h*b.w+row%out.w%b.w)*b.c+j%out.c%b.c;
                out.v[j]=code==0 ? a.v[j]+b.v[idx] : a.v[j]*b.v[idx];
            }
        } else if(code==22) {
            out.v=a.v;
        } else if(code==39) {
            for(int n=0;n<a.n;n++) for(int y=0;y<a.h;y++) for(int x=0;x<a.w;x++)
                std::copy_n(a.pixel(n*a.h+y,x),a.c,out.pixel(n*a.w+x,y));
        } else if(code==74) {
            for(int y=0;y<a.h;y++) for(int x=0;x<a.w;x++) for(int c=0;c<a.c;c++)
                out.pixel(y,0)[c]+=a.pixel(y,x)[c];
        } else if(code==25) {
            for(int j=0;j<a.count();j+=a.c) {
                float peak=*std::max_element(a.v.data()+j,a.v.data()+j+a.c),sum=0;
                for(int k=j;k<j+a.c;k++) { out.v[k]=std::exp(a.v[k]-peak); sum+=out.v[k]; }
                for(int k=j;k<j+a.c;k++) out.v[k]/=sum;
            }
        } else if(code==23 || code==97) {
            for(int y=0;y<out.h;y++) for(int x=0;x<out.w;x++) {
                auto dst=out.pixel(y,x);
                if(code==97) std::copy_n(a.pixel(y/2,x/2),a.c,dst);
                else {
                    float fx=(x+.5f)*a.w/out.w-.5f,fy=(y+.5f)*a.h/out.h-.5f;
                    int l=int(std::floor(fx)),t=int(std::floor(fy));
                    auto p=a.edge(t,l),q=a.edge(t,l+1),r=a.edge(t+1,l),s=a.edge(t+1,l+1);
                    for(int j=0;j<a.c;j++) dst[j]=mix(mix(p[j],q[j],fx-l),mix(r[j],s[j],fx-l),fy-t);
                }
            }
        } else return 0;
        for(int k=0;k<value(inputs-4);k++) if(--arg(k).uses==0) std::vector<float>().swap(arg(k).v);
    }
    std::copy_n(tensors[372].v.data(),256*256*6,logits);
    return 1;
}
