#include "ui_icons.h"

#include <cstring>

namespace ds::ui {
namespace {

// clang-format off
const char* const kKey[16] = {
    "................", "................", "...####.........", "..#ooo+#........",
    ".#o....+#.......", ".#o....+#.......", ".#+....+#.......", "..#++++#########",
    "...####++++++++#", "........#+#.#+#.", "........#+#.#+#.", ".........#...#..",
    "................", "................", "................", "................"};
const char* const kFlask[16] = {
    "................", "......####......", "......#oo#......", ".......##.......",
    ".......##.......", "......#..#......", ".....#....#.....", "....#......#....",
    "...#++++++++#...", "...#+######+#...", "...#++####++#...", "...#+++##+++#...",
    "....#++++++#....", ".....######.....", "................", "................"};
const char* const kSword[16] = {
    "..............#.", ".............##.", "............#+#.", "...........#+#..",
    "..........#+#...", ".........#+#....", "........#+#.....", ".......#+#......",
    "..##..#+#.......", "...##+#.........", "....##..........", "...#o##.........",
    "..#o#.##........", ".#o#............", ".##.............", "................"};
const char* const kShield[16] = {
    "................", "..############..", "..#++++##++++#..", "..#+oooooooo+#..",
    "..#+oo####oo+#..", "..#+oo#++#oo+#..", "..#+oo####oo+#..", "..#+oooooooo+#..",
    "..#++oooooo++#..", "...#++oooo++#...", "...#++oooo++#...", "....#++oo++#....",
    ".....#++++#.....", "......####......", "................", "................"};
const char* const kHelm[16] = {
    "................", "................", ".....######.....", "....#++++++#....",
    "...#++++++++#...", "...#+######+#...", "...#+#oooo#+#...", "...#+######+#...",
    "...#++++++++#...", "...#+##++##+#...", "...#+#.##.#+#...", "...##..##..##...",
    "................", "................", "................", "................"};
const char* const kArmor[16] = {
    "................", "...###....###...", "..#+++####+++#..", "..#++++++++++#..",
    "..#+o++++++o+#..", "...#+o++++o+#...", "...#++o++o++#...", "...#+++##+++#...",
    "...#+++##+++#...", "...#++++++++#...", "...#+oooooo+#...", "...#++++++++#...",
    "....########....", "................", "................", "................"};
const char* const kGauntlet[16] = {
    "................", "......#.#.#.....", ".....#+#+#+#....", ".....#+#+#+#.#..",
    ".....#+#+#+##+#.", ".....#++++++++#.", ".....#+++++++#..", ".....#+++++++#..",
    "......#+++++#...", "......#ooooo#...", "......#+++++#...", "......#ooooo#...",
    "......#######...", "................", "................", "................"};
const char* const kBoots[16] = {
    "................", ".....####.......", ".....#++#.......", ".....#++#.......",
    ".....#++#.......", ".....#oo#.......", ".....#++#.......", ".....#++#.......",
    ".....#++####....", ".....#+++++##...", ".....#++++++#...", ".....#oooooo#...",
    ".....########...", "................", "................", "................"};
const char* const kRing[16] = {
    "................", "................", "......####......", ".....#++++#.....",
    "......####......", ".....##..##.....", "....#+#..#+#....", "...#+#....#+#...",
    "...#+#....#+#...", "...#+#....#+#...", "....#+#..#+#....", ".....#++++#.....",
    "......####......", "................", "................", "................"};
const char* const kBomb[16] = {
    "................", "..........#.....", ".........#.#....", "........#.......",
    ".......##.......", "......####......", "....##++++##....", "...#++++++++#...",
    "...#+++o+++o#...", "..#++oo++oo++#..", "..#+o+++++o++#..", "..#++++oo++++#..",
    "...#++++++++#...", "....##++++##....", "......####......", "................"};
const char* const kSoul[16] = {
    "................", ".......#........", "......#+#.......", "......#+#.......",
    ".....#+#+#......", ".....#+#+#......", "....#++#++#.....", "....#+#o#+#.....",
    "...#+#ooo#+#....", "...#+#ooo#+#....", "...#+##o##+#....", "....#+###+#.....",
    ".....#+++#......", "......###.......", "................", "................"};
// clang-format on

const char* const* const kBuiltin[kIconBuiltinCount] = {
    nullptr, kKey, kFlask, kSword, kShield, kHelm, kArmor, kGauntlet, kBoots, kRing, kBomb, kSoul,
};

uint8_t la4(uint8_t l, uint8_t a) { return uint8_t((l << 4) | a); }

uint8_t iconTexel(char c) {
    switch (c) {
        case '#': return la4(15, 15);
        case '+': return la4(9, 15);
        case 'o': return la4(5, 15);
        default: return 0;
    }
}

}  // namespace

const char* const* builtinIconRows(uint16_t icon) { return icon < kIconBuiltinCount ? kBuiltin[icon] : nullptr; }

char categorySymbol(ItemCategory c) {
    switch (c) {
        case ItemCategory::Consumable: return '+';
        case ItemCategory::Key: return 'K';
        case ItemCategory::Material: return 'M';
        case ItemCategory::Weapon: return 'W';
        case ItemCategory::Shield: return 'S';
        case ItemCategory::Armor: return 'A';
        case ItemCategory::Ring: return 'R';
        default: return '?';
    }
}

bool UiAtlasImage::build(const uint8_t* font8x8, uint32_t glyph_count) {
    std::memset(texels_, 0, sizeof(texels_));
    glyph_count_ = 0;
    icons_present_ = 0;
    if (glyph_count > 256 || (glyph_count && !font8x8)) return false;
    for (uint32_t c = 0; font8x8 && c < glyph_count; ++c) {
        int gx, gy;
        glyphRect(uint8_t(c), &gx, &gy);
        for (int row = 0; row < 8; ++row) {
            const uint8_t bits = font8x8[c * 8 + row];
            for (int col = 0; col < 8; ++col)
                if (bits & (0x80 >> col)) texels_[(gy + row) * UiAtlasLayout::kWidth + gx + col] = la4(15, 15);
        }
    }
    glyph_count_ = glyph_count;
    for (uint16_t icon = 1; icon < kIconBuiltinCount && icon <= UiAtlasLayout::kMaxIcons; ++icon) {
        const char* const* rows = kBuiltin[icon];
        if (!rows) continue;
        int ix, iy;
        icons_present_ |= uint64_t(1) << (icon - 1);
        iconRect(icon, &ix, &iy);
        for (int y = 0; y < kIconSize; ++y)
            for (int x = 0; x < kIconSize; ++x)
                texels_[(iy + y) * UiAtlasLayout::kWidth + ix + x] = iconTexel(rows[y][x]);
    }
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x)
            texels_[(UiAtlasLayout::kWhiteY + y) * UiAtlasLayout::kWidth + UiAtlasLayout::kWhiteX + x] = la4(15, 15);
    return true;
}

