#include "Geometry.hpp"
#include <array>
#include <numeric>
using namespace photo;

namespace {
struct Frame {
    int w,h;
    std::vector<float> light;
    Frame(CPImage im,int k): w(im.w/k), h(im.h/k), light(size_t(w)*h) {
        rows(h,[&](int y) {
            for(int x=0;x<w;x++) {
                double sum=0;
                for(int j=0;j<k;j++) for(int i=0;i<k;i++) {
                    auto p=photo::at(im,k*x+i,k*y+j);
                    sum+=p[3]>.5f ? max(0.f,read(p).y()) : 0;
                }
                light[y*w+x]=std::sqrt(float(sum/(k*k)));
            }
        });
    }
    explicit Frame(const Frame &im,int): w(im.w/2),h(im.h/2),light(size_t(w)*h) {
        for(int y=0;y<h;y++) for(int x=0;x<w;x++) {
            auto p=im.light.data()+2*(y*im.w+x);
            light[y*w+x]=(p[0]+p[1]+p[im.w]+p[im.w+1])*.25f;
        }
    }
    float at(int x,int y) const {return light[y*w+x];}
};

struct Feature {
    int x,y;
    std::array<float,64> patch;
};
struct Pair { double x,y,u,v; }; // moving, reference
struct Corner { int x,y; float score; };

std::vector<Feature> features(const Frame &a) {
    std::vector<Corner> peaks;
    // One candidate per tile prevents all features coming from one object.
    for(int t=9;t<a.h-9;t+=8) for(int l=9;l<a.w-9;l+=8) {
        Corner best{0,0,1.e-6f};
        for(int y=t;y<min(t+8,a.h-9);y++) for(int x=l;x<min(l+8,a.w-9);x++) {
            float xx=0,xy=0,yy=0;
            for(int j=y-1;j<=y+1;j++) for(int i=x-1;i<=x+1;i++) {
                float u=a.at(i+1,j)-a.at(i-1,j),v=a.at(i,j+1)-a.at(i,j-1);
                xx+=u*u; xy+=u*v; yy+=v*v;
            }
            float score=(xx*yy-xy*xy)/(xx+yy+1e-10f);
            if(score>best.score) best={x,y,score};
        }
        if(best.x) peaks.push_back(best);
    }
    std::sort(peaks.begin(),peaks.end(),[](Corner a,Corner b){return a.score>b.score;});
    std::vector<uint8_t> used(a.light.size());
    std::vector<Feature> found;
    for(auto p:peaks) {
        if(used[p.y*a.w+p.x]) continue;
        Feature f{p.x,p.y,{}};
        float mean=0,norm=0;
        for(int i=0;i<64;i++) {
            int x=p.x-8+2*(i%8),y=p.y-8+2*(i/8);
            f.patch[i]=.25f*(a.at(x,y)+a.at(x+1,y)+a.at(x,y+1)+a.at(x+1,y+1));
            mean+=f.patch[i];
        }
        for(auto &v:f.patch) { v-=mean/64; norm+=v*v; }
        if(norm<1.e-5f) continue;
        norm=1/std::sqrt(norm);
        for(auto &v:f.patch) v*=norm;
        found.push_back(f);
        if(found.size()>=1000) break;
        for(int j=p.y-5;j<=p.y+5;j++) for(int i=p.x-5;i<=p.x+5;i++) used[j*a.w+i]=1;
    }
    return found;
}

std::vector<Pair> correspondences(const Frame &reference,const Frame &moving) {
    auto a=features(reference),b=features(moving);
    struct Candidate { int index; float distance; };
    std::vector<Candidate> best(b.size(),{-1,1e10f});
    rows(int(b.size()),[&](int i) {
        float first=2,second=2;
        int index=-1;
        for(size_t j=0;j<a.size();j++) {
            float dot=0;
            for(int k=0;k<64;k++) dot+=b[i].patch[k]*a[j].patch[k];
            float d=1-dot;
            if(d<first) { second=first; first=d; index=int(j); }
            else second=min(second,d);
        }
        if(first<.37f && first<.75f*second && second>1e-6f) best[i]={index,first};
    });
    std::vector<int> order(b.size());
    std::iota(order.begin(),order.end(),0);
    std::sort(order.begin(),order.end(),[&](int i,int j){return best[i].distance<best[j].distance;});
    std::vector<uint8_t> used(a.size());
    std::vector<Pair> pairs;
    for(int i:order) {
        int j=best[i].index;
        if(j<0 || used[j]) continue;
        used[j]=1;
        pairs.push_back({b[i].x-.5,b[i].y-.5,a[j].x-.5,a[j].y-.5});
    }
    return pairs;
}

// Fit translation, similarity or projective mapping. Normalize coordinates
// before accumulating the small linear system. Reject degenerate samples.
bool fit(const std::vector<Pair> &pairs,int model,double scale,H &m) {
    if(pairs.empty()) return false;
    if(model==0) {
        double dx=0,dy=0;
        for(auto p:pairs) { dx+=p.u-p.x; dy+=p.v-p.y; }
        m={1,0,dx/pairs.size(),0,1,dy/pairs.size(),0,0};
        return true;
    }
    double a[8][9]{};
    int n=model==1 ? 4 : 8;
    auto add=[&](std::array<double,8> row,double target) {
        for(int i=0;i<n;i++) {
            for(int j=0;j<n;j++) a[i][j]+=row[i]*row[j];
            a[i][n]+=row[i]*target;
        }
    };
    for(auto p:pairs) {
        double x=p.x/scale,y=p.y/scale,u=p.u/scale,v=p.v/scale;
        if(model==1) { add({x,-y,1,0},u); add({y,x,0,1},v); }
        else {
            add({x,y,1,0,0,0,-u*x,-u*y},u);
            add({0,0,0,x,y,1,-v*x,-v*y},v);
        }
    }
    for(int i=0;i<n;i++) {
        int k=i;
        for(int j=i+1;j<n;j++) if(abs(a[j][i])>abs(a[k][i])) k=j;
        if(abs(a[k][i])<1.e-11) return false;
        if(i!=k) std::swap(a[i],a[k]);
        double z=a[i][i];
        for(int j=i;j<=n;j++) a[i][j]/=z;
        for(int j=0;j<n;j++) if(j!=i) {
            double t=a[j][i];
            for(int l=i;l<=n;l++) a[j][l]-=t*a[i][l];
        }
    }
    if(model==1) m={a[0][4],-a[1][4],a[2][4]*scale,a[1][4],a[0][4],a[3][4]*scale,0,0};
    else m={a[0][8],a[1][8],a[2][8]*scale,a[3][8],a[4][8],a[5][8]*scale,a[6][8]/scale,a[7][8]/scale};
    return finite(m);
}

double error(H m,Pair p) {
    auto q=project(m,p.x,p.y);
    return (q.x-p.u)*(q.x-p.u)+(q.y-p.v)*(q.y-p.v);
}

bool robust(const std::vector<Pair> &pairs,int model,int scale,H &m,std::vector<Pair> &inliers) {
    if(pairs.size()<6) return false;
    uint32_t seed=361207;
    int count=1<<model;
    double best=0;
    for(int pass=0;pass<(model==2?1600:300);pass++) {
        auto pool=min(pairs.size(),size_t(10+pass*2));
        std::vector<Pair> sample;
        for(int i=0;i<count;i++) {
            seed=seed*1664525u+1013904223u;
            sample.push_back(pairs[(seed>>5)%pool]);
        }
        H trial;
        if(!fit(sample,model,scale,trial)) continue;
        double score=0;
        for(auto p:pairs) score+=max(0.,1-error(trial,p)/7.);
        if(score>best) { best=score; m=trial; }
        if(pass>=24 && best>.93*pairs.size()) break;
    }
    if(best<4) return false;
    for(double limit:{7.,4.,2.25}) {
        inliers.clear();
        for(auto p:pairs) if(error(m,p)<limit) inliers.push_back(p);
        if(inliers.size()<max(size_t(model==2 ? 10 : 6),pairs.size()/6) ||
           !fit(inliers,model,scale,m)) return false;
    }
    // Homography extrapolation from a single line or small moving subject
    // can explode at the opposite edge. Prefer a simpler model for these.
    if(model==2) {
        double x=scale,y=scale,u=0,v=0;
        for(auto p:inliers) { x=min(p.x,x); y=min(p.y,y); u=max(p.x,u); v=max(p.y,v); }
        if(u-x<.08*scale || v-y<.08*scale) return false;
    }
    return true;
}

struct Correlation {
    double x=0,y=0,xx=0,xy=0,yy=0;
    int n=0;
    void add(double a,double b) { x+=a; y+=b; xx+=a*a; xy+=a*b; yy+=b*b; n++; }
    double score() const {
        double a=n*xx-x*x,b=n*yy-y*y;
        return n<20 || min(a,b)<1e-9 ? -1 : (n*xy-x*y)/std::sqrt(a*b);
    }
};
double correlation(const Frame &a,const Frame &b,int dx,int dy) {
    int l=max(1,1-dx),t=max(1,1-dy);
    int r=min(b.w-1,a.w-1-dx),bottom=min(b.h-1,a.h-1-dy);
    if(r-l<min(a.w,b.w)/7 || bottom-t<min(a.h,b.h)/7) return -1;
    int step=max(1,max(r-l,bottom-t)/150);
    Correlation sum;
    for(int y=t;y<bottom;y+=step) for(int x=l;x<r;x+=step) {
        int u=x+dx,v=y+dy;
        sum.add(a.at(u+1,v)-a.at(u-1,v),b.at(x+1,y)-b.at(x-1,y));
        sum.add(a.at(u,v+1)-a.at(u,v-1),b.at(x,y+1)-b.at(x,y-1));
    }
    return sum.score();
}
double shift(const Frame &a,const Frame &b,int &dx,int &dy) {
    bool coarse=max(a.w,a.h)>64 && min({a.w,a.h,b.w,b.h})>24;
    if(coarse) {
        shift(Frame(a,2),Frame(b,2),dx,dy);
        dx*=2; dy*=2;
    }
    // Very thin strips still get bounded work.
    int w=coarse ? 3 : min(128,max(a.w,b.w)),h=coarse ? 3 : min(128,max(a.h,b.h));
    double best=-1,second=-1;
    int ix=dx,iy=dy;
    for(int v=iy-h;v<=iy+h;v++) for(int u=ix-w;u<=ix+w;u++) {
        double c=correlation(a,b,u,v);
        if(c>best) {
            if(abs(dx-u)>1 || abs(dy-v)>1) second=best;
            best=c; dx=u; dy=v;
        } else if(abs(dx-u)>1 || abs(dy-v)>1) second=max(c,second);
    }
    return second>best-.007 ? -1 : best;
}

double subpixel(double lo,double mid,double hi) {
    double d=mid*2-lo-hi;
    return d<=1e-9 ? 0 : std::clamp(.5*(hi-lo)/d,-.5,.5);
}

// Avoid unnecessary interpolation of tripod exposures and exact crops.
void snap(CPImage a,CPImage b,H &m) {
    if(abs(m.c)>1.e7 || abs(m.f)>1.e7) return;
    int dx=int(std::round(m.c)),dy=int(std::round(m.f));
    for(int x:{0,b.w-1}) for(int y:{0,b.h-1}) {
        auto p=project(m,x,y);
        if(abs(p.x-x-dx)>2 || abs(p.y-y-dy)>2) return;
    }
    Correlation sum;
    int step=max(1,max(b.w,b.h)/160);
    for(int y=max(0,-dy);y<min(b.h,a.h-dy);y+=step)
        for(int x=max(0,-dx);x<min(b.w,a.w-dx);x+=step) {
            auto u=sample(a,x+dx,y+dy),v=sample(b,x,y);
            if(max(u.peak(),v.peak())<.999f) sum.add(u.y(),v.y());
        }
    if(sum.score()>.999995) m={1,0,double(dx),0,1,double(dy),0,0};
}

// Recover fractional pixel offsets in an exposure-normalized neighborhood.
void refine(CPImage a,CPImage b,int k,int model,H &m,std::vector<Pair> &pairs) {
    std::vector<Pair> refined;
    size_t jump=max(size_t(1),pairs.size()/150);
    for(size_t j=0;j<pairs.size();j+=jump) {
        auto p=pairs[j];
        int x=int(std::round((p.x+.5)*k-.5)),y=int(std::round((p.y+.5)*k-.5));
        if(x<6 || y<6 || x+6>=b.w || y+6>=b.h) continue;
        auto t=project(m,x,y);
        if(!(t.x>=6 && t.y>=6 && t.x<a.w-6 && t.y<a.h-6)) continue;
        auto score=[&](int dx,int dy) {
            Correlation sum;
            for(int v=-4;v<=4;v++) for(int u=-4;u<=4;u++) {
                auto q=project(m,x+u,y+v);
                float pixel[4];
                if(interpolate(a,q.x+dx,q.y+dy,pixel))
                    sum.add(read(pixel).y(),sample(b,x+u,y+v).y());
            }
            return sum.score();
        };
        int r=min(9,k+1),dx=0,dy=0;
        double best=-1;
        for(int v=-r;v<=r;v++) for(int u=-r;u<=r;u++) {
            double c=score(u,v);
            if(c>best) { best=c; dx=u; dy=v; }
        }
        if(best<.82) continue;
        double sx=dx+subpixel(score(dx-1,dy),best,score(dx+1,dy));
        double sy=dy+subpixel(score(dx,dy-1),best,score(dx,dy+1));
        refined.push_back({double(x),double(y),t.x+sx,t.y+sy});
    }
    H updated{};
    std::vector<Pair> kept;
    if(refined.size()>=12 && robust(refined,model,max(a.w,a.h),updated,kept) && kept.size()*2>=refined.size()) m=updated;
}
}

