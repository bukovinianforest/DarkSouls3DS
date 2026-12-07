#include "ui_skin.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "../engine/assets/dsm_format.h"
#include "../engine/core/crc32.h"
#include "ui_system.h"

namespace ds::ui {
namespace {

#define DS_UI_SKIN_NAME(name, str) str,
const char* const kSpriteNames[] = {DS_UI_SKIN_SPRITES(DS_UI_SKIN_NAME)};
const char* const kPlaceNames[] = {DS_UI_SKIN_PLACES(DS_UI_SKIN_NAME)};
const char* const kColorNames[] = {DS_UI_SKIN_COLORS(DS_UI_SKIN_NAME)};
#undef DS_UI_SKIN_NAME
static_assert(sizeof(kSpriteNames) / sizeof(kSpriteNames[0]) == size_t(SkinSprite::Count), "sprite names");
static_assert(sizeof(kPlaceNames) / sizeof(kPlaceNames[0]) == size_t(SkinPlace::Count), "place names");
static_assert(sizeof(kColorNames) / sizeof(kColorNames[0]) == size_t(SkinColor::Count), "colour names");

constexpr uint32_t kInfo = dsf::fourcc('I', 'N', 'F', 'O'), kPage = dsf::fourcc('P', 'A', 'G', 'E');
constexpr uint32_t kSprt = dsf::fourcc('S', 'P', 'R', 'T'), kFont = dsf::fourcc('F', 'O', 'N', 'T');
constexpr uint32_t kGlyp = dsf::fourcc('G', 'L', 'Y', 'P'), kIcon = dsf::fourcc('I', 'C', 'O', 'N');
constexpr uint32_t kPlac = dsf::fourcc('P', 'L', 'A', 'C'), kColr = dsf::fourcc('C', 'O', 'L', 'R');

// GPU_TEXCOLOR values the skin may use, with their bits per texel.
int bitsPerTexel(uint8_t format) {
    switch (format) {
        case 2: case 3: case 4: case 5: return 16;  // RGBA5551, RGB565, RGBA4, LA8
        case 9: return 8;                           // LA4
        case 12: return 4;                          // ETC1
        case 13: return 8;                          // ETC1A4
        default: return 0;
    }
}

bool sameName(const char (&field)[24], const char* name) {
    return std::strncmp(field, name, 24) == 0 && std::memchr(field, 0, 24) != nullptr;
}

void* mallocAlloc(size_t bytes, void*) { return std::malloc(bytes); }
void mallocRelease(void* p, void*) { std::free(p); }

}  // namespace

const char* skinSpriteName(SkinSprite s) { return s < SkinSprite::Count ? kSpriteNames[int(s)] : "?"; }
const char* skinPlaceName(SkinPlace p) { return p < SkinPlace::Count ? kPlaceNames[int(p)] : "?"; }
const char* skinColorName(SkinColor c) { return c < SkinColor::Count ? kColorNames[int(c)] : "?"; }

const char* skinErrorName(SkinError e) {
    switch (e) {
        case SkinError::None: return "ok";
        case SkinError::NoData: return "no data";
        case SkinError::TooSmall: return "file too small";
        case SkinError::BadMagic: return "not a DSU1 file";
        case SkinError::BadVersion: return "unsupported version";
        case SkinError::BadHeader: return "bad header";
        case SkinError::BadCrc: return "header CRC mismatch";
        case SkinError::BadSection: return "bad section table";
        case SkinError::BadPage: return "bad texture page";
        case SkinError::BadPageCrc: return "texture page CRC mismatch";
        case SkinError::BadSprite: return "bad sprite record";
        case SkinError::BadFont: return "bad font record";
        case SkinError::BadGlyph: return "bad glyph record";
        case SkinError::BadIcon: return "bad icon record";
        case SkinError::NoFont: return "no usable font";
        case SkinError::OpenFailed: return "cannot open file";
        case SkinError::ReadFailed: return "read failed";
        case SkinError::OutOfMemory: return "out of memory";
    }
    return "?";
}

UiSkin::~UiSkin() { reset(); }

void UiSkin::reset() {
    if (owned_ && release_) release_(owned_, release_user_);
    owned_ = nullptr;
    alloc_ = nullptr;
    release_ = nullptr;
    base_ = nullptr;
    size_ = file_size_ = meta_end_ = 0;
    valid_ = texels_ = false;
    pages_ = nullptr;
    page_count_ = 0;
    sprite_table_ = nullptr;
    sprite_count_ = 0;
    for (auto& f : fonts_) f = nullptr;
    glyphs_ = nullptr;
    glyph_count_ = 0;
    icons_ = nullptr;
    icon_count_ = 0;
    for (auto& s : sprites_) s = nullptr;
    for (auto& p : places_) p = nullptr;
    for (int i = 0; i < int(SkinColor::Count); ++i) colors_[i] = 0, has_color_[i] = false;
    missing_sprites_ = missing_places_ = missing_colors_ = 0;
}

SkinError UiSkin::load(const void* data, size_t size) { return parse(data, size, true); }

// texels false: `data` holds only the first meta_end bytes of the file (releasePageData).
SkinError UiSkin::parse(const void* data, size_t size, bool texels) {
    // loadFile() and releasePageData() hand their own buffer in; anything else replaces what was
    // loaded before.
    if (data != owned_) reset();
    valid_ = texels_ = false;
    for (auto& f : fonts_) f = nullptr;
    for (auto& sp : sprites_) sp = nullptr;
    for (auto& p : places_) p = nullptr;
    for (int i = 0; i < int(SkinColor::Count); ++i) colors_[i] = 0, has_color_[i] = false;
    missing_sprites_ = missing_places_ = missing_colors_ = 0;
    if (!data) return fail(SkinError::NoData);
    if (size < sizeof(dsf::FileHeader)) return fail(SkinError::TooSmall);
    const uint8_t* b = static_cast<const uint8_t*>(data);
    dsf::FileHeader h;
    std::memcpy(&h, b, sizeof(h));
    if (h.magic != kSkinMagic) return fail(SkinError::BadMagic);
    if (h.version != kSkinVersion) return fail(SkinError::BadVersion);
    if (h.header_size != sizeof(dsf::FileHeader) || (texels ? h.file_size != size : h.meta_end != size) ||
        h.section_table_offset != h.header_size || h.section_count > 64 || h.meta_end > size ||
        uint64_t(h.section_table_offset) + uint64_t(h.section_count) * sizeof(dsf::SectionEntry) > h.meta_end)
        return fail(SkinError::BadHeader);
    if (crc32(b + h.header_size, h.meta_end - h.header_size) != h.meta_crc32) return fail(SkinError::BadCrc);
    base_ = b;
    size_ = uint32_t(size);
    file_size_ = h.file_size;
    meta_end_ = h.meta_end;

    struct Sec {
        const uint8_t* p = nullptr;
        uint32_t count = 0;
    } info, page, sprt, font, glyp, icon, plac, colr;
    for (uint32_t i = 0; i < h.section_count; ++i) {
        dsf::SectionEntry e;
        std::memcpy(&e, b + h.section_table_offset + i * sizeof(e), sizeof(e));
        if (e.offset % 4 || uint64_t(e.offset) + e.size > h.meta_end) return fail(SkinError::BadSection);
        struct Want {
            uint32_t type, record;
            Sec* sec;
        } const wants[] = {{kInfo, 32, &info}, {kPage, sizeof(SkinPageRecord), &page},
                           {kSprt, sizeof(SkinSpriteRecord), &sprt}, {kFont, sizeof(SkinFontRecord), &font},
                           {kGlyp, sizeof(SkinGlyph), &glyp}, {kIcon, sizeof(SkinIconRecord), &icon},
                           {kPlac, sizeof(SkinPlaceRecord), &plac}, {kColr, sizeof(SkinColorRecord), &colr}};
        for (const Want& w : wants) {
            if (e.type != w.type) continue;
            if (uint64_t(e.count) * w.record != e.size || w.sec->p) return fail(SkinError::BadSection);
            w.sec->p = b + e.offset;
            w.sec->count = e.count;
        }
    }
    if (!info.p || info.count != 1 || !page.p || !sprt.p) return fail(SkinError::BadSection);

    // Pages: within the file (after the metadata), size matching the format, CRC of the texels.
    pages_ = reinterpret_cast<const SkinPageRecord*>(page.p);
    page_count_ = page.count;
    if (page_count_ == 0 || page_count_ > 8) return fail(SkinError::BadPage);
    for (uint32_t i = 0; i < page_count_; ++i) {
        const SkinPageRecord& p = pages_[i];
        const int bits = bitsPerTexel(p.format);
        const bool pow2 = p.width >= 8 && p.height >= 8 && p.width <= 1024 && p.height <= 1024 &&
                          !(p.width & (p.width - 1)) && !(p.height & (p.height - 1));
        if (!bits || !pow2 || uint64_t(p.width) * p.height * bits / 8 != p.size || p.offset < h.meta_end ||
            uint64_t(p.offset) + p.size > h.file_size)
            return fail(SkinError::BadPage);
        if (texels && crc32(b + p.offset, p.size) != p.crc32) return fail(SkinError::BadPageCrc);
    }

    // Sprites: inside their page.
    sprite_table_ = reinterpret_cast<const SkinSpriteRecord*>(sprt.p);
    sprite_count_ = sprt.count;
    for (uint32_t i = 0; i < sprite_count_; ++i) {
        const SkinSpriteRecord& s = sprite_table_[i];
        if (s.page >= page_count_ || !std::memchr(s.name, 0, sizeof(s.name)) || s.w == 0 || s.h == 0 ||
            s.x + s.w > pages_[s.page].width || s.y + s.h > pages_[s.page].height)
            return fail(SkinError::BadSprite);
    }

    // Fonts: one glyph per code in [first, last], all inside the font's page.
    glyphs_ = reinterpret_cast<const SkinGlyph*>(glyp.p);
    glyph_count_ = glyp.count;
    const SkinFontRecord* frec = reinterpret_cast<const SkinFontRecord*>(font.p);
    for (uint32_t i = 0; i < font.count; ++i) {
        const SkinFontRecord& f = frec[i];
        if (f.page >= page_count_ || f.first_code > f.last_code || f.last_code > 255 ||
            f.glyph_count != f.last_code - f.first_code + 1 || uint32_t(f.first_glyph) + f.glyph_count > glyph_count_ ||
            f.line_height == 0)
            return fail(SkinError::BadFont);
        for (uint32_t g = 0; g < f.glyph_count; ++g) {
            const SkinGlyph& gl = glyphs_[f.first_glyph + g];
            if (gl.code != f.first_code + g || gl.x + gl.w > pages_[f.page].width || gl.y + gl.h > pages_[f.page].height)
                return fail(SkinError::BadGlyph);
        }
        if (f.id < uint8_t(SkinFont::Count)) fonts_[f.id] = &f;
    }
    if (!fonts_[int(SkinFont::Small)] || !fonts_[int(SkinFont::Body)]) return fail(SkinError::NoFont);

    icons_ = reinterpret_cast<const SkinIconRecord*>(icon.p);
    icon_count_ = icon.count;
    for (uint32_t i = 0; i < icon_count_; ++i)
        if (icons_[i].sprite >= sprite_count_) return fail(SkinError::BadIcon);

    // Names -> records, once.
    for (int s = 0; s < int(SkinSprite::Count); ++s) {
        for (uint32_t i = 0; i < sprite_count_ && !sprites_[s]; ++i)
            if (sameName(sprite_table_[i].name, kSpriteNames[s])) sprites_[s] = &sprite_table_[i];
        if (!sprites_[s]) ++missing_sprites_;
    }
    const SkinPlaceRecord* prec = reinterpret_cast<const SkinPlaceRecord*>(plac.p);
    for (int p = 0; p < int(SkinPlace::Count); ++p) {
        for (uint32_t i = 0; i < plac.count && !places_[p]; ++i)
            if (sameName(prec[i].name, kPlaceNames[p])) places_[p] = &prec[i];
        if (!places_[p]) ++missing_places_;
    }
    const SkinColorRecord* crec = reinterpret_cast<const SkinColorRecord*>(colr.p);
    for (int c = 0; c < int(SkinColor::Count); ++c) {
        for (uint32_t i = 0; i < colr.count && !has_color_[c]; ++i)
            if (sameName(crec[i].name, kColorNames[c])) colors_[c] = crec[i].color, has_color_[c] = true;
        if (!has_color_[c]) ++missing_colors_;
    }
    valid_ = true;
    texels_ = texels;
    return SkinError::None;
}

bool UiSkin::releasePageData() {
    if (!valid_ || !texels_ || !owned_ || !alloc_ || meta_end_ >= size_) return false;
    void* tables = alloc_(meta_end_, release_user_);
    if (!tables) return false;
    std::memcpy(tables, base_, meta_end_);
    release_(owned_, release_user_);
    owned_ = tables;
    // The copy was validated as part of the file; parsing it again only re-points the tables.
    return parse(tables, meta_end_, false) == SkinError::None;
}

SkinError UiSkin::loadFile(const char* path, const UiAllocator* allocator) {
    reset();
    if (!path) return SkinError::OpenFailed;
    FILE* f = std::fopen(path, "rb");
    if (!f) return SkinError::OpenFailed;
    long n = -1;
    if (std::fseek(f, 0, SEEK_END) == 0) n = std::ftell(f);
    if (n < long(sizeof(dsf::FileHeader)) || n > (32l << 20) || std::fseek(f, 0, SEEK_SET) != 0) {
        std::fclose(f);
        return n >= 0 && n < long(sizeof(dsf::FileHeader)) ? SkinError::TooSmall : SkinError::ReadFailed;
    }
    const UiAllocator a = allocator ? *allocator : UiAllocator{mallocAlloc, mallocRelease, nullptr};
    void* buf = a.alloc ? a.alloc(size_t(n), a.user) : nullptr;
    if (!buf) {
        std::fclose(f);
        return SkinError::OutOfMemory;
    }
    const size_t got = std::fread(buf, 1, size_t(n), f);
    std::fclose(f);
    if (got != size_t(n)) {
        a.release(buf, a.user);
        return SkinError::ReadFailed;
    }
    owned_ = buf;
    alloc_ = a.alloc;
    release_ = a.release;
    release_user_ = a.user;
    return load(buf, size_t(n));  // on failure, load() resets, which frees the buffer
}

int UiSkin::spriteIndex(SkinSprite s) const {
    const SkinSpriteRecord* r = sprite(s);
    return r ? int(r - sprite_table_) : -1;
}

const SkinSpriteRecord* UiSkin::spriteAt(uint32_t index) const {
    return valid_ && index < sprite_count_ ? &sprite_table_[index] : nullptr;
}

bool UiSkin::place(SkinPlace p, SkinRect* out) const {
    if (!valid_ || p >= SkinPlace::Count || !places_[int(p)]) return false;
    const SkinPlaceRecord& r = *places_[int(p)];
    out->x = r.x, out->y = r.y, out->w = r.w, out->h = r.h;
    return true;
}

uint32_t UiSkin::color(SkinColor c, uint32_t fallback) const {
    return valid_ && c < SkinColor::Count && has_color_[int(c)] ? colors_[int(c)] : fallback;
}

int UiSkin::iconSprite(uint8_t space, uint32_t id, IconSize size) const {
    if (!valid_) return -1;
    const uint8_t want = size == IconSize::Top ? 't' : size == IconSize::List ? 'b' : 'c';
    for (uint32_t i = 0; i < icon_count_; ++i)
        if (icons_[i].space == space && icons_[i].id == id && icons_[i].size == want) return icons_[i].sprite;
    return -1;
}

const SkinGlyph* UiSkin::glyph(SkinFont f, uint8_t code) const {
    if (!valid_ || f >= SkinFont::Count) return nullptr;
    const SkinFontRecord* r = fonts_[int(f)];
    if (code < r->first_code || code > r->last_code) {
        if (code == '?' || '?' < r->first_code || '?' > r->last_code) return nullptr;
        code = '?';
    }
    return &glyphs_[r->first_glyph + (code - r->first_code)];
}

int UiSkin::lineHeight(SkinFont f) const {
    return valid_ && f < SkinFont::Count ? fonts_[int(f)]->line_height : 0;
}

int UiSkin::fontPage(SkinFont f) const { return valid_ && f < SkinFont::Count ? fonts_[int(f)]->page : -1; }

int UiSkin::textWidth(SkinFont f, const char* s, int n) const {
    if (!s) return 0;
    uint32_t w16 = 0;
    for (int i = 0; (n < 0 || i < n) && s[i]; ++i)
        if (const SkinGlyph* g = glyph(f, uint8_t(s[i]))) w16 += g->advance16;
    return int((w16 + 15) >> 4);
}

int UiSkin::fitChars(SkinFont f, const char* s, int n, int max_width) const {
    if (!s) return 0;
    uint32_t w16 = 0;
    const uint32_t limit = max_width > 0 ? uint32_t(max_width) << 4 : 0;
    int i = 0;
    for (; (n < 0 || i < n) && s[i]; ++i) {
        const SkinGlyph* g = glyph(f, uint8_t(s[i]));
        const uint32_t next = w16 + (g ? g->advance16 : 0);
        if (next > limit) break;
        w16 = next;
    }
    return i;
}

}  // namespace ds::ui