bool UiAtlasImage::iconPresent(uint16_t icon) const {
    return icon >= 1 && icon <= UiAtlasLayout::kMaxIcons && (icons_present_ >> (icon - 1)) & 1;
}

void UiAtlasImage::iconRect(uint16_t icon, int* x, int* y) const {
    const int slot = icon >= 1 ? icon - 1 : 0;
    *x = (slot % UiAtlasLayout::kIconColumns) * kIconSize;
    *y = UiAtlasLayout::kIconTop + (slot / UiAtlasLayout::kIconColumns) * kIconSize;
}

size_t tiledOffset8(int x, int y, int width, int height) {
    // Morton order inside a tile: x bits on the even positions, y bits on the odd ones.
    static const uint8_t kX[8] = {0x00, 0x01, 0x04, 0x05, 0x10, 0x11, 0x14, 0x15};
    static const uint8_t kY[8] = {0x00, 0x02, 0x08, 0x0A, 0x20, 0x22, 0x28, 0x2A};
    (void)height;  // image row 0 is memory row 0 (seen in Azahar: the opposite order samples upside down)
    return size_t(y & ~7) * size_t(width) + size_t(x & ~7) * 8 + kX[x & 7] + kY[y & 7];
}

void tileTexture8(const uint8_t* linear, int width, int height, uint8_t* tiled) {
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) tiled[tiledOffset8(x, y, width, height)] = linear[y * width + x];
}

}  // namespace ds::ui
