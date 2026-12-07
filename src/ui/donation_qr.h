#pragma once
#include <cstdint>

namespace ds::ui::donation {
// Immutable QR modules. Generated with qrcode 8.2; source URLs below.
// Ko-fi reproduces the supplied official symbol (version 4, Q, mask 0) without the
// central logo so every module remains readable on the 400x240 display.
constexpr int kModules=33,kQuiet=4,kScale=4,kPixels=(kModules+2*kQuiet)*kScale;
constexpr char kKofiUrl[]="https://ko-fi.com/U5H32APJFR/?ref=qr&v=2";
constexpr uint64_t kKofi[kModules]={
    0x1fdda5d7fULL,
    0x105cdb941ULL,
    0x17556a15dULL,
    0x17456a35dULL,
    0x175b4ab5dULL,
    0x104d81441ULL,
    0x1fd55557fULL,
    0x0002e2500ULL,
    0x1f53770d6ULL,
    0x08f3eec99ULL,
    0x1cd251d42ULL,
    0x0973f390bULL,
    0x12e7477cbULL,
    0x1677cc4beULL,
    0x18a7d8ecaULL,
    0x094f17b26ULL,
    0x0472d9cfeULL,
    0x00f021a06ULL,
    0x1c604b47eULL,
    0x019fb6887ULL,
    0x12ee7d15bULL,
    0x18f4b1526ULL,
    0x188234bf5ULL,
    0x095ea7022ULL,
    0x07fa20569ULL,
    0x0b1b86b00ULL,
    0x1d5e4c77fULL,
    0x191b5ce41ULL,
    0x13f5a3f5dULL,
    0x1b11be65dULL,
    0x11099275dULL,
    0x0b1712b41ULL,
    0x1917b947fULL,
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
