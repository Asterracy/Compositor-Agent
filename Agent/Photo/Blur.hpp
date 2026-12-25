#pragma once
#include "Pixel.hpp"

namespace photo {
// A running sum keeps cost independent of radius. Clamp-to-edge so a flat
// exposure stays flat even at the edge of a small crop.
inline void box(std::vector<float> &plane,int w,int h,int radius,int passes=1) {
    if(radius<1) return;
    std::vector<float> work(plane.size());
    auto scan=[radius](const float *src,float *dst,int count,int step) {
        const double scale=1./(radius*2+1);
        auto at=[=](int j){return src[std::clamp(j,0,count-1)*step];};
        double sum=0;
        for(int j=-radius;j<=radius;j++) sum+=at(j);
        for(int i=0;i<count;i++) {
            dst[i*step]=float(sum*scale);
            sum+=double(at(i+radius+1))-at(i-radius);
        }
    };
    for(int i=0;i<passes;i++) {
        rows(h,[&](int y) { scan(plane.data()+w*y,work.data()+w*y,w,1); });
        rows(w,[&](int x) { scan(work.data()+x,plane.data()+x,h,w); });
    }
}
}
