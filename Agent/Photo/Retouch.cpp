#include "Pixel.hpp"
using namespace photo;

void cp_frequency(CPImage a,CPImage low,CPImage soft,int32_t mode,float detail,float soften) {
    for(size_t i=0;i<size(a);i++) {
        auto p=a.data+4*i;
        auto b=read(low.data+4*i),hi=read(p)-b;
        if(mode==0) write(p,b);
        else if(mode==1) write(p,grey(.5f)+hi*.5f);
        else {
            auto s=read(soft.data+4*i);
            float edge=abs(b.y()-s.y())/(.03f+abs(b.y()));
            write(p,mix(b,s,soften/(1+edge*edge*30))+hi*detail);
        }
    }
}

// Evaluate the shortest distance to a polyline. A point repeated by a tablet
// never changes the strength of this stroke.
void cp_stroke(float *map,int32_t w,int32_t h,const float *p,int32_t n,float r,float hardness,float ev) {
    float x0=p[0],x1=x0,y0=p[1],y1=y0;
    for(int i=1;i<n;i++) {
        x0=min(x0,p[i*2]); x1=max(x1,p[i*2]);
        y0=min(y0,p[i*2+1]); y1=max(y1,p[i*2+1]);
    }
    int l=max(0,int(x0-r)),t=max(0,int(y0-r)),right=min(w,int(x1+r+1)),bottom=min(h,int(y1+r+1));
    if(l>=right || t>=bottom) return;
    std::vector<float> coverage(size_t(right-l)*(bottom-t));
    for(int i=0;i<max(1,n-1);i++) {
        float ax=p[i*2],ay=p[i*2+1],bx=n==1 ? ax : p[2*i+2],by=n==1 ? ay : p[2*i+3];
        float dx=bx-ax,dy=by-ay,len=max(1e-7f,dx*dx+dy*dy);
        for(int y=max(t,int(min(ay,by)-r));y<min(bottom,int(max(ay,by)+r+1));y++)
            for(int x=max(l,int(min(ax,bx)-r));x<min(right,int(max(ax,bx)+r+1));x++) {
                float k=clamp(((x+.5f-ax)*dx+(y+.5f-ay)*dy)/len);
                float u=x+.5f-ax-k*dx,v=y+.5f-ay-k*dy;
                float d=std::sqrt(u*u+v*v)/r;
                auto &a=coverage[(y-t)*(right-l)+x-l];
                a=max(a,1-ramp(hardness,1,d));
            }
    }
    for(int y=t;y<bottom;y++) for(int x=l;x<right;x++)
        map[y*w+x]+=ev*coverage[(y-t)*(right-l)+x-l];
}

void cp_dodge(CPImage image,const float *map,float ev,int32_t mapOnly) {
    for(size_t i=0;i<size(image);i++) {
        float t=std::clamp(ev+(map ? map[i] : 0),-12.f,12.f);
        auto p=image.data+4*i;
        write(p,mapOnly ? grey(.5f+t*.25f) : read(p)*std::exp2(t));
    }
}

void cp_spots(CPImage src,float *mask,int32_t r,float threshold,int32_t type) {
    rows(src.h,[&](int y) {
        for(int x=0;x<src.w;x++) {
            float ring[8];
            int n=0;
            for(int j=-1;j<=1;j++) for(int i=-1;i<=1;i++) if(i || j)
                ring[n++]=display(sample(src,x+i*r,y+j*r).y());
            std::sort(ring,ring+8);
            float delta=display(sample(src,x,y).y())-(ring[3]+ring[4])*.5f;
            float v=type==1 ? -delta : type==2 ? delta : abs(delta);
            float error=v-(ring[6]-ring[1])*.9f;
            mask[y*src.w+x]=ramp(threshold,threshold*1.7f,error);
        }
    });
}

namespace {
struct Hole { int i,depth; };
struct RNG {
    uint32_t value;
    int jitter(int radius) {
        value=1664525u*value+1013904223u;
        return int((value>>5)%uint32_t(radius*2+1))-radius;
    }
};
}

