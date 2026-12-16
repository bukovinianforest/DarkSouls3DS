#pragma once
#include <cstdint>

namespace ds::ui::donation {
// Immutable QR modules: the symbol donatr.ee serves for the donation page ("Share QR"),
// version 2, M, mask 6, read module by module from its 150x150 image (no re-encoding).
// Bit x of row y is module (x, y); 1 is dark.
constexpr int kModules=25,kQuiet=4,kScale=5,kPixels=(kModules+2*kQuiet)*kScale;
constexpr char kDonatelloUrl[]="https://donatr.ee/nikto";
constexpr uint64_t kDonatello[kModules]={
    0x1fd577fULL,
    0x1051941ULL,
    0x174e35dULL,
    0x1752a5dULL,
    0x1756b5dULL,
    0x1047841ULL,
    0x1fd557fULL,
    0x0016600ULL,
    0x1d3cff9ULL,
    0x0f8eb0eULL,
    0x130db5aULL,
    0x1e8c99cULL,
    0x10d18e4ULL,
    0x090c0abULL,
    0x1f39bffULL,
    0x16989a5ULL,
    0x0dfa571ULL,
    0x0d1dd00ULL,
    0x1152b7fULL,
    0x091f341ULL,
    0x19fd15dULL,
    0x187655dULL,
    0x1f2325dULL,
    0x1dec641ULL,
    0x125757fULL,
};
// Sharp integer modules + four white quiet modules; libctru RGB565 column order.
inline void drawQr(uint16_t* framebuffer,int left,int top,const uint64_t* rows) {
    if(!framebuffer || !rows || left<0 || top<0 || left+kPixels>400 || top+kPixels>240)return;
    for(int y=0;y<kPixels;++y)for(int x=0;x<kPixels;++x) {
        const int mx=x/kScale-kQuiet,my=y/kScale-kQuiet;
        const bool dark=mx>=0 && my>=0 && mx<kModules && my<kModules && ((rows[my]>>mx)&1);
        framebuffer[(left+x)*240+239-(top+y)]=dark?0:0xffff;
    }
}
} // namespace ds::ui::donation
