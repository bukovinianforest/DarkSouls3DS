// Built-in 16x16 item icons (simple shapes drawn in code; no game assets) and the CPU-side texture
// atlas the 3DS renderer uploads once: the 8x8 console font in the top half, icons below.
#pragma once

#include <cstddef>
#include <cstdint>

#include "ui_types.h"

namespace ds::ui {

enum UiIcon : uint16_t {
    kIconNone = 0,
    kIconKey, kIconFlask, kIconSword, kIconShield, kIconHelm, kIconArmor, kIconGauntlet, kIconBoots,
    kIconRing, kIconBomb, kIconSoul,
    kIconBuiltinCount,
};

constexpr int kIconSize = 16;

// '.' transparent, '#' bright, '+' mid, 'o' dark: 16 rows of 16 characters. nullptr: not built in.
const char* const* builtinIconRows(uint16_t icon);

// Fallback symbol for an item without an icon (drawn as a framed character).
char categorySymbol(ItemCategory c);

// The atlas: 128 x 256 texels, one byte each in GPU_LA4 layout (high nibble luminance, low nibble
// alpha). Rows 0-127: glyph c at (c % 16 * 8, c / 16 * 8). Rows 128-239: icon slots, 8 per row.
// Rows 240-247, columns 0-7: an opaque white block for rectangles.
struct UiAtlasLayout {
    static constexpr int kWidth = 128, kHeight = 256;
    static constexpr int kGlyphCell = 8;
    static constexpr int kIconTop = 128, kIconColumns = 8, kIconRows = 7;
    static constexpr int kWhiteX = 0, kWhiteY = 240;
    static constexpr int kMaxIcons = kIconColumns * kIconRows;  // slot = icon id - 1
};

class UiAtlasImage {
public:
    // font8x8: 8 bytes per glyph, most significant bit = leftmost pixel (libctru's console font);
    // glyph_count <= 256. nullptr / 0: no font (glyphPresent() is false; the renderer then draws
    // placeholder boxes). Icons are the built-in ones. Returns false on bad input.
    bool build(const uint8_t* font8x8, uint32_t glyph_count);
    bool glyphPresent(uint8_t c) const { return c < glyph_count_; }
    bool iconPresent(uint16_t icon) const;
    void iconRect(uint16_t icon, int* x, int* y) const;  // texel position (top-left)
    static void glyphRect(uint8_t c, int* x, int* y) { *x = (c % 16) * 8; *y = (c / 16) * 8; }

    const uint8_t* linear() const { return texels_; }  // row 0 = top of the image
    uint8_t texel(int x, int y) const { return texels_[y * UiAtlasLayout::kWidth + x]; }

private:
    uint8_t texels_[UiAtlasLayout::kWidth * UiAtlasLayout::kHeight] = {};
    uint32_t glyph_count_ = 0;
    uint64_t icons_present_ = 0;  // bit per slot
};

// PICA200 texture layout: 8x8 tiles in Morton order; the first tile row holds the image's top rows,
// which the GPU samples at v = 1 (tex3ds' convention: a subtexture's top is 1 - y / height, as in
// ui_renderer_3ds.cpp). One byte per texel. width and height multiples of 8.
void tileTexture8(const uint8_t* linear, int width, int height, uint8_t* tiled);
size_t tiledOffset8(int x, int y, int width, int height);  // byte offset of image texel (x, y)

}  // namespace ds::ui
