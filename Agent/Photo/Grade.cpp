#include "Pixel.hpp"
#include <cstdio>
using namespace photo;

namespace {
// Monotone Hermite interpolation avoids overshoots at zero saturation and local extrema.
float tangent(float a, float b) {
    return a*b<=0 ? 0 : 2*a*b/(a+b);
}
constexpr int end=4096;
float lookup(const float *table,float x) {
    float k=clamp(x)*end;
    int i=min(end-1,int(k));
    return mix(table[i],table[i+1],k-i);
}

RGB rotate(RGB c, float h, float degrees) {
    if (degrees==0) return c;
    h+=degrees/360; h-=std::floor(h);
    RGB v{clamp(abs(h*6-3)-1),clamp(2-abs(h*6-2)),clamp(2-abs(h*6-4))};
    return grey(c.low())+v*(c.peak()-c.low());
}
RGB preserve(RGB a, RGB b) { return b+grey(a.y()-b.y()); }
RGB matrix(const float *m, RGB a) {
    return {a.dot({m[0],m[1],m[2]}),a.dot({m[3],m[4],m[5]}),a.dot({m[6],m[7],m[8]})};
}
}

void cp_curve(float *out, const float *xy, int32_t n, int32_t cyclic) {
    auto x=[=](int i){ return xy[2*((i+n)%n)] + (i<0 ? -1 : i>=n ? 1 : 0); };
    auto y=[=](int i){ return xy[2*((i+n)%n)+1]; };
    auto slope=[&](int i){ return (y(i+1)-y(i))/(x(i+1)-x(i)); };
    auto deriv=[&](int i){
        if (!cyclic && (i==0 || i==n-1)) return slope(i==0 ? 0 : n-2);
        return tangent(slope(i-1),slope(i));
    };
    int i=-1;
    for(int k=0;k<=end;k++) {
        float u=float(k)/end;
        while(i+1<n && x(i+1)<=u) i++;
        if (n==1 || (!cyclic && (i<0 || i==n-1))) { out[k]=y(max(i,0)); continue; }
        float dx=x(i+1)-x(i), t=(u-x(i))/dx;
        out[k]=mix(y(i),y(i+1),smooth(t))+dx*t*(1-t)*((1-t)*deriv(i)-t*deriv(i+1));
    }
}

void cp_curves(CPImage image, const float *tables) {
    for(size_t i=0;i<size(image);i++) {
        float *p=image.data+i*4;
        RGB orig=read(p), v=display(orig);
        float h=hue(v), s=v.sat(), l=v.y();
        auto atCurve=[&](int j,float x){ return lookup(tables+j*(end+1),x); };
        float dh=atCurve(0,h), sat=atCurve(1,h)*atCurve(3,l)*atCurve(4,s);
        float ev=atCurve(2,h)*smooth(s*40)+atCurve(5,s);
        RGB b=dh==0 ? orig : preserve(orig,linear(rotate(v,h,dh)));
        write(p,mix(grey(b.y()),b,sat)*std::exp2(ev));
    }
}

void cp_matrix(CPImage image, const float *m, int32_t keep) {
    for(size_t i=0;i<size(image);i++) {
        float *p=image.data+i*4;
        RGB a=read(p), b=matrix(m,a)+RGB{m[9],m[10],m[11]};
        write(p,keep ? preserve(a,b) : b);
    }
}

// 0: hue/saturation warp handles. 1: shadow/mid/high log wheels. 2: selective CMYK.
void cp_grade(CPImage image,int32_t mode,const float *controls,int32_t count) {
    for(size_t i=0;i<size(image);i++) {
        float *p=image.data+i*4;
        RGB orig=read(p), v=display(orig);
        float h=hue(v), s=v.sat(), y=clamp(v.y());
        if (mode==0) {
            float angle=0,gain=0;
            for(int j=0;j<count;j++) {
                auto q=controls+6*j;
                float dh=abs(h-q[0]);
                float a=min(dh,1-dh)/q[2], b=(s-q[1])/q[3];
                float influence=smooth(1-std::sqrt(a*a+b*b));
                angle+=influence*q[4]; gain+=influence*q[5];
            }
            auto c=preserve(orig,linear(rotate(v,h,angle)));
            write(p,mix(grey(c.y()),c,max(0.f,1+gain)));
        } else if (mode==1) {
            float stops=std::log2(max(orig.y(),1e-7f)/.18f);
            float low=1-ramp(controls[9]-1,controls[9]+1,stops);
            float high=ramp(controls[10]-1,controls[10]+1,stops);
            float gain[3];
            for (int j=0;j<3;j++)
                gain[j]=std::exp2(low*controls[j]+(1-low-high)*controls[3+j]+high*controls[6+j]);
            write(p,orig*RGB{gain[0],gain[1],gain[2]});
        } else {
            RGB shift{};
            for(int j=0;j<9;j++) {
                float t=abs(h*6-j);
                float w=j<6 ? s*max(0.f,1-min(t,6-t)) :
                    (1-s)*(j==6 ? y*y : j==7 ? 2*y*(1-y) : (1-y)*(1-y));
                auto q=controls+4*j;
                shift=shift+(RGB{q[0],q[1],q[2]}+grey(q[3]))*w;
            }
            write(p,linear(v-shift));
        }
    }
}

// Standard red-fastest .cube, display-encoded P3. Interpolate independently on all three axes.
void cp_cube(CPImage image,const float *lut,int32_t n,const float *domain,float strength) {
    for(size_t i=0;i<size(image);i++) {
        float *p=image.data+4*i;
        RGB a=read(p), v=display(a);
        auto axis=[&](float t,int j){ return (n-1)*clamp((t-domain[j])/(domain[j+3]-domain[j])); };
        float r=axis(v.r,0),g=axis(v.g,1),b=axis(v.b,2);
        int ri=min(n-2,int(r)),gi=min(n-2,int(g)),bi=min(n-2,int(b));
        auto row=[&](int j,int k) {
            auto t=lut+3*((k*n+j)*n+ri);
            return mix(RGB{t[0],t[1],t[2]},RGB{t[3],t[4],t[5]},r-ri);
        };
        auto slice=[&](int k){ return mix(row(gi,k),row(gi+1,k),g-gi); };
        write(p,mix(a,linear(mix(slice(bi),slice(bi+1),b-bi)),strength));
    }
}

void cp_lut_grid(CPImage image,int32_t n) {
    for(int b=0;b<n;b++) for(int g=0;g<n;g++) for(int r=0;r<n;r++) {
        float *p=at(image,r+n*g,b);
        p[3]=1;
        write(p,linear(RGB{float(r),float(g),float(b)}*(1.f/(n-1))));
    }
}

int32_t cp_lut_write(CPImage image,int32_t n,const char *path) {
    if(image.w!=n*n || image.h!=n) return 0;
    std::FILE *file=std::fopen(path,"wx");
    if(!file) return 0;
    bool ok=std::fprintf(file,"TITLE \"Compositor Agent - Display P3\"\nLUT_3D_SIZE %d\n",n)>0;
    for(size_t i=0;ok && i<size(image);i++) {
        RGB v=display(read(image.data+4*i));
        ok=v.low()>=-64 && v.peak()<=64 && std::fprintf(file,"%.9g %.9g %.9g\n",v.r,v.g,v.b)>0;
    }
    return std::fclose(file)==0 && ok;
}
