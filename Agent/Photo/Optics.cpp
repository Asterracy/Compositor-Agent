#include "DeltaE.hpp"
using namespace photo;

namespace {
float channel(CPImage in,float x,float y,int c) {
    if(x<-.5f || y<-.5f || x>in.w-.5f || y>in.h-.5f) return 0;
    x=max(0.f,x); y=max(0.f,y);
    int l=int(x),r=min(in.w-1,l+1),u=int(y),v=min(in.h-1,u+1);
    return mix(mix(at(in,l,u)[c],at(in,r,u)[c],x-l),mix(at(in,l,v)[c],at(in,r,v)[c],x-l),y-u);
}

struct Matrix {
    double m[3][3]{};
    Matrix operator*(Matrix b) const {
        Matrix a;
        for(int i=0;i<3;i++) for(int j=0;j<3;j++) for(int k=0;k<3;k++) a.m[i][j]+=m[i][k]*b.m[k][j];
        return a;
    }
    bool invert(Matrix &out) const {
        for(int i=0;i<3;i++) for(int j=0;j<3;j++)
            out.m[j][i]=m[(i+1)%3][(j+1)%3]*m[(i+2)%3][(j+2)%3]-m[(i+2)%3][(j+1)%3]*m[(i+1)%3][(j+2)%3];
        double det=0;
        for(int j=0;j<3;j++) det+=m[0][j]*out.m[j][0];
        if(abs(det)<1e-10) return false;
        for(auto &row:out.m) for(auto &x:row) x/=det;
        return true;
    }
    bool save(float *output) const {
        for(int i=0;i<3;i++) for(int j=0;j<3;j++) {
            double x=m[i][j];
            if(!std::isfinite(x) || abs(x)>16) return false;
            output[3*i+j]=float(x);
        }
        return true;
    }
};
}

void cp_lens(CPImage src,CPImage dst,const float *q,float crop,float zoom) {
    float cx=(src.w-1)*.5f,cy=(src.h-1)*.5f;
    float diagonal=std::hypot(float(src.w),float(src.h));
    rows(src.h,[&](int y) {
        for(int x=0;x<src.w;x++) {
            float dx=(x-cx)/zoom,dy=(y-cy)/zoom;
            float distance=std::hypot(dx,dy)*crop*2;
            float r=distance/min(src.w,src.h);
            float k=1-q[0]-q[1]-q[2]+r*(q[2]+r*(q[1]+r*q[0]));
            r*=k;
            float kr=k*(q[5]+r*(q[4]+r*q[3])),kb=k*(q[8]+r*(q[7]+r*q[6]));
            float v=distance*k/diagonal; v*=v;
            float gain=1/max(.08f,1+v*(q[9]+v*(q[10]+v*q[11])));
            auto p=at(dst,x,y);
            float a=channel(src,cx+dx*k,cy+dy*k,3);
            p[3]=a;
            for(int j=0;j<3;j++) {
                float scale=j==0 ? kr : j==2 ? kb : k;
                float sx=cx+dx*scale,sy=cy+dy*scale;
                float coverage=j==1 ? a : channel(src,sx,sy,3);
                p[j]=coverage>1e-7f ? channel(src,sx,sy,j)*gain*a/coverage : 0;
            }
        }
    });
}

// Targets are sRGB code values, samples and output coefficients are linear P3.
int32_t cp_calibrate(CPImage src,const float *points,int32_t n,float radius,float ridge,float *result,float *errors) {
    if(n<3 || n>96) return 0;
    std::vector<RGB> input(n),expected(n);
    Matrix xx,xy;
    for(int i=0;i<n;i++) {
        const float *p=points+i*5;
        RGB avg{}; float count=0;
        for(int y=max(0,int(p[1]-radius));y<=min(src.h-1,int(p[1]+radius));y++)
            for(int x=max(0,int(p[0]-radius));x<=min(src.w-1,int(p[0]+radius));x++) {
                auto a=at(src,x,y);
                if(a[3]>.99f) { avg=avg+read(a); count++; }
            }
        if(!count) return 0;
        avg=avg*(1/count);
        RGB target=linear({p[2],p[3],p[4]});
        double x[]={avg.r,avg.g,avg.b};
        double y[]={target.dot({.822462f,.177538f,0}),target.dot({.033194f,.966806f,0}),
                    target.dot({.017083f,.072397f,.91052f})};
        input[i]=avg;
        expected[i]={float(y[0]),float(y[1]),float(y[2])};
        for(int j=0;j<3;j++) for(int k=0;k<3;k++) {
            xx.m[j][k]+=x[j]*x[k];
            xy.m[j][k]+=y[j]*x[k];
        }
    }
    Matrix inverse;
    if(!xx.invert(inverse)) return 0;
    for(int j=0;j<3;j++){ xx.m[j][j]+=ridge; xy.m[j][j]+=ridge; }
    if(!xx.invert(inverse) || !(xy*inverse).save(result)) return 0;
    for(int i=0;i<n;i++) {
        auto v=input[i];
        auto row=[&](int j){return v.dot({result[j],result[j+1],result[j+2]});};
        auto target=lab(expected[i]);
        errors[2*i]=float(deltaE00(lab(v),target));
        errors[2*i+1]=float(deltaE00(lab({row(0),row(3),row(6)}),target));
    }
    return 1;
}

namespace {
Matrix camera(const float *c) {
    Matrix xyz{{{.48657095,.26566769,.19821729},{.22897456,.69173852,.07928691},{0,.04511338,1.04394437}}};

    Matrix a;
    for(int i=0;i<9;i++) a.m[i/3][i%3]=c[i];
    auto b=a*xyz;
    for(auto &row:b.m) {
        double sum=row[0]+row[1]+row[2];
        if(abs(sum)<1e-8) return Matrix{};
        for(auto &x:row) x/=sum;
    }
    return b;
}
}

int32_t cp_camera_matrix(const float *profile,float *toP3) {
    Matrix inv;
    return camera(profile).invert(inv) && inv.save(toP3);
}

// Camera matrices map XYZ to camera RGB. Compute a relative transform
// on an already developed frame, preserving its adopted neutral.
int32_t cp_relative(const float *base,const float *profile,float *adjustment) {
    Matrix inv,dummy;
    auto reference=camera(base);
    return reference.invert(dummy) && camera(profile).invert(inv) && (inv*reference).save(adjustment);
}

// The input is already balanced, so the profile forward matrix consumes
// the normalized reference camera coordinates. Bradford XYZ D50 -> P3 D65.
int32_t cp_forward(const float *base,const float *forward,float *result) {
    Matrix toP3{{{2.40393410,-.99003042,-.39761364},{-.84227000,1.79895800,.01604563},
                 {.04819384,-.09738519,1.27367137}}};
    Matrix fm,inv;
    for(int i=0;i<9;i++) fm.m[i/3][i%3]=forward[i];
    auto adjusted=toP3*fm;
    for(auto &row:adjusted.m) {
        double neutral=row[0]+row[1]+row[2];
        if(abs(neutral-1)>.005) return 0;
        for(auto &entry:row) entry/=neutral;
    }
    auto input=camera(base);
    return adjusted.invert(inv) && input.invert(inv) && (adjusted*input).save(result);
}
