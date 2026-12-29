#pragma once
#include <cstddef>
#include <cstdint>

namespace ds::ui {
// The closing credits as dsconv.credits writes them (ui/credits/credits.cst): the logo and one tall strip of text in one
// palette of RGB565, drawn by the CPU into the top screen's own framebuffer. Colour 0 is the black behind it all.
// Platform independent.
class CreditsRoll {
public:
    static constexpr unsigned kWidth=400,kHeight=240;
    struct Header {
        char magic[4];
        uint16_t version,width;
        uint32_t rows,logo_rows,logo_top,body,reserved0;
        float seconds,speed,start;                      // the whole film; rows a second; the strip's row on the first line at 0
        float logo_full,logo_leaves,logo_gone;          // seconds: it has come up, begins to go, is gone
        uint32_t crc,reserved1;
    };
    // `data` (the whole file, 4-byte aligned) stays the caller's and has to outlive this.
    bool open(const void* data,size_t size);
    bool ready() const { return header_!=nullptr; }
    float seconds() const { return header_?header_->seconds:0; }
    // `frame`: kWidth columns of kHeight pixels, the bottom line first (the console's screen lies on its side).
    void draw(float time,uint16_t* frame) const;
private:
    float logoLight(float time) const;
    const Header* header_=nullptr;
    const uint16_t* palette_=nullptr;
    const uint8_t *logo_=nullptr,*strip_=nullptr;
};
} // namespace ds::ui
