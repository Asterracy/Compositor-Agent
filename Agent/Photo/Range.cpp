#include "Pixel.hpp"
using namespace photo;

void cp_select(CPImage input, CPRange q, float *mask) {
    const float cs=std::cos(q.angle), sn=std::sin(q.angle);
    const float dx=q.c-q.a, dy=q.d-q.b, len2=dx*dx+dy*dy;
    for (int y=0;y<input.h;y++) for (int x=0;x<input.w;x++) {
        const size_t i=size_t(y)*input.w+x;
        const float u=x+.5f-q.a, v=y+.5f-q.b;
        if (q.kind==4) { // linear, black at start to white at end
            mask[i]=clamp((u*dx+v*dy)/len2);
        } else if (q.kind==5) {
            const float rx=(u*cs+v*sn)/q.c, ry=(v*cs-u*sn)/q.d;
            mask[i]=1-ramp(q.inner,1,std::sqrt(rx*rx+ry*ry));
        } else {
            auto p=input.data+4*i;
            if (p[3]<=1e-8f) { mask[i]=0; continue; }
            const RGB rgb=display(read(p));
            float t=clamp(q.channel==1 ? rgb.r : q.channel==2 ? rgb.g :
                          q.channel==3 ? rgb.b : q.channel==4 ? rgb.sat() : rgb.y());
            if (!q.kind) {
                mask[i]=ramp(q.a,q.b,t)*ramp(-q.d,-q.c,-t);
            } else {
                if (q.kind==2) t=1-t;
                if (q.kind==3) t=4*t*(1-t);
                mask[i]=std::pow(t,float(q.level));
            }
        }
    }
}

void cp_combine(float *a, const float *b, size_t count, int32_t mode) {
    for (size_t i=0;i<count;i++) {
        switch(mode) {
        case 0: a[i]=max(a[i],b[i]); break;
        case 1: a[i]*=b[i]; break;
        case 2: a[i]*=1-b[i]; break;
        case 3: a[i]=1-a[i]; break;
        }
    }
}
