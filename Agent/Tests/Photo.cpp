#include "../Photo/Pixel.hpp"
#include "../Photo/Geometry.hpp"
#include "../Photo/DeltaE.hpp"
#include <cassert>
#include <cstdio>
using namespace photo;

struct Image {
    std::vector<float> data;
    CPImage frame;
    Image(int w, int h):data(size_t(w)*h*4,1),frame{data.data(),w,h} {}
    Image(const Image &)=delete;
    void set(int x,int y,RGB v) { write(at(frame,x,y),v); }
};

static void near(float value,float target,float tolerance=1e-5f) {
    if (!(abs(value-target)<=tolerance)) {
        std::fprintf(stderr,"expected %.8g +/- %.8g, got %.8g\n",target,tolerance,value);
        std::abort();
    }
}

static void masks() {
    Image f(5,3);
    for(int i=0;i<5;i++) f.set(i,0,grey(linear(i*.25f)));
    float m[15],n[15];
    CPRange q{};
    q.a=0; q.b=q.c=.5f; q.d=1;
    cp_select(f.frame,q,m);
    near(m[0],0); near(m[1],.5); near(m[2],1); near(m[3],.5); near(m[4],0);
    q.a=q.b=0; q.c=q.d=1;
    cp_select(f.frame,q,m);
    near(m[0],1); near(m[4],1);
    q.kind=1; q.level=3;
    cp_select(f.frame,q,m);
    near(m[2],.125f);
    q.kind=2;
    cp_select(f.frame,q,n);
    near(n[1],m[3]);
    q.kind=3;
    cp_select(f.frame,q,m);
    near(m[2],1);
    q.kind=4; q.a=q.b=q.d=.5f; q.c=4.5f;
    cp_select(f.frame,q,m);
    near(m[0],0); near(m[2],.5f); near(m[4],1);
    q.kind=5; q.a=2.5f; q.b=1.5f; q.c=2; q.d=1;
    cp_select(f.frame,q,n);
    near(n[7],1); near(n[6],.5f); near(n[2],0);
    cp_combine(m,n,15,2);
    near(m[7],0); near(m[6],.125f);
}

static void grading() {
    float xy[]={.03f,60,.25f,0,.75f,0,.97f,60};
    std::vector<float> curves(4097*6);
    cp_curve(curves.data(),xy,4,1);
    near(curves[0],curves[4096]);
    near(curves[0],60);
    for(int j:{1,3,4}) std::fill_n(curves.data()+4097*j,4097,1.f);
    Image f(2,1);
    f.set(0,0,{.8f,.1f,.1f});
    f.set(1,0,grey(.2f));
    auto before=sample(f.frame,0,0);
    cp_curves(f.frame,curves.data());
    auto after=sample(f.frame,0,0);
    near(before.y(),after.y());
    assert(after.g>after.b);
    near(sample(f.frame,1,0).r,.2f);
    float m[]={0,1,0, 1,0,0, 0,0,1, 0,0,0};
    cp_matrix(f.frame,m,0);
    near(sample(f.frame,0,0).r,after.g);
    const float lut[]={0,0,0,1,0,0,0,1,0,1,1,0, 0,0,1,1,0,1,0,1,1,1,1,1};
    const float domain[]={0,0,0,1,1,1};
    f.set(0,0,before);
    cp_cube(f.frame,lut,2,domain,1);
    near(sample(f.frame,0,0).r,before.r);
    float wheel[]={1,1,1,1,1,1,1,1,1,-2,2};
    cp_grade(f.frame,1,wheel,0);
    near(sample(f.frame,0,0).r,before.r*2);
}

