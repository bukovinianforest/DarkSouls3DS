#pragma once
#include <3ds.h>
#include <cstdio>
#include <cstring>

namespace ds::preview {
constexpr size_t kTopCaptureBytes=400*240*3;
// Copy only during a hold frame. Preallocated storage; no file I/O or allocations here.
inline bool captureTop(uint8_t* dst) {
    u16 width=0,height=0;const auto* src=gfxGetFramebuffer(GFX_TOP,GFX_LEFT,&width,&height);
    if(!dst || !src || width!=240 || height!=400 || gfxGetScreenFormat(GFX_TOP)!=GSP_BGR8_OES)return false;
    std::memcpy(dst,src,kTopCaptureBytes);return true;
}
// Called after the preview loop, never inside measured rendering.
inline bool writeTopCapture(const char* path,const uint8_t* src) {
    FILE* f=std::fopen(path,"wb");if(!f)return false;
    bool ok=std::fprintf(f,"P6\n400 240\n255\n")>0;uint8_t row[400*3];
    for(unsigned y=0;ok && y<240;++y) {
        for(unsigned x=0;x<400;++x) {
            const size_t at=(size_t(x)*240+239-y)*3;
            row[x*3]=src[at+2];row[x*3+1]=src[at+1];row[x*3+2]=src[at];
        }
        ok=std::fwrite(row,3,400,f)==400;
    }
    if(std::fclose(f))ok=false;
    if(!ok)std::remove(path);
    return ok;
}
} // namespace ds::preview
