#pragma once
#include "Pixel.hpp"

namespace photo {
struct Lab { double l,a,b; };

// Linear Display P3 to XYZ D50 (Bradford), then CIELAB.
inline Lab lab(RGB v) {
    auto f=[](double x) {
        constexpr double t=6./29;
        return x>t*t*t ? std::cbrt(x) : x/(3*t*t)+4./29;
    };
    double x=f((.51514644*v.r+.29200998*v.g+.15713925*v.b)/.96429567);
    double y=f(.24120032*v.r+.69222254*v.g+.06657714*v.b);
    double z=f((-.00105015*v.r+.04187826*v.g+.78427647*v.b)/.82510458);
    return {116*y-16,500*(x-y),200*(y-z)};
}

// CIEDE2000 with unit lightness, chroma and hue weighting factors.
inline double deltaE00(Lab p,Lab q) {
    constexpr double rad=3.14159265358979323846/180;
    auto square=[](double x) {return x*x;};
    auto chroma=[](Lab v) {return std::hypot(v.a,v.b);};
    auto ratio=[](double c) {return c>0 ? 1/std::sqrt(1+std::pow(25/c,7)) : 0.;};
    auto angle=[](Lab v) {
        double a=std::atan2(v.b,v.a)/rad;
        return a<0 ? a+360 : a;
    };
    double g=.5*(1-ratio((chroma(p)+chroma(q))/2));
    p.a*=1+g; q.a*=1+g;
    double a=chroma(p),b=chroma(q),c=(a+b)/2,l=(p.l+q.l)/2;
    double hp=angle(p),hq=angle(q),h=(hp+hq)/2,dh=hq-hp;
    if(a*b==0) { h=hp+hq; dh=0; }
    else if(abs(dh)>180) { h+=h<180 ? 180 : -180; dh+=dh>0 ? -360 : 360; }
    double t=1-.17*std::cos((h-30)*rad)+.24*std::cos(2*h*rad)
              +.32*std::cos((3*h+6)*rad)-.20*std::cos((4*h-63)*rad);
    double rt=-2*ratio(c)*std::sin(60*rad*std::exp(-square((h-275)/25)));
    double dl=(q.l-p.l)/(1+.015*square(l-50)/std::sqrt(20+square(l-50)));
    double dc=(b-a)/(1+.045*c);
    double dH=2*std::sqrt(a*b)*std::sin(dh*rad/2)/(1+.015*c*t);
    return std::sqrt(dl*dl+dc*dc+dH*dH+rt*dc*dH);
}
} // namespace photo