static void scopes() {
    Image f(8,8), v(512,257);
    std::vector<uint32_t> bins(16384);
    float identity[]={1,0,0,0,1,0,0,0,1};
    f.set(1,0,{-.1f,2,.25f});
    f.data[3]=0;
    CPReview a=cp_review(f.frame,identity,bins.data());
    assert(a.visible==63 && a.gamut==1 && a.green==63 && a.negative==1);
    assert(a.superwhite==1 && bins[4095]==62);
    near(a.peak,2);
    cp_scope(f.frame,v.frame,0,identity);
    assert(sample(v.frame,0,0).r>0);
    Image warn(8,8);
    cp_scope(f.frame,warn.frame,4,identity);
    near(sample(warn.frame,1,0).r,1); near(warn.data[3],0);
    for(int mode:{1,2}) cp_scope(f.frame,v.frame,mode,identity);
    std::vector<uint16_t> codes(8*8*4,65535);
    codes[4]=0; codes[6]=1600;
    Image proof(8,8);
    cp_proof_review(f.frame,proof.frame,codes.data(),&a);
    assert(a.red==62 && a.green==63 && a.blue==62 && a.gamut==1);
    near(sample(proof.frame,1,0).r,1); near(proof.data[3],0);
}

static void develop() {
    Image f(3,1), t(3,1);
    f.set(0,0,{-.1f,.5f,1.5f});
    f.set(1,0,{.001f,.00101f,.00102f});
    std::copy_n(f.data.data(),12,t.data.data());
    CPDevelop q{}; q.gamma=1; q.ev=1;
    cp_develop(t.frame,q);
    cp_composite(f.frame,t.frame,nullptr,.5f,0);
    auto v=sample(f.frame,0,0);
    near(v.r,-.15f); near(v.g,.75f); near(v.b,2.25f);
    near(sample(f.frame,1,0).b,.00153f,1e-8f);
    cp_shoulder(f.frame,.7f);
    assert(sample(f.frame,0,0).b<1);
    near(sample(f.frame,0,0).r/sample(f.frame,0,0).b,-.1f/1.5f);
    assert(cp_finite(f.frame));
    f.data[3]=1.5f;
    assert(!cp_finite(f.frame));
    f.data[3]=1;
    f.data[0]=NAN;
    assert(cp_finite(f.frame)==0);
}

static void matte() {
    Image f(7,1);
    float a[]={0,0,0,.5f,1,1,1};
    for(int i=0;i<4;i++) f.set(i,0,grey(0));
    f.set(3,0,grey(.75f));
    cp_matte(f.frame,a,2,1);
    near(a[3],.75f,.001f);
    cp_extract(f.frame,a,2,1);
    near(f.data[3],0);
    near(sample(f.frame,3,0).r,1,.001f);
}

static void denoise() {
    constexpr int w=320,h=224;
    std::vector<float> clean(w*h),noisy(w*h);
    uint32_t state=401;
    auto noise=[&](){
        float n=0;
        for(int k=0;k<12;k++){state=state*1664525u+1013904223u;n+=float(state>>8)/16777216;}
        return (n-6)*.025f;
    };
    for(int j=0;j<h;j++) for(int i=0;i<w;i++) {
        int k=j*w+i;
        clean[k]=.1f+.004f*(i%32)+.2f*(j/20%2)+.2f*(i>w/2)+.15f*(i%2)+.05f*(j%2);
        noisy[k]=clean[k]+noise();
    }
    auto mse=[&]() {
        double d=0;
        for(int i=0;i<w*h;i++) { double err=noisy[i]-clean[i]; d+=err*err; }
        return d/(w*h);
    };
    double before=mse();
    CPNoise q{}; q.amount=.85f; q.texture=.8f;
    auto stats=cp_blind(noisy.data(),w,h,2,q);
    double gain=10*log10(before/mse());
    std::printf("Bayer fixture: %.2f dB gain, sigma %.5f, validation %.4f -> %.4f\n",
                gain,stats.sigma,stats.baseline,stats.loss);
    assert(gain>3 && abs(stats.sigma-.025f)<.005f && stats.loss<stats.baseline);
    Image a(4,4),b(8,8);
    a.set(1,1,{.1f,.3f,.2f});
    cp_super(a.frame,b.frame,.65f);
    float mean=0;
    for(int i=2;i<4;i++) for(int j=2;j<4;j++) mean+=sample(b.frame,i,j).g;
    near(mean/4,.3f);
}

