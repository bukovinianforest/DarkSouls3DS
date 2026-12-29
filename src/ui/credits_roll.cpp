#include "credits_roll.h"
#include "engine/core/crc32.h"
#include "engine/core/finite.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace ds::ui {
namespace {
constexpr uint32_t kColours=256,kMostRows=1u<<16;
uint16_t dim(uint16_t c,unsigned light) {               // light: 0..32
    const unsigned r=(c>>11)*light/32,g=((c>>5)&63)*light/32,b=(c&31)*light/32;
    return uint16_t(r<<11|g<<5|b);
}
}
bool CreditsRoll::open(const void* data,size_t size) {
    header_=nullptr;
    static_assert(sizeof(Header)==60);
    if(!data || size<sizeof(Header))return false;
    const auto* h=static_cast<const Header*>(data);
    if(std::memcmp(h->magic,"DSCR",4) || h->version!=1 || h->width!=kWidth || !h->rows || h->rows>kMostRows ||
       h->logo_rows>kHeight || h->logo_top>kHeight-h->logo_rows)return false;
    const size_t body=kColours*2+size_t(kWidth)*(h->rows+h->logo_rows);
    if(h->body!=body || size!=sizeof(Header)+body)return false;
    for(const float v:{h->seconds,h->speed,h->start,h->logo_full,h->logo_leaves,h->logo_gone})if(!isFinite(v))return false;
    if(h->seconds<=0 || h->speed<=0 || h->logo_full<=0 || h->logo_leaves<h->logo_full || h->logo_gone<=h->logo_leaves)return false;
    const auto* bytes=static_cast<const uint8_t*>(data)+sizeof(Header);
    if(crc32(bytes,body)!=h->crc)return false;
    palette_=reinterpret_cast<const uint16_t*>(bytes);
    logo_=bytes+kColours*2;strip_=logo_+size_t(kWidth)*h->logo_rows;
    header_=h;
    return true;
}
float CreditsRoll::logoLight(float time) const {
    const Header& h=*header_;
    if(time<h.logo_full)return std::max(0.f,time/h.logo_full);
    if(time<h.logo_leaves)return 1;
    return std::max(0.f,1-(time-h.logo_leaves)/(h.logo_gone-h.logo_leaves));
}
void CreditsRoll::draw(float time,uint16_t* frame) const {
    if(!header_ || !frame)return;
    if(!isFinite(time) || time<0)time=0;
    const Header& h=*header_;
    const int first=int(std::floor(h.start+h.speed*std::min(time,h.seconds)));
    const int from=std::clamp(-first,0,int(kHeight)),to=std::clamp(int(h.rows)-first,from,int(kHeight));
    for(unsigned x=0;x<kWidth;++x) {
        uint16_t* const column=frame+size_t(x)*kHeight;
        std::fill(column,column+kHeight,uint16_t(0));
        const uint8_t* source=strip_+size_t(kWidth)*size_t(first+from)+x;
        for(int y=from;y<to;++y,source+=kWidth)if(*source)column[kHeight-1-y]=palette_[*source];
    }
    const unsigned light=unsigned(logoLight(time)*32+.5f);
    if(!light)return;
    uint16_t shade[kColours];
    for(unsigned i=0;i<kColours;++i)shade[i]=dim(palette_[i],light);
    for(unsigned y=0;y<h.logo_rows;++y)for(unsigned x=0;x<kWidth;++x)
        if(const uint8_t c=logo_[size_t(y)*kWidth+x])frame[size_t(x)*kHeight+kHeight-1-(h.logo_top+y)]=shade[c];
}
} // namespace ds::ui