// PatchMatch-style propagation and shrinking random search. Evaluate a coarse
// and a fine texture ring. Fill the boundary first so synthesized neighbours
// can guide deeper pixels, but never become source material.
int32_t cp_repair(CPImage target,CPImage source,CPImage out,const float *mask,CPRepair q) {
    const int w=target.w,h=target.h;
    if(w!=source.w || h!=source.h || w!=out.w || h!=out.h) return 0;
    int top=h,left=w,bottom=-1,right=-1;
    size_t count=0;
    for(int y=0;y<h;y++) for(int x=0;x<w;x++) if(mask[y*w+x]>.001f) {
        top=min(top,y); left=min(left,x); bottom=max(bottom,y); right=max(right,x); count++;
    }
    if(count==0 || count>4000000) return 0;
    std::vector<Hole> holes;
    int rw=right-left+1,rh=bottom-top+1;
    const auto local=[=](int x,int y){return (y-top)*rw+x-left;};
    std::vector<int> offsets(size_t(rw)*rh),dist(offsets.size());
    auto depth=[&](int x,int y)->int {
        return x<left || x>right || y<top || y>bottom ? 0 : dist[local(x,y)];
    };
    for(int y=top;y<=bottom;y++) for(int x=left;x<=right;x++)
        if(mask[y*w+x]>.001f) dist[local(x,y)]=1+min(depth(x-1,y),depth(x,y-1));
    for(int y=bottom;y>=top;y--) for(int x=right;x>=left;x--) if(mask[y*w+x]>.001f) {
        int &d=dist[local(x,y)];
        d=min(d,1+min(depth(x+1,y),depth(x,y+1)));
        holes.push_back({y*w+x,d});
    }
    std::stable_sort(holes.begin(),holes.end(),[](Hole a,Hole b){return a.depth<b.depth;});
    RNG rng{q.seed};
    for(int pass=0;pass<(q.clone?1:q.passes);pass++) {
        for(auto &hole:holes) {
            int i=hole.i,x=i%w,y=i/w,best=offsets[local(x,y)];
            RGB correction{};
            float score=1e30f;
            auto consider=[&](int sx,int sy) {
                if(!q.clone && (abs(sx-x)>q.search || abs(sy-y)>q.search)) return;
                if(sx<0 || sx>=w || sy<0 || sy>=h || at(source,sx,sy)[3]<.5f) return;
                if(!q.sampled && mask[sy*w+sx]>.001f) return;
                float cost=0,n=0;
                RGB diff{};
                for(int r=q.radius;r>=1;r=r==1?0:1) {
                    for(int v=-1;v<=1;v++) for(int u=-1;u<=1;u++) {
                        if(!u && !v) continue;
                        int ax=x+u*r,ay=y+v*r,bx=sx+u*r,by=sy+v*r;
                        if(ax<0 || ax>=w || ay<0 || ay>=h || bx<0 || bx>=w || by<0 || by>=h) continue;
                        if(!q.sampled && mask[by*w+bx]>.001f) continue;
                        if(!pass && depth(ax,ay)>=hole.depth) continue;
                        RGB d=sample(out,ax,ay)-sample(source,bx,by);
                        float weight=r==1 ? 1 : .5f;
                        cost+=weight*d.dot(d); diff=diff+d*weight; n+=weight;
                    }
                }
                if(!n && !q.clone) return;
                diff=diff*(1/max(1.f,n));
                float distance=float((sx-x)*(sx-x))+float((sy-y)*(sy-y));
                cost=cost/max(1.f,n)-(q.heal?.82f:0.f)*diff.dot(diff)+distance*1e-9f;
                if(cost<score) {
                    score=cost; best=sy*w+sx-i;
                    correction=q.heal ? diff : RGB{};
                }
            };
            if(q.clone) consider(x+q.dx,y+q.dy);
            else {
                if(pass) consider((i+best)%w,(i+best)/w);
                for(int j=-1;j<=1;j++) for(int k=-1;k<=1;k++) if(depth(x+j,y+k)>0) {
                    int other=offsets[local(x+j,y+k)];
                    if(other || q.sampled) {
                        int from=i+j+k*w+other;
                        consider(from%w-j,from/w-k);
                    }
                }
                for(int r=q.search;r>=1;r/=2) {
                    int origin=score<1e29f ? i+best : i;
                    for(int tries=0;tries<3;tries++)
                        consider(origin%w+rng.jitter(r),origin/w+rng.jitter(r));
                }
                if(score>1e29f) {
                    for(int r=1;r<=q.search && score>1e29f;r++) {
                        consider(x+r,y); consider(x-r,y); consider(x,y+r); consider(x,y-r);
                    }
                }
            }
            if(score>1e29f) return 0;
            offsets[local(x,y)]=best;
            auto p=out.data+i*4,src=source.data+(i+best)*4;
            if(q.layer || q.clone || p[3]<=1e-8f) p[3]=src[3];
            write(p,read(src)+correction);
        }
    }
    if(q.layer) {
        for(size_t i=0;i<size(out);i++) for(int c=0;c<4;c++) out.data[4*i+c]*=mask[i];
    }
    if(!q.layer) for(auto hole:holes) {
        auto p=out.data+4*hole.i,b=target.data+4*hole.i;
        for(int c=0;c<4;c++) p[c]=mix(b[c],p[c],mask[hole.i]);
    }
    return 1;
}