static void optics() {
    Image f(3,1),out(3,1);
    f.set(0,0,{1,0,0}); f.set(1,0,{0,1,0}); f.set(2,0,{0,0,1});
    float points[]={0,0,1,0,0,1,0,0,1,0,2,0,0,0,1};
    float m[12]{};
    // Selected reference pairs from Sharma, Wu & Dalal (2005).
    near(deltaE00({50,2.6772,-79.7751},{50,0,-82.7485}),2.0425f,.00005f);
    near(deltaE00({50,0,0},{50,-1,2}),2.3669f,.00005f);
    near(deltaE00({50,2.5,0},{73,25,-18}),27.1492f,.00005f);
    near(deltaE00(lab(grey(1)),{100,0,0}),0,.0001f);
    float errors[6];
    assert(cp_calibrate(f.frame,points,3,0,0,m,errors));
    for(int i=0;i<3;i++) { assert(errors[2*i]>0); near(errors[2*i+1],0); }
    near(m[0],.822462f); near(m[4],.966806f); near(m[8],.91052f);
    float a[9]{};
    assert(cp_relative(m,m,a));
    near(a[0],1); near(a[8],1);
    float q[]={0,0,0,0,0,1,0,0,1,0,0,0};
    cp_lens(f.frame,out.frame,q,1,1);
    near(sample(out.frame,2,0).b,1);
    near(sample(out.frame,1,0).g,1);
}

static void retouch() {
    Image input(21,19),low(21,19),out(21,19);
    std::vector<float> map(21*19);
    for(int j=0;j<19;j++) for(int i=0;i<21;i++) {
        input.set(i,j,{i*.07f-.25f,.2f,j*.11f});
        low.set(i,j,grey(.4f));
    }
    cp_frequency(input.frame,low.frame,low.frame,1,1,0);
    cp_composite(low.frame,input.frame,nullptr,1,7);
    for(int j=0;j<19;j++) for(int i=0;i<21;i++) {
        auto v=sample(low.frame,i,j);
        near(v.r,i*.07f-.25f); near(v.g,.2f); near(v.b,j*.11f);
    }
    float path[]={1.5f,3.5f,18.5f,3.5f,1.5f,3.5f};
    cp_stroke(map.data(),21,19,path,3,2,.5f,1);
    cp_dodge(low.frame,map.data(),0,0);
    near(sample(low.frame,10,3).g,.4f); near(sample(low.frame,10,8).g,.2f);
    cp_dodge(input.frame,map.data(),0,1);
    near(sample(input.frame,10,3).g,.75f); near(sample(input.frame,10,8).g,.5f);
    for(int j=0;j<19;j++) for(int i=0;i<21;i++)
        input.set(i,j,grey(abs(i-10)<=1 && abs(j-9)<=1 ? .05f : .3f));
    cp_spots(input.frame,map.data(),2,.1f,1);
    near(map[9*21+10],1); near(map[0],0);
    for(int j=8;j<11;j++) for(int i=9;i<12;i++) map[j*21+i]=1;
    CPRepair q{}; q.radius=2; q.search=8; q.passes=3; q.heal=1;
    std::copy(input.data.begin(),input.data.end(),out.data.begin());
    assert(cp_repair(input.frame,input.frame,out.frame,map.data(),q));
    for(int j=0;j<19;j++) for(int i=0;i<21;i++) near(sample(out.frame,i,j).g,.3f);
    q.layer=1; q.sampled=1; q.clone=1; q.heal=0; q.dx=2;
    assert(cp_repair(input.frame,low.frame,out.frame,map.data(),q));
    near(out.data[3],0); near(sample(out.frame,10,9).r,.59f);
    q.dx=30;
    assert(!cp_repair(input.frame,low.frame,out.frame,map.data(),q));
}

