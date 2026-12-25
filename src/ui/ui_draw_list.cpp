#include "ui_draw_list.h"

#include <cstring>

#include "ui_skin.h"

namespace ds::ui {

void UiDrawList::clear() {
    count_ = text_used_ = hit_count_ = 0;
    overflow_ = false;
}

DrawCmd* UiDrawList::push(DrawOp op) {
    if (count_ >= s_.cmd_capacity) {
        overflow_ = true;
        return nullptr;
    }
    DrawCmd* c = &s_.cmds[count_++];
    *c = DrawCmd();
    c->op = op;
    return c;
}

void UiDrawList::rect(int x, int y, int w, int h, uint32_t color) {
    if (w <= 0 || h <= 0) return;
    if (DrawCmd* c = push(DrawOp::Rect)) {
        c->x = int16_t(x), c->y = int16_t(y), c->w = int16_t(w), c->h = int16_t(h);
        c->color = color;
    }
}

void UiDrawList::frame(int x, int y, int w, int h, uint32_t color) {
    if (w <= 0 || h <= 0) return;
    if (DrawCmd* c = push(DrawOp::Frame)) {
        c->x = int16_t(x), c->y = int16_t(y), c->w = int16_t(w), c->h = int16_t(h);
        c->color = color;
    }
}

int UiDrawList::textSpan(int x, int y, const char* s, int n, uint32_t color, bool ellipsis, int scale) {
    if (!s || scale < 1) return 0;
    int len = 0;
    while (len < n && s[len]) ++len;
    const int total = len + (ellipsis ? 2 : 0);
    if (total == 0) return 0;
    if (text_used_ + uint32_t(total) + 1 > s_.text_capacity) {
        overflow_ = true;
        return 0;
    }
    DrawCmd* c = push(DrawOp::Text);
    if (!c) return 0;
    char* dst = s_.text + text_used_;
    std::memcpy(dst, s, size_t(len));
    if (ellipsis) dst[len] = dst[len + 1] = '.';
    dst[total] = 0;
    c->x = int16_t(x), c->y = int16_t(y);
    c->w = int16_t(total * kGlyph * scale), c->h = int16_t(kGlyph * scale);
    c->scale = uint8_t(scale);
    c->color = color;
    c->text = text_used_;
    c->len = uint16_t(total);
    text_used_ += uint32_t(total) + 1;
    return c->w;
}

int UiDrawList::text(int x, int y, const char* s, uint32_t color, int max_width, int scale) {
    if (!s || !s[0] || scale < 1) return 0;
    const int cell = kGlyph * scale;
    const int cols = max_width / cell;
    if (cols <= 0) return 0;
    int len = 0;
    while (s[len] && len <= cols) ++len;
    if (len <= cols) return textSpan(x, y, s, len, color, false, scale);
    if (cols < 3) return textSpan(x, y, s, cols, color, false, scale);
    return textSpan(x, y, s, cols - 2, color, true, scale);
}

int UiDrawList::textRight(int right, int y, const char* s, uint32_t color, int scale) {
    return text(right - textWidth(s, scale), y, s, color, 1 << 14, scale);
}

void UiDrawList::icon(int x, int y, uint16_t icon, char symbol, uint32_t color) {
    if (DrawCmd* c = push(DrawOp::Icon)) {
        c->x = int16_t(x), c->y = int16_t(y), c->w = 16, c->h = 16;
        c->icon = icon;
        c->symbol = symbol;
        c->color = color;
    }
}

void UiDrawList::sprite(int x, int y, int w, int h, int index, uint32_t tint) {
    if (index < 0 || w <= 0 || h <= 0) return;
    if (DrawCmd* c = push(DrawOp::Sprite)) {
        c->x = int16_t(x), c->y = int16_t(y), c->w = int16_t(w), c->h = int16_t(h);
        c->icon = uint16_t(index);
        c->color = tint;
    }
}

void UiDrawList::itemPicture(int x, int y, int w, int h, int index, uint32_t tint) {
    if (index < 0 || w <= 0 || h <= 0) return;
    if (DrawCmd* c = push(DrawOp::ItemPicture)) {
        c->x = int16_t(x), c->y = int16_t(y), c->w = int16_t(w), c->h = int16_t(h);
        c->icon = uint16_t(index);
        c->color = tint;
    }
}

int UiDrawList::skinTextSpan(const UiSkin& skin, SkinFont font, int x, int y, const char* s, int n, uint32_t color,
                             bool ellipsis) {
    if (!s || !skin.valid()) return 0;
    int len = 0;
    while (len < n && s[len]) ++len;
    const int total = len + (ellipsis ? 2 : 0);
    if (total == 0) return 0;
    if (text_used_ + uint32_t(total) + 1 > s_.text_capacity) {
        overflow_ = true;
        return 0;
    }
    DrawCmd* c = push(DrawOp::SkinText);
    if (!c) return 0;
    char* dst = s_.text + text_used_;
    std::memcpy(dst, s, size_t(len));
    if (ellipsis) dst[len] = dst[len + 1] = '.';
    dst[total] = 0;
    c->x = int16_t(x), c->y = int16_t(y);
    c->w = int16_t(skin.textWidth(font, dst, total)), c->h = int16_t(skin.lineHeight(font));
    c->scale = uint8_t(font);
    c->color = color;
    c->text = text_used_;
    c->len = uint16_t(total);
    text_used_ += uint32_t(total) + 1;
    return c->w;
}

int UiDrawList::skinText(const UiSkin& skin, SkinFont font, int x, int y, const char* s, uint32_t color, int max_width) {
    if (!s || !s[0] || !skin.valid() || max_width <= 0) return 0;
    if (skin.textWidth(font, s) <= max_width) return skinTextSpan(skin, font, x, y, s, 1 << 14, color, false);
    const int dots = skin.textWidth(font, "..");
    if (dots > max_width) return 0;
    return skinTextSpan(skin, font, x, y, s, skin.fitChars(font, s, -1, max_width - dots), color, true);
}

int UiDrawList::skinTextRight(const UiSkin& skin, SkinFont font, int right, int y, const char* s, uint32_t color,
                              int max_width) {
    if (!s || !skin.valid()) return 0;
    const int w = skin.textWidth(font, s);
    const int x = right - (w < max_width ? w : max_width);
    return skinText(skin, font, x, y, s, color, max_width);
}

int UiDrawList::skinTextCentered(const UiSkin& skin, SkinFont font, int x, int w, int y, const char* s, uint32_t color) {
    if (!s || !skin.valid()) return 0;
    const int tw = skin.textWidth(font, s);
    return skinText(skin, font, tw < w ? x + (w - tw) / 2 : x, y, s, color, w);
}

void UiDrawList::hit(int x, int y, int w, int h, HitKind kind, uint16_t index) {
    if (w <= 0 || h <= 0) return;
    if (hit_count_ >= s_.hit_capacity) {
        overflow_ = true;
        return;
    }
    s_.hits[hit_count_++] = {int16_t(x), int16_t(y), int16_t(w), int16_t(h), kind, index};
}

const HitRegion* UiDrawList::hitTest(int x, int y) const {
    for (uint32_t i = hit_count_; i-- > 0;) {
        const HitRegion& r = s_.hits[i];
        if (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) return &r;
    }
    return nullptr;
}

int wrapText(const char* s, int max_cols, int max_lines, const char** starts, int* lengths, bool* truncated) {
    if (truncated) *truncated = false;
    if (!s || max_cols <= 0 || max_lines <= 0) return 0;
    int lines = 0;
    const char* p = s;
    while (*p) {
        while (*p == ' ') ++p;
        if (!*p) break;
        if (lines == max_lines) {
            if (truncated) *truncated = true;
            break;
        }
        int n = 0, cut = -1;
        while (p[n] && p[n] != '\n' && n < max_cols) {
            if (p[n] == ' ') cut = n;
            ++n;
        }
        if (p[n] && p[n] != '\n' && p[n] != ' ' && cut > 0) n = cut;  // break at the last space
        starts[lines] = p;
        lengths[lines] = n;
        ++lines;
        p += n;
        if (*p == '\n') ++p;
    }
    return lines;
}

int wrapSkinText(const UiSkin& skin, SkinFont font, const char* s, int max_width, int max_lines, const char** starts,
                 int* lengths, bool* truncated) {
    if (truncated) *truncated = false;
    if (!s || !skin.valid() || max_width <= 0 || max_lines <= 0) return 0;
    int lines = 0;
    const char* p = s;
    while (*p) {
        while (*p == ' ') ++p;
        if (!*p) break;
        if (lines == max_lines) {
            if (truncated) *truncated = true;
            // The last line has to leave room for "..".
            const int dots = skin.textWidth(font, "..");
            const int keep = skin.fitChars(font, starts[lines - 1], lengths[lines - 1], max_width - dots);
            lengths[lines - 1] = keep;
            break;
        }
        int n = skin.fitChars(font, p, -1, max_width);
        int stop = 0;
        while (stop < n && p[stop] != '\n') ++stop;
        if (stop < n) n = stop;  // explicit line break
        else if (p[n] && p[n] != ' ' && p[n] != '\n') {
            int cut = n;
            while (cut > 0 && p[cut] != ' ') --cut;
            if (cut > 0) n = cut;  // break at the last space; a word longer than a line is cut
        }
        if (n == 0) n = 1;  // a single glyph wider than the line: draw it anyway, never loop
        starts[lines] = p;
        lengths[lines] = n;
        ++lines;
        p += n;
        if (*p == '\n') ++p;
    }
    return lines;
}

}  // namespace ds::ui
