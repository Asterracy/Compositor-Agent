// Single-part, uncompressed scanline OpenEXR. Store premultiplied float RGBA with
// explicit Display P3 primaries. Only the header and one scanline are buffered.
#include "Pixel.hpp"
#include <cstdio>
#include <cstring>

namespace {
using Bytes=std::vector<uint8_t>;
template<class T> void append(Bytes &v,T value) {
    const auto *p=reinterpret_cast<const uint8_t *>(&value);
    v.insert(v.end(),p,p+sizeof(value));
}
void word(Bytes &v,const char *s) {
    v.insert(v.end(),s,s+std::strlen(s)+1);
}
void attribute(Bytes &header,const char *key,const char *type,const Bytes &v) {
    word(header,key); word(header,type); append(header,uint32_t(v.size()));
    header.insert(header.end(),v.begin(),v.end());
}
Bytes header(CPImage image) {
    static_assert(sizeof(float)==4,"requires IEEE binary32");
    Bytes h,channels,bounds,white,origin,gamut;
    append(h,20000630u); append(h,2u);
    for(auto name:{"A","B","G","R"}) {
        word(channels,name); append(channels,2u); append(channels,0u);
        append(channels,1u); append(channels,1u);
    }
    channels.push_back(0);
    attribute(h,"channels","chlist",channels);
    attribute(h,"compression","compression",{0});
    for(int v:{0,0,image.w-1,image.h-1}) append(bounds,v);
    attribute(h,"dataWindow","box2i",bounds);
    attribute(h,"displayWindow","box2i",bounds);
    attribute(h,"lineOrder","lineOrder",{0});
    append(white,1.f); append(origin,0.f); append(origin,0.f);
    attribute(h,"pixelAspectRatio","float",white);
    attribute(h,"screenWindowCenter","v2f",origin);
    attribute(h,"screenWindowWidth","float",white);
    for(float v:{.68f,.32f,.265f,.69f,.15f,.06f,.3127f,.329f}) append(gamut,v);
    attribute(h,"chromaticities","chromaticities",gamut);
    h.push_back(0);
    uint32_t row=image.w*16;
    uint64_t pos=h.size()+8ull*image.h;
    for(int y=0;y<image.h;y++,pos+=row+8) append(h,pos);
    return h;
}
}

int32_t cp_exr(CPImage image,const char *path) {
    auto h=header(image);
    uint32_t row=image.w*16;
    std::vector<float> data(image.w*4);
    std::FILE *file=std::fopen(path,"wbx");
    if(!file) return 0;
    bool ok=std::fwrite(h.data(),1,h.size(),file)==h.size();
    for(int y=0;y<image.h && ok;y++) {
        for(int i=0;i<image.w;i++) {
            auto p=photo::at(image,i,y);
            for(int j=0;j<4;j++) data[j*image.w+i]=p[3-j];
        }
        ok=std::fwrite(&y,4,1,file)==1 && std::fwrite(&row,4,1,file)==1 &&
           std::fwrite(data.data(),1,row,file)==row;
    }
    return std::fclose(file)==0 && ok;
}

// Guarantee a bit-exact round trip for our scanline layout. Leave all other
// layouts and color spaces to ImageIO. Compare bytes, never follow file offsets.
int32_t cp_open_exr(CPImage image,const char *path) {
    auto expected=header(image);
    Bytes actual(expected.size());
    std::vector<float> data(image.w*4);
    auto file=std::fopen(path,"rb");
    if(!file) return -1;
    int result=0;
    if(std::fread(actual.data(),1,actual.size(),file)==actual.size() && actual==expected) {
        result=1;
        for(int y=0;y<image.h;y++) {
            int32_t index=0;
            uint32_t count=0;
            if(std::fread(&index,4,1,file)!=1 || std::fread(&count,4,1,file)!=1 ||
               index!=y || count!=image.w*16u || std::fread(data.data(),1,count,file)!=count) {
                result=-1;
                break;
            }
            for(int i=0;i<image.w;i++) {
                auto p=photo::at(image,i,y);
                for(int j=0;j<4;j++) p[3-j]=data[j*image.w+i];
            }
        }
    }
    std::fclose(file);
    return result;
}