static void matching() {
    Image a(101,10),b(101,10);
    float profile[56];
    for(int y=0;y<10;y++) for(int x=0;x<=100;x++) a.set(x,y,grey(.01f*x));
    assert(cp_style(a.frame,profile));
    near(profile[3],.5f); near(profile[7],0); near(profile[49],0); near(profile[54],100.f/101);
    float controls[]={.1f,.2f,.5f,.7f,.9f,.95f};
    cp_luma_map(a.frame,controls,3);
    near(sample(a.frame,5,0).g,.1f); near(sample(a.frame,30,0).g,.45f);
    near(sample(a.frame,50,0).g,.7f); near(sample(a.frame,100,0).g,.95f/.9f);
    for(int y=0;y<10;y++) for(int x=0;x<=100;x++) b.set(x,y,{.47f,.21f,.09f});
    assert(cp_style(b.frame,profile)); assert(profile[49]>.9f);
    float gain[]={1,1,1};
    cp_skin_balance(a.frame,b.frame,nullptr,gain,1);
    auto c=sample(a.frame,50,1);
    near(c.y(),.7f); near(c.r/c.g,.47f/.21f);
    cp_local_contrast(a.frame,b.frame,.45f);
    assert(sample(a.frame,50,1).y()>.7f);
    std::fill(a.data.begin(),a.data.end(),0); assert(!cp_style(a.frame,profile));
}

static void film() {
    Image a(43,43),b(43,43);
    float v[]={0,0,0,0,0,0,0,1,0};
    CPFilm q{}; q.contrast=1; q.grainSize=1;
    for(int y=0;y<43;y++) for(int x=0;x<43;x++) a.set(x,y,grey(x*.1f-.2f));
    cp_film(a.frame,q,v);
    near(sample(a.frame,0,0).r,-.2f); near(sample(a.frame,22,14).b,2.f);
    q.shoulder=.8f; q.toe=.45f;
    cp_film(a.frame,q,v);
    near(sample(a.frame,0,0).r,-sample(a.frame,4,0).r);
    assert(sample(a.frame,3,0).r<.1f);
    assert(sample(a.frame,42,1).r<1 && sample(a.frame,42,1).r>.9f);
    for(int x=1;x<43;x++) assert(sample(a.frame,x,1).r>sample(a.frame,x-1,1).r);
    for(int y=0;y<43;y++) for(int x=0;x<43;x++) a.set(x,y,grey(.04f));
    a.set(21,21,grey(8));
    q.halo=1; q.haloRadius=2; q.threshold=.8f;
    cp_film(a.frame,q,v);
    RGB ring=sample(a.frame,24,21);
    assert(ring.r>ring.g && ring.g>ring.b);
    near(sample(a.frame,0,0).r,sample(a.frame,0,0).g);
    for(int y=0;y<43;y++) for(int x=0;x<43;x++) {
        RGB c=grey(x<10 ? 0 : x<30 ? .18f : 2.f);
        a.set(x,y,c); b.set(x,y,c);
    }
    q.halo=0; q.grain=.5f; q.grainSize=2.3f; q.seed=995;
    cp_film(a.frame,q,v); cp_film(b.frame,q,v);
    assert(a.data==b.data);
    near(sample(a.frame,1,3).r,sample(a.frame,6,12).r);
    assert(abs(sample(a.frame,15,13).r-sample(a.frame,25,18).r)>.0001f);
    near(sample(a.frame,35,3).g,sample(a.frame,37,11).b);
}

