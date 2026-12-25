#pragma once
#include "Pixel.hpp"

namespace photo {
using H=CPHomography;
struct Point { double x,y; };
inline Point project(H m,double x,double y) {
    double z=x*m.g+y*m.h+1;
    return {(m.a*x+m.b*y+m.c)/z,(m.d*x+m.e*y+m.f)/z};
}
inline bool finite(H m) {
    for(double v:{m.a,m.b,m.c,m.d,m.e,m.f,m.g,m.h}) if(!std::isfinite(v)) return false;
    return true;
}
inline bool inverse(H m,H &r) {
    double z=m.a*m.e-m.d*m.b;
    if(abs(z)<1e-12) return false;
    r={(m.e-m.f*m.h)/z,(m.c*m.h-m.b)/z,(m.b*m.f-m.c*m.e)/z,
       (m.f*m.g-m.d)/z,(m.a-m.c*m.g)/z,(m.c*m.d-m.a*m.f)/z,
       (m.d*m.h-m.e*m.g)/z,(m.b*m.g-m.a*m.h)/z};
    return finite(r) && abs(m.a*r.a+m.b*r.d+m.c*r.g)>1e-10;
}
inline bool interpolate(CPImage src,double x,double y,float *p) {
    if(!(x>=-.5 && x<src.w-.5 && y>=-.5 && y<src.h-.5)) return false;
    x=std::clamp(x,0.,double(src.w-1)); y=std::clamp(y,0.,double(src.h-1));
    int left=int(x),right=min(left+1,src.w-1),top=int(y),bottom=min(top+1,src.h-1);
    auto a=at(src,left,top),b=at(src,right,top),c=at(src,left,bottom),d=at(src,right,bottom);
    for(int j=0;j<4;j++) p[j]=mix(mix(a[j],b[j],x-left),mix(c[j],d[j],x-left),y-top);
    return p[3]>1e-5f;
}
}
