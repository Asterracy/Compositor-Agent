#pragma once
#include "Photo.h"
#include <algorithm>
#include <cmath>
#include <vector>
#ifdef __APPLE__
#include <dispatch/dispatch.h>
#endif

namespace photo {
template<class F> void rows(int height,F body) {
#ifdef __APPLE__
    if(height>=128) {
        dispatch_apply_f(height,dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),&body,
                         [](void *ctx,size_t i){ (*static_cast<F *>(ctx))(int(i)); });
        return;
    }
#endif
    for(int i=0;i<height;i++) body(i);
}
using std::max;
using std::min;
using std::abs;
constexpr float pi = 3.14159265358979323846f;
inline float clamp(float a) { return std::clamp(a, 0.f, 1.f); }
inline float mix(float a, float b, float t) { return a+(b-a)*t; }
inline float smooth(float t) { t = clamp(t); return t*t*(3-2*t); }
inline float ramp(float a, float b, float x) { return a==b ? float(x>=a) : smooth((x-a)/(b-a)); }

struct RGB {
    float r, g, b;
    RGB operator+(RGB o) const { return {r+o.r,g+o.g,b+o.b}; }
    RGB operator-(RGB o) const { return {r-o.r,g-o.g,b-o.b}; }
    RGB operator*(float f) const { return {r*f,g*f,b*f}; }
    RGB operator*(RGB o) const { return {r*o.r,g*o.g,b*o.b}; }
    float peak() const { return max(r,max(g,b)); }
    float low() const { return min(r,min(g,b)); }
    float sat() const { return peak() > 1e-8f ? clamp((peak()-low())/peak()) : 0; }
    float dot(RGB o) const { return r*o.r + g*o.g + b*o.b; }
    float y() const { return dot({.22897456f,.69173852f,.07928691f}); } // Display P3, D65
};
inline float hue(RGB c) {
    float a=c.peak(), d=a-c.low();
    if (d<1e-7f) return 0;
    float t=a==c.r ? (c.g-c.b)/d : a==c.g ? 2+(c.b-c.r)/d : 4+(c.r-c.g)/d;
    return t<0 ? (t+6)/6 : t/6;
}
inline RGB grey(float x) { return {x,x,x}; }
inline RGB mix(RGB a, RGB b, float t) { return a+(b-a)*t; }
inline RGB read(const float *p) {
    return p[3]>1e-8f ? RGB{p[0],p[1],p[2]}*(1.f/p[3]) : RGB{};
}
inline void write(float *p, RGB v) {
    p[0]=v.r*p[3]; p[1]=v.g*p[3]; p[2]=v.b*p[3];
}
inline float *at(CPImage a, int x, int y) { return a.data+4*(size_t(y)*a.w+x); }
inline RGB sample(CPImage a, int x, int y) {
    return read(at(a,std::clamp(x,0,a.w-1),std::clamp(y,0,a.h-1)));
}
inline size_t size(CPImage a) { return size_t(a.w)*a.h; }
inline float display(float v) {
    float x=abs(v);
    return std::copysign(x<=.0031308f ? 12.92f*x : 1.055f*std::pow(x,1.f/2.4f)-.055f,v);
}
inline float linear(float v) {
    float x=abs(v);
    return std::copysign(x<=.04045f ? x/12.92f : std::pow((x+.055f)/1.055f,2.4f),v);
}
inline RGB display(RGB v) { return {display(v.r),display(v.g),display(v.b)}; }
inline RGB linear(RGB v) { return {linear(v.r),linear(v.g),linear(v.b)}; }
} // namespace photo
