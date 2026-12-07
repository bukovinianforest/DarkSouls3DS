#pragma once
#include <cstdint>

namespace ds {
// Screen-space Bayer thresholds, not texture-space colour noise. The signed-add TEV
// interprets these as (sample / 255 - 0.5), followed by the RGB555 render-target write.
inline uint8_t screenDitherThreshold(unsigned x,unsigned y) {
    constexpr uint8_t bayer[16]={0,8,2,10,12,4,14,6,3,11,1,9,15,7,13,5};
    return uint8_t(124+bayer[(y&3)*4+(x&3)]/2);
}
// 3DS textures use 8x8 Morton tiles. This pattern occupies exactly one tile.
inline unsigned screenDitherTexelOffset(unsigned x,unsigned y) {
    unsigned offset=0;
    for(unsigned bit=0;bit<3;++bit)offset|=((x>>bit)&1)<<(2*bit) | ((y>>bit)&1)<<(2*bit+1);
    return offset;
}
// Host reference for ordered quantization (the TEV's intermediate rounding is GPU-specific).
inline uint8_t screenDitherReference(uint8_t color,unsigned x,unsigned y) {
    float biased=float(color)+float(screenDitherThreshold(x,y))-127.5f;
    if(biased<0)biased=0;
    if(biased>255)biased=255;
    return uint8_t(unsigned(biased)/8*255/31);
}
struct DitherFrameState {
    bool pending=false;
    void begin(){pending=true;}
    bool finish(){if(!pending)return false;pending=false;return true;}
};
} // namespace ds
