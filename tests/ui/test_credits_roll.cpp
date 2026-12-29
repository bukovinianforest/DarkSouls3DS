#include "ui/credits_roll.h"
#include "engine/core/crc32.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>
using ds::ui::CreditsRoll;
namespace {
constexpr unsigned W=CreditsRoll::kWidth,H=CreditsRoll::kHeight;
std::vector<uint32_t> file(uint32_t rows,uint32_t logo) {
    const uint32_t body=512+W*(rows+logo);
    std::vector<uint32_t> words((sizeof(CreditsRoll::Header)+body+3)/4);
    auto* h=reinterpret_cast<CreditsRoll::Header*>(words.data());
    std::memcpy(h->magic,"DSCR",4);h->version=1;h->width=W;h->rows=rows;h->logo_rows=logo;h->logo_top=100;h->body=body;
    h->seconds=10;h->speed=50;h->start=-300;h->logo_full=2;h->logo_leaves=3;h->logo_gone=4;
    auto* bytes=reinterpret_cast<uint8_t*>(h+1);
    auto* palette=reinterpret_cast<uint16_t*>(bytes);
    palette[1]=0xffff;palette[2]=0xf800;
    std::memset(bytes+512,2,W*logo);                    // a red logo
    for(uint32_t y=0;y<rows;y+=10)std::memset(bytes+512+W*(logo+y),1,W);   // a white line every ten rows
    h->crc=ds::crc32(bytes,body);
    return words;
}
size_t bytesOf(const std::vector<uint32_t>& f) { const auto* h=reinterpret_cast<const CreditsRoll::Header*>(f.data());return sizeof(*h)+h->body; }
uint16_t pixel(const std::vector<uint16_t>& s,unsigned x,unsigned y) { return s[x*H+H-1-y]; }
}
int main(int argc,char** argv) {
    auto good=file(200,40);
    CreditsRoll roll;
    assert(roll.open(good.data(),bytesOf(good)) && roll.seconds()==10);
    std::vector<uint16_t> guarded(W*H+16,0xabcd);
    const auto draw=[&](float t) {
        roll.draw(t,guarded.data());
        for(unsigned i=W*H;i<guarded.size();++i)assert(guarded[i]==0xabcd);
    };
    draw(0);
    for(unsigned i=0;i<W*H;++i)assert(!guarded[i]);     // black: the logo has not come and the text is below
    draw(1);assert(pixel(guarded,7,110)==(15u<<11));    // half its light
    draw(2.5f);assert(pixel(guarded,7,110)==0xf800 && !pixel(guarded,7,99) && !pixel(guarded,7,140));
    draw(5);                                            // the strip's first row is on line 50
    assert(pixel(guarded,0,50)==0xffff && !pixel(guarded,0,49) && !pixel(guarded,0,51) && pixel(guarded,W-1,60)==0xffff);
    draw(10);                                           // its last hundred rows are left... at the top
    assert(!pixel(guarded,3,0) || pixel(guarded,3,0)==0xffff);
    for(unsigned y=0;y<H;++y)assert(pixel(guarded,3,y)==0);  // 500 - 300: all 200 rows have passed
    draw(-5);draw(1e9f);draw(__builtin_nanf(""));
    // Damage is refused, never drawn.
    CreditsRoll bad;
    for(const size_t at:{size_t(0),size_t(4),size_t(8),size_t(12),size_t(20),size_t(200),size_t(800)}) {
        auto broken=good;reinterpret_cast<uint8_t*>(broken.data())[at]^=0x40;
        assert(!bad.open(broken.data(),bytesOf(good)) && !bad.ready());
    }
    assert(!bad.open(good.data(),bytesOf(good)-1) && !bad.open(nullptr,100));
    bad.draw(1,guarded.data());
    if(argc>1) {                                        // the converted film
        std::ifstream in(argv[1],std::ios::binary);
        const std::vector<char> raw{std::istreambuf_iterator<char>(in),{}};
        std::vector<uint32_t> words((raw.size()+3)/4);std::memcpy(words.data(),raw.data(),raw.size());
        assert(roll.open(words.data(),raw.size()) && roll.seconds()>260 && roll.seconds()<266);
        const auto ink=[&](float t){draw(t);unsigned n=0;for(unsigned i=0;i<W*H;++i)n+=guarded[i]!=0;return n;};
        assert(ink(5)>2000 && ink(60)>500 && ink(200)>500 && ink(roll.seconds())==0);
        if(argc>2) {
            std::ofstream out(argv[2],std::ios::binary);
            for(const float t:{5.f,20.f,60.f,150.f,245.f}) {
                draw(t);
                for(unsigned y=0;y<H;++y)for(unsigned x=0;x<W;++x) {
                    const uint16_t c=pixel(guarded,x,y);
                    const char rgb[3]={char((c>>11)*255/31),char(((c>>5)&63)*255/63),char((c&31)*255/31)};
                    out.write(rgb,3);
                }
            }
        }
    }
    std::puts("credits roll tests passed");
}
