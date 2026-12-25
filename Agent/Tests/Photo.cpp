#include "../Photo/Pixel.hpp"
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

int main() {
    masks();
    std::puts("Photo kernels passed");
}