static void stacking() {
    Image base(192,128),other(192,128),merged(192,128),wide(280,128);
    H id{1,0,0,0,1,0,0,0},m{};
    CPAlignment reg{};
    assert(!cp_align(base.frame,other.frame,1,&m,&reg));
    auto field=[](int x,int y) {
        uint32_t t=x*223u+y*7741u;
        t=(t^(t>>3))*9973u;
        return .01f+float((t^(t>>9))%5000)/14000;
    };
    for(int y=0;y<128;y++) for(int x=0;x<192;x++) {
        base.set(x,y,grey(field(x,y)));
        other.set(x,y,grey(field(x+88,y)*2));
    }
    assert(cp_align(base.frame,other.frame,2,&m,&reg));
    near(m.c,88); near(m.f,0); near(cp_overlap_gain(base.frame,other.frame,m,1),.5f);
    H rev{};
    assert(cp_inverse(m,&rev) && cp_compose(m,rev,&rev));
    near(rev.a,1); near(rev.c,0);
    double bounds[4];
    H invalid=id; invalid.g=-.06;
    assert(!cp_bounds(base.frame,invalid,bounds));
    assert(cp_bounds(other.frame,m,bounds)); near(bounds[0],88); near(bounds[2],280);
    std::vector<float> weights(280*128,0);
    std::fill(wide.data.begin(),wide.data.end(),0);
    CPStack q{}; q.first=1; q.mode=2; q.gain=1; q.feather=50;
    assert(cp_stack(base.frame,base.frame,wide.frame,weights.data(),id,q));
    q.first=0; q.gain=.5f;
    assert(cp_stack(base.frame,other.frame,wide.frame,weights.data(),m,q));
    assert(cp_normalize(wide.frame,weights.data()));
    for(int y=0;y<128;y++) for(int x=0;x<280;x++) near(sample(wide.frame,x,y).r,field(x,y));
    auto combine=[&](float gain) {
        std::fill(merged.data.begin(),merged.data.end(),0);
        std::fill(weights.begin(),weights.end(),0);
        q.first=1; q.gain=1;
        assert(cp_stack(base.frame,base.frame,merged.frame,weights.data(),id,q));
        q.first=0; q.gain=gain;
        assert(cp_stack(base.frame,other.frame,merged.frame,weights.data(),id,q));
        assert(cp_normalize(merged.frame,weights.data()));
    };
    for(int y=0;y<128;y++) for(int x=0;x<192;x++) {
        base.set(x,y,grey(min(x*.02f,1.f)));
        other.set(x,y,grey(x*.005f));
    }
    q.mode=0; q.deghost=1; q.white=1;
    other.set(25,4,grey(.2f));
    combine(4);
    near(sample(merged.frame,25,4).g,.5f);
    near(sample(merged.frame,100,18).r,2,.0001);
    near(sample(merged.frame,168,43).b,3.36f,.0001);
    q.mode=1; q.radius=4; q.sharpness=3;
    for(int y=0;y<128;y++) for(int x=0;x<192;x++) {
        float y0=(x+y)%2 ? .1f : .8f;
        base.set(x,y,grey(x<96?y0:.45f));
        other.set(x,y,grey(x<96?.45f:y0));
    }
    combine(1);
    near(sample(merged.frame,25,4).g,.1f,.001f);
    near(sample(merged.frame,134,4).g,.8f,.001f);
    cp_cylindrical(base.frame,other.frame,96);
    near(other.data[3],0);
    assert(at(other.frame,96,64)[3]>.99f);
    std::fill(other.data.begin(),other.data.end(),0);
    assert(!cp_stack(base.frame,other.frame,merged.frame,weights.data(),id,q));
}

static void qualityChecks() {
    Image a(256,16),b(256,16);
    std::vector<float> selection(4096),limit(4096);
    for(int j=0;j<16;j++) for(int i=0;i<256;i++) {
        a.set(i,j,{.41f,.2f,.095f}); b.set(i,j,{.08f,.31f,.48f});
        selection[j*256+i]=i>=64;
        limit[j*256+i]=i>=128;
    }
    auto shift=cp_skin_shift(a.frame,b.frame);
    assert(shift.mass>.9 && shift.degrees>90 && shift.shifted>.98);
    auto unchanged=cp_skin_shift(a.frame,a.frame);
    near(unchanged.degrees,0); near(unchanged.saturation,0);
    auto mask=cp_mask_quality(selection.data(),limit.data(),256,16);
    near(mask.spill/mask.sum,1.f/3);
    assert(mask.isolated==0 && mask.perimeter==14 && mask.selected==3072);
}

