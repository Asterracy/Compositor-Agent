#include "Photo.h"
#include <cstring>
#include <vector>
#include <zlib.h>

namespace {
constexpr size_t limit=16*1024*1024;
using Bytes=const uint8_t *;
uint16_t read16(Bytes b,bool le=false) {
    return le ? b[0]|b[1]<<8 : b[0]<<8|b[1];
}
uint32_t read32(Bytes b,bool le=false) {
    uint32_t a=read16(b,le),c=read16(b+2,le);
    return le ? a|(c<<16) : (a<<16)|c;
}
const CPICC broken{-1,0,0};
}

// ImageIO can supply a default color space for an untagged image. Read the
// actual profile carrier independently, including split JPEG APP2 segments.
CPICC cp_icc(Bytes file,size_t length,Bytes expected,size_t expectedLength) {
    auto check=[&](Bytes bytes,size_t size)->CPICC {
        if(size<132 || size>limit || read32(bytes)!=size || std::memcmp(bytes+36,"acsp",4)) return broken;
        bool same=expected && size==expectedLength && !std::memcmp(bytes+128,expected+128,size-128)
            && !std::memcmp(bytes+16,expected+16,8);
        return {1,int(same),uint32_t(size)};
    };
    if(length<8) return {};
    if(!std::memcmp(file,"\x89PNG\r\n\x1a\n",8)) {
        bool srgb=false;
        for(size_t i=8;i+12<=length;) {
            size_t n=read32(file+i);
            if(n>length-i-12) return broken;
            auto name=file+i+4,p=name+4;
            if(!std::memcmp(name,"IDAT",4)) break;
            if(!std::memcmp(name,"sRGB",4) && n==1 && *p<=3) srgb=true;
            if(!std::memcmp(name,"iCCP",4)) {
                size_t k=0;
                while(k<n && k<80 && p[k]) k++;
                if(k==0 || k==80 || k+2>=n || p[k+1]!=0) return broken;
                std::vector<uint8_t> profile(4096);
                while(profile.size()<=limit) {
                    uLongf used=profile.size();
                    int ok=uncompress(profile.data(),&used,p+k+2,n-k-2);
                    if(ok==Z_OK) return check(profile.data(),used);
                    if(ok!=Z_BUF_ERROR || profile.size()==limit) break;
                    profile.resize(profile.size()*2);
                }
                return broken;
            }
            i+=n+12;
        }
        if(srgb) return {2,0,0};
    } else if(file[0]==0xff && file[1]==0xd8) {
        std::vector<uint8_t> profile;
        int segments=0,next=1;
        for(size_t i=2;i+4<=length;) {
            if(file[i]!=0xff) break;
            while(i<length && file[i]==0xff) i++;
            if(length-i<3 || file[i]==0xda || file[i]==0xd9) break;
            auto marker=file[i++];
            size_t n=read16(file+i);
            if(n<2 || n>length-i) return broken;
            if(marker==0xe2 && n>=16 && !std::memcmp(file+i+2,"ICC_PROFILE\0",12)) {
                int count=file[i+15];
                if(file[i+14]!=next++ || !count || (segments && count!=segments) || profile.size()+n-16>limit) return broken;
                segments=count;
                profile.insert(profile.end(),file+i+16,file+i+n);
                if(next==count+1) return check(profile.data(),profile.size());
            }
            i+=n;
        }
        if(segments) return broken;
    } else if(!std::memcmp(file,"II",2) || !std::memcmp(file,"MM",2)) {
        bool le=file[0]=='I';
        if(read16(file+2,le)!=42) return {};
        size_t ifd=read32(file+4,le);
        if(ifd>length-2) return broken;
        size_t tags=read16(file+ifd,le);
        if(tags>(length-ifd-2)/12) return broken;
        for(size_t i=0;i<tags;i++) {
            auto p=file+ifd+2+12*i;
            if(read16(p,le)!=34675) continue;
            size_t n=read32(p+4,le),offset=read32(p+8,le);
            if(offset>length || n>length-offset) return broken;
            return check(file+offset,n);
        }
    }
    return {};
}
