// A screen's UI as a list of 2D commands (rectangles, outlines, monospace text, icons; with a skin also
// sprites and text in the game's font) plus the touch regions that go with it. Views fill it only when
// something changed; the 3DS renderer replays it.
// Fixed capacity, storage supplied by the owner (DualScreenUI): no allocation while building.
#pragma once

#include <cstddef>
#include <cstdint>

namespace ds::ui {

constexpr uint32_t rgba(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    return uint32_t(r) | (uint32_t(g) << 8) | (uint32_t(b) << 16) | (uint32_t(a) << 24);  // C2D_Color32 order
}

class UiSkin;
enum class SkinFont : uint8_t;

// Sprite and SkinText refer to the UiSkin the renderer was given (UiRenderer3ds::setSkin): a list
// built with one skin must be replayed with the same one.
enum class DrawOp : uint8_t { Rect, Frame, Text, Icon, Sprite, SkinText, ItemPicture };

struct DrawCmd {
    DrawOp op = DrawOp::Rect;
    uint8_t scale = 1;     // Text: glyph scale (1 = 8x8 cells); SkinText: SkinFont
    uint16_t icon = 0;     // Icon: UiIcon id (0 or not in the atlas: fallback symbol); Sprite: skin sprite index;
                           // ItemPicture: gameplay::item_catalog picture
    char symbol = '?';     // Icon: fallback character
    int16_t x = 0, y = 0, w = 0, h = 0;
    uint32_t color = 0;
    uint32_t text = 0;     // Text: offset into the text arena
    uint16_t len = 0;      // Text: characters
};

// What a touch at a point means, in the screen that produced the list.
enum class HitKind : uint8_t {
    None, Tab, Category, ListRow, ScrollUp, ScrollDown, Command, EquipRow, QuickSlot, OpenMenu, CloseMenu,
    PopupBackground, DialogueAction, QuitGame, QuitChoice,
    SwapHand,  // dashboard hand button: index 0 right hand, 1 left hand, 2 the spell row, 3 the grip
    SystemRow, OptionPrev, OptionNext,  // index: SystemRow
    ServiceRow, ServiceBack,            // index: visible row
};

struct HitRegion {
    int16_t x, y, w, h;
    HitKind kind;
    uint16_t index;
};

class UiDrawList {
public:
    struct Storage {
        DrawCmd* cmds;
        uint32_t cmd_capacity;
        char* text;
        uint32_t text_capacity;
        HitRegion* hits;
        uint32_t hit_capacity;
    };
    static constexpr int kGlyph = 8;  // monospace cell, pixels at scale 1

    void attach(const Storage& s) { s_ = s; clear(); }
    void clear();

    void rect(int x, int y, int w, int h, uint32_t color);
    void frame(int x, int y, int w, int h, uint32_t color);  // 1-pixel outline
    // Draws at most max_width pixels of text (monospace); longer text ends in "..". Returns the
    // width drawn. A null or empty string draws nothing.
    int text(int x, int y, const char* s, uint32_t color, int max_width = 1 << 14, int scale = 1);
    int textRight(int right, int y, const char* s, uint32_t color, int scale = 1);  // right-aligned
    // The first n characters of s (fewer if it ends), followed by ".." when `ellipsis`.
    int textSpan(int x, int y, const char* s, int n, uint32_t color, bool ellipsis, int scale = 1);
    void icon(int x, int y, uint16_t icon, char symbol, uint32_t color);
    // A skin sprite (UiSkin::spriteIndex / iconSprite) stretched to w x h, multiplied by `tint`.
    // A negative index draws nothing.
    void sprite(int x, int y, int w, int h, int index, uint32_t tint);
    // A picture of the item catalogue (itemPictureIndex) stretched to w x h; the renderer reads it when first drawn.
    void itemPicture(int x, int y, int w, int h, int index, uint32_t tint);
    // Text in the skin's font, at most max_width pixels; longer text ends in "..". Returns the width
    // drawn. skinTextRight aligns the end at `right`, skinTextCentered centres it in [x, x + w).
    int skinText(const UiSkin& skin, SkinFont font, int x, int y, const char* s, uint32_t color,
                 int max_width = 1 << 14);
    int skinTextRight(const UiSkin& skin, SkinFont font, int right, int y, const char* s, uint32_t color,
                      int max_width = 1 << 14);
    int skinTextCentered(const UiSkin& skin, SkinFont font, int x, int w, int y, const char* s, uint32_t color);
    // The first n characters of s, followed by ".." when `ellipsis` (a wrapped line).
    int skinTextSpan(const UiSkin& skin, SkinFont font, int x, int y, const char* s, int n, uint32_t color,
                     bool ellipsis);
    void hit(int x, int y, int w, int h, HitKind kind, uint16_t index);

    // The topmost region containing (x, y), or nullptr. Later regions win (popups are added last).
    const HitRegion* hitTest(int x, int y) const;

    uint32_t count() const { return count_; }
    const DrawCmd& cmd(uint32_t i) const { return s_.cmds[i]; }
    const char* textAt(uint32_t offset) const { return s_.text + offset; }
    uint32_t hitCount() const { return hit_count_; }
    const HitRegion& hitAt(uint32_t i) const { return s_.hits[i]; }
    uint32_t textBytes() const { return text_used_; }
    bool overflowed() const { return overflow_; }  // a command, text or hit region did not fit

private:
    DrawCmd* push(DrawOp op);

    Storage s_{};
    uint32_t count_ = 0, text_used_ = 0, hit_count_ = 0;
    bool overflow_ = false;
};

// Monospace helpers (8-pixel cells).
inline int textWidth(const char* s, int scale = 1) {
    int n = 0;
    while (s && s[n]) ++n;
    return n * UiDrawList::kGlyph * scale;
}

// Splits `s` into at most max_lines lines of at most max_cols characters at spaces (a word longer
// than a line is cut). Writes line starts/lengths; returns the line count. The last line ends in
// ".." when text remains.
int wrapText(const char* s, int max_cols, int max_lines, const char** starts, int* lengths, bool* truncated);

// The same in the skin's proportional font: lines of at most max_width pixels; when text remains,
// the last line is shortened so that ".." still fits.
int wrapSkinText(const UiSkin& skin, SkinFont font, const char* s, int max_width, int max_lines, const char** starts,
                 int* lengths, bool* truncated);

}  // namespace ds::ui