static void registration() {
    constexpr int w=576,h=400;
    Image reference(w,h), moving(w,h);
    // Deterministic textured scene at four spatial scales.
    auto field=[](int x,int y) {
        uint32_t n=uint32_t(x*1723+y*15731);
        n=(n^(n>>16))*0x45d9f3bu;
        n=(n^(n>>16))*0x45d9f3bu;
        return float((n^(n>>16))%1000)*.00018f;
    };
    for(int y=0;y<h;y++) for(int x=0;x<w;x++) {
        float sum=.03f;
        for(int s:{2,5,8,16}) {
            int i=x/s,j=y/s;
            auto line=[&](int k){ return mix(field(i,k),field(i+1,k),float(x%s)/s); };
            sum+=mix(line(j),line(j+1),float(y%s)/s);
        }
        reference.set(x,y,grey(sum));
    }
    const H truth[]={{1,0,17.35,0,1,-4.47,0,0},
                     {1.02,-.06,25,.06,1.02,13,0,0},
                     {1.04,-.04,210,.04,1.04,10,.065/w,0}};
    for(int type=0;type<=2;type++) {
        for(int y=0;y<h;y++) for(int x=0;x<w;x++) {
            auto p=project(truth[type],x,y);
            float rgba[4];
            float v=interpolate(reference.frame,p.x,p.y,rgba) ? rgba[0] : 0;
            moving.set(x,y,grey(v*.25f));
        }
        H estimate{};
        CPAlignment report{};
        assert(cp_align(reference.frame,moving.frame,type,&estimate,&report));
        std::vector<float> errors;
        for(int y=12;y<h;y+=26) for(int x=12;x<w;x+=26) {
            auto a=project(truth[type],x,y),b=project(estimate,x,y);
            if(a.x<w && a.y<h && a.y>=0) errors.push_back(float(std::hypot(a.x-b.x,a.y-b.y)));
        }
        std::sort(errors.begin(),errors.end());
        auto median=errors[errors.size()/2],p95=errors[errors.size()*95/100];
        std::printf("Registration %d (-2 EV): median %.3f px, P95 %.3f px\n",type,median,p95);
        assert(median<.35f && p95<.95f);
    }
}

static void denoiseBands() {
    // A vertically periodic signal must have the same result on both sides
    // of every internal band boundary, even for a partial final band.
    constexpr int w=42,h=517;
    Image a(w,h);
    for(int y=0;y<h;y++) for(int x=0;x<w;x++) {
        float t=float((37*x+19*(y%13))%17)/80;
        a.set(x,y,{.1f+t,.23f-t,.5f+t});
    }
    CPNoise q{};
    q.amount=.65f; q.sigma=.04f; q.color=.8f; q.moire=.4f; q.texture=.5f;
    cp_denoise(a.frame,q);
    for(int y=4;y<h-17;y++) for(int x=0;x<w;x++)
        for(int k=0;k<4;k++) near(at(a.frame,x,y)[k],at(a.frame,x,y+13)[k],1e-6f);
}

static void matteStrands() {
    constexpr int w=158,h=129;
    Image image(w,h);
    std::vector<float> mask(w*h),truth(w*h);
    RGB fg{.05f,.05f,.04f},bg{.9f,.76f,.6f};
    for(int y=0;y<h;y++) for(int x=0;x<w;x++) {
        int i=y*w+x;
        float u=x-.37f*y-50;
        mask[i]=u>0;
        float a=clamp(.5f+u*.5f);
        for(float d:{6.f,11.f}) a=max(a,clamp(1.3f-abs(u+d-1.2f*std::sin(y*.15f))));
        truth[i]=a;
        image.set(x,y,mix(bg,fg,a)+grey(.007f*std::sin(x+3.f*y)));
    }
    auto loss=[&]() {
        double error=0;
        for(size_t i=0;i<truth.size();i++) error+=abs(mask[i]-truth[i]);
        return error;
    };
    double before=loss();
    cp_matte(image.frame,mask.data(),16,1);
    assert(loss()<before*.25);
    // Exercise both image boundaries and the largest sampling ring.
    cp_matte(image.frame,mask.data(),128,1);
    for(auto a:mask) assert(a>=0 && a<=1);
}

int main() {
    masks();
    grading();
    scopes();
    develop();
    matte();
    denoise();
    optics();
    retouch();
    matching();
    film();
    stacking();
    qualityChecks();
    registration();
    denoiseBands();
    matteStrands();
    std::puts("Photo kernels passed");
}