int32_t cp_align(CPImage reference,CPImage moving,int32_t model,CPHomography *out,CPAlignment *report) {
    if(model<0 || model>2) return 0;
    *report={};
    int k=1;
    while(max({reference.w,reference.h,moving.w,moving.h})>1350*k) k*=2;
    Frame a(reference,k),b(moving,k);
    if(min({a.w,a.h,b.w,b.h})<10) return 0;
    auto pairs=correspondences(a,b);
    report->matches=int(pairs.size());
    H zoom{double(k),0,(k-1)*.5,0,double(k),(k-1)*.5,0,0},down{};
    inverse(zoom,down);
    for(int type=model;type>=0;type--) {
        H trial{},m{};
        std::vector<Pair> inliers;
        if(!robust(pairs,type,max(a.w,a.h),trial,inliers)) continue;
        if(!cp_compose(zoom,trial,&m) || !cp_compose(m,down,&m)) continue;
        refine(reference,moving,k,type,m,inliers);
        double box[4];
        if(!cp_bounds(moving,m,box)) continue;
        double w=(box[2]-box[0])/moving.w,h=(box[3]-box[1])/moving.h;
        if(min(w,h)<.55 || max(w,h)>3.) continue;
        snap(reference,moving,m);
        report->confidence=float(inliers.size())/pairs.size();
        report->inliers=int(inliers.size());
        double sum=0;
        for(auto p:inliers) sum+=error(trial,p);
        report->error=float(k*std::sqrt(sum/inliers.size()));
        *out=m;
        return 1;
    }
    int x=0,y=0;
    auto score=shift(a,b,x,y);
    if(score<.58) return 0;
    double u=x+subpixel(correlation(a,b,x-1,y),score,correlation(a,b,x+1,y));
    double v=y+subpixel(correlation(a,b,x,y-1),score,correlation(a,b,x,y+1));
    *out={1,0,u*k,0,1,v*k,0,0};
    snap(reference,moving,*out);
    report->confidence=float(score);
    return 2;
}
