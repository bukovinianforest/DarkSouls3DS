#pragma once
#include <cstdint>

namespace ds::ui::donation {
// Immutable QR modules for the monobank donation jar: version 3, M, mask 3, byte mode.
// Encoded offline and checked by decoding the matrix back (format bits, Reed-Solomon syndromes, text).
// Bit x of row y is module (x, y); 1 is dark.
constexpr int kModules=29,kQuiet=4,kScale=4,kPixels=(kModules+2*kQuiet)*kScale;
constexpr char kMonobankUrl[]="https://send.monobank.ua/jar/7Wd3jmduo7";
constexpr uint64_t kMonobank[kModules]={
    0x1fd94f7fULL,
    0x10561141ULL,
    0x1754625dULL,
    0x174ae95dULL,
    0x175bf85dULL,
    0x10585a41ULL,
    0x1fd5557fULL,
    0x001f1b00ULL,
    0x1a439aedULL,
    0x117f5395ULL,
    0x0cf438f8ULL,
    0x1095e092ULL,
    0x060a0be9ULL,
    0x1c49e8bdULL,
    0x1d3a53e1ULL,
    0x08843320ULL,
    0x0bb50756ULL,
    0x0e91a906ULL,
    0x05c49bfdULL,
    0x047f1094ULL,
    0x07ff3166ULL,
    0x1f117500ULL,
    0x0b59237fULL,
    0x0b109941ULL,
    0x05f7c25dULL,
    0x13a96d5dULL,
    0x1496555dULL,
    0x0ad16441ULL,
    0x0ad97d7fULL,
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
