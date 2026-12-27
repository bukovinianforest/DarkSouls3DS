// Host tests of the original-UI skin (src/ui/ui_skin.*) and the original views
// (src/ui/ui_original_views.*): DSU1 parsing and validation on synthetic files, lifetime and
// allocation failures, layouts A/B, touch regions, text clipping. With DS_UI_SKIN=<ui_original.dsu>
// (built by tools/asset_converter/dsconv/ui/ui_convert.py from the player's game files) the real
// skin is checked too; without it those checks are skipped, never faked.
// Built with ASan/UBSan by scripts/test_ui.sh.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <new>
#include <string>
#include <vector>

#include "engine/assets/dsm_format.h"
#include "ui/demo/ui_demo_data.h"
#include "ui/ui_gameplay_adapter.h"
#include "ui/ui_input.h"
#include "ui/ui_original_views.h"
#include "ui/ui_skin.h"
#include "ui/ui_views.h"
#include "gameplay/progression/oscar_dialogue.h"
#include "gameplay/progression/firelink_encounter_tables.h"
#include "ui/ui_system.h"

using namespace ds;
using namespace ds::ui;

static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; fprintf(stderr, "%s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)

// Every C++ allocation in the process is counted: the UI must not make any after initialize().
static long g_news = 0;
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
void* operator new(size_t n) {
    ++g_news;
    if (void* p = std::malloc(n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }

namespace {

struct CountingAllocator {
    long allocs = 0, frees = 0;
    long fail_after = -1;  // >= 0: that many allocations succeed, the rest fail
    static void* alloc(size_t n, void* user) {
        auto* self = static_cast<CountingAllocator*>(user);
        if (self->fail_after >= 0 && self->allocs >= self->fail_after) return nullptr;
        ++self->allocs;
        return std::malloc(n);
    }
    static void release(void* p, void* user) {
        ++static_cast<CountingAllocator*>(user)->frees;
        std::free(p);
    }
    UiAllocator api() { return {alloc, release, this}; }
};

uint32_t crc32(const uint8_t* p, size_t n) {
    uint32_t c = 0xFFFFFFFFu;
    for (size_t i = 0; i < n; ++i) {
        c ^= p[i];
        for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
    }
    return c ^ 0xFFFFFFFFu;
}

template <size_t N>
void setName(char (&dst)[N], const char* s) {
    std::memset(dst, 0, N);
    std::strncpy(dst, s, N - 1);
}

// --- a synthetic DSU1 file, written the way ui_convert.py writes it ------------------------------

constexpr int kPageW = 64, kPageH = 64;
constexpr int kAdvance16 = 5 * 16;  // 5 px per glyph; 'W' is 7 px

struct Records {
    std::vector<SkinPageRecord> pages;
    std::vector<std::vector<uint8_t>> texels;
    std::vector<SkinSpriteRecord> sprites;
    std::vector<SkinFontRecord> fonts;
    std::vector<SkinGlyph> glyphs;
    std::vector<SkinIconRecord> icons;
    std::vector<SkinPlaceRecord> places;
    std::vector<SkinColorRecord> colors;
    bool info = true;
};

// The rectangle every synthetic place gets, except the ones a test looks at.
SkinRect placeRect(SkinPlace p) {
    switch (p) {
        case SkinPlace::ItemIconC: return {40, 60, 30, 34};
        case SkinPlace::HudHpPlate: return {20, 10, 100, 4};
        case SkinPlace::BossBar: return {100, 200, 200, 5};
        case SkinPlace::MsgBox: return {100, 150, 200, 24};
        case SkinPlace::MsgText: return {110, 156, 180, 12};
        case SkinPlace::BossName: return {100, 188, 200, 12};
        case SkinPlace::GetRow: return {100, 96, 220, 24};
        case SkinPlace::GetName: return {130, 100, 150, 12};
        case SkinPlace::GetCount: return {280, 100, 30, 12};
        case SkinPlace::HudItemName: return {40, 220, 120, 12};
        default: return {int16_t(10 + int(p) * 3 % 200), int16_t(20 + int(p) % 150), 20, 12};
    }
}

Records defaultRecords() {
    Records r;
    SkinPageRecord page{};
    page.width = kPageW, page.height = kPageH, page.format = 4 /* GPU_RGBA4 */, page.bytes_per_texel = 2;
    page.size = kPageW * kPageH * 2;
    r.pages.push_back(page);
    std::vector<uint8_t> tex(page.size);
    for (size_t i = 0; i < tex.size(); ++i) tex[i] = uint8_t(i * 7 + 3);
    r.texels.push_back(tex);
    for (int s = 0; s < int(SkinSprite::Count); ++s) {
        SkinSpriteRecord rec{};
        setName(rec.name, skinSpriteName(SkinSprite(s)));
        rec.x = uint16_t(s % 8 * 8), rec.y = uint16_t(s / 8 % 8 * 8), rec.w = 4, rec.h = 4;
        rec.flags = SkinSprite(s) == SkinSprite::HudLock ? 1 : 0;
        rec.tint = 0xFF808080u + uint32_t(s);
        r.sprites.push_back(rec);
    }
    // Item icons get sprites of their own after the named ones.
    const struct { uint8_t space; uint32_t id; char size; } icons[] = {
        {uint8_t(ItemSpace::Goods), 2010, 't'}, {uint8_t(ItemSpace::Goods), 2010, 'b'}, {uint8_t(ItemSpace::Goods), 2010, 'c'},
        {kIconSpaceWeaponModel, 204, 't'}, {kIconSpaceWeaponModel, 204, 'c'},
    };
    for (const auto& i : icons) {
        SkinSpriteRecord rec{};
        char name[24];
        snprintf(name, sizeof(name), "icon.%u.%lu.%c", unsigned(i.space), (unsigned long)i.id, i.size);
        setName(rec.name, name);
        rec.x = 60, rec.y = 60, rec.w = 4, rec.h = 4, rec.tint = 0xFFFFFFFFu;
        SkinIconRecord ic{};
        ic.space = i.space, ic.size = uint8_t(i.size), ic.sprite = uint16_t(r.sprites.size()), ic.id = i.id, ic.icon_id = 1;
        r.sprites.push_back(rec);
        r.icons.push_back(ic);
    }
    const uint8_t heights[2] = {11, 14};
    for (uint8_t f = 0; f < 2; ++f) {
        SkinFontRecord fr{};
        fr.id = f, fr.line_height = heights[f], fr.page = 0, fr.first_code = 32, fr.last_code = 126;
        fr.first_glyph = uint16_t(r.glyphs.size()), fr.glyph_count = 95;
        r.fonts.push_back(fr);
        for (int code = 32; code <= 126; ++code) {
            SkinGlyph g{};
            const int i = code - 32;
            g.code = uint16_t(code);
            g.x = uint16_t(i % 16 * 4), g.y = uint16_t(i / 16 * 8);
            g.w = code == ' ' ? 0 : 4, g.h = code == ' ' ? 0 : heights[f];
            g.advance16 = uint16_t(code == 'W' ? 7 * 16 : kAdvance16);
            r.glyphs.push_back(g);
        }
    }
    for (int p = 0; p < int(SkinPlace::Count); ++p) {
        SkinPlaceRecord rec{};
        setName(rec.name, skinPlaceName(SkinPlace(p)));
        const SkinRect pr = placeRect(SkinPlace(p));
        rec.x = pr.x, rec.y = pr.y, rec.w = pr.w, rec.h = pr.h;
        r.places.push_back(rec);
    }
    // A gauge's end cap closes its plate, as in menu.drb: a shorter gauge moves it left (gaugeLength).
    const auto endOf = [&](SkinPlace end, SkinPlace plate) {
        r.places[int(end)].x = int16_t(r.places[int(plate)].x + r.places[int(plate)].w), r.places[int(end)].y = r.places[int(plate)].y;
    };
    endOf(SkinPlace::HudHpEnd, SkinPlace::HudHpPlate), endOf(SkinPlace::HudStEnd, SkinPlace::HudStPlate);
    for (int c = 0; c < int(SkinColor::Count); ++c) {
        SkinColorRecord rec{};
        setName(rec.name, skinColorName(SkinColor(c)));
        rec.color = 0xFF000000u | uint32_t(c * 0x010203);
        r.colors.push_back(rec);
    }
    return r;
}

template <typename T>
void put(std::vector<uint8_t>& out, const T& v) {
    const uint8_t* p = reinterpret_cast<const uint8_t*>(&v);
    out.insert(out.end(), p, p + sizeof(T));
}

std::vector<uint8_t> serialize(const Records& r) {
    struct Sec {
        uint32_t type;
        std::vector<uint8_t> bytes;
        uint32_t count;
    };
    std::vector<Sec> secs;
    if (r.info) {
        Sec s{dsf::fourcc('I', 'N', 'F', 'O'), {}, 1};
        put(s.bytes, uint32_t(1));
        put(s.bytes, uint16_t(1280));
        put(s.bytes, uint16_t(720));
        char gen[24] = "test_ui_skin";
        s.bytes.insert(s.bytes.end(), gen, gen + 24);
        secs.push_back(s);
    }
    auto table = [&](uint32_t type, const auto& v) {
        Sec s{type, {}, uint32_t(v.size())};
        for (const auto& rec : v) put(s.bytes, rec);
        secs.push_back(s);
    };
    // PAGE offsets are filled in below, once the metadata size is known.
    table(dsf::fourcc('P', 'A', 'G', 'E'), r.pages);
    table(dsf::fourcc('S', 'P', 'R', 'T'), r.sprites);
    table(dsf::fourcc('F', 'O', 'N', 'T'), r.fonts);
    table(dsf::fourcc('G', 'L', 'Y', 'P'), r.glyphs);
    table(dsf::fourcc('I', 'C', 'O', 'N'), r.icons);
    table(dsf::fourcc('P', 'L', 'A', 'C'), r.places);
    table(dsf::fourcc('C', 'O', 'L', 'R'), r.colors);

    uint32_t pos = sizeof(dsf::FileHeader) + uint32_t(secs.size() * sizeof(dsf::SectionEntry));
    std::vector<dsf::SectionEntry> entries;
    for (const Sec& s : secs) {
        pos = (pos + 3) & ~3u;
        entries.push_back({s.type, pos, uint32_t(s.bytes.size()), s.count});
        pos += uint32_t(s.bytes.size());
    }
    const uint32_t meta_end = pos;
    uint32_t blob = (meta_end + 15) & ~15u;
    std::vector<SkinPageRecord> pages = r.pages;
    for (size_t i = 0; i < pages.size(); ++i) {
        if (!pages[i].offset) pages[i].offset = blob;
        if (!pages[i].crc32 && i < r.texels.size()) pages[i].crc32 = crc32(r.texels[i].data(), r.texels[i].size());
        blob += (uint32_t(i < r.texels.size() ? r.texels[i].size() : 0) + 15) & ~15u;
    }
    for (Sec& s : secs) {
        if (s.type != dsf::fourcc('P', 'A', 'G', 'E')) continue;
        s.bytes.clear();
        for (const SkinPageRecord& p : pages) put(s.bytes, p);
    }

    std::vector<uint8_t> out(blob, 0);
    dsf::FileHeader h{};
    h.magic = kSkinMagic, h.version = kSkinVersion, h.header_size = sizeof(dsf::FileHeader), h.file_size = blob;
    h.section_count = uint32_t(secs.size()), h.section_table_offset = sizeof(dsf::FileHeader), h.meta_end = meta_end;
    std::memcpy(out.data() + sizeof(h), entries.data(), entries.size() * sizeof(dsf::SectionEntry));
    for (size_t i = 0; i < secs.size(); ++i)
        if (!secs[i].bytes.empty())  // an empty table (a test case) has no data() to copy
            std::memcpy(out.data() + entries[i].offset, secs[i].bytes.data(), secs[i].bytes.size());
    uint32_t at = (meta_end + 15) & ~15u;
    for (size_t i = 0; i < r.texels.size(); ++i) {
        std::memcpy(out.data() + at, r.texels[i].data(), r.texels[i].size());
        at += (uint32_t(r.texels[i].size()) + 15) & ~15u;
    }
    h.meta_crc32 = crc32(out.data() + h.header_size, meta_end - h.header_size);
    std::memcpy(out.data(), &h, sizeof(h));
    return out;
}

std::vector<uint8_t> makeSkin(const std::function<void(Records&)>& edit = nullptr) {
    Records r = defaultRecords();
    if (edit) edit(r);
    return serialize(r);
}

// The header's meta CRC after a byte of the metadata was changed on purpose.
void fixCrc(std::vector<uint8_t>& f) {
    dsf::FileHeader h;
    std::memcpy(&h, f.data(), sizeof(h));
    h.meta_crc32 = crc32(f.data() + h.header_size, h.meta_end - h.header_size);
    std::memcpy(f.data(), &h, sizeof(h));
}

bool writeFile(const char* path, const std::vector<uint8_t>& data) {
    FILE* f = std::fopen(path, "wb");
    if (!f) return false;
    const bool ok = std::fwrite(data.data(), 1, data.size(), f) == data.size();
    return std::fclose(f) == 0 && ok;
}

// --- draw list helpers --------------------------------------------------------------------------

int countOp(const UiDrawList& l, DrawOp op) {
    int n = 0;
    for (uint32_t i = 0; i < l.count(); ++i) n += l.cmd(i).op == op;
    return n;
}

bool hasSprite(const UiDrawList& l, int index) {
    for (uint32_t i = 0; i < l.count(); ++i)
        if (l.cmd(i).op == DrawOp::Sprite && l.cmd(i).icon == index) return true;
    return false;
}

bool hasSkinText(const UiDrawList& l, const char* s) {
    for (uint32_t i = 0; i < l.count(); ++i)
        if (l.cmd(i).op == DrawOp::SkinText && std::strstr(l.textAt(l.cmd(i).text), s)) return true;
    return false;
}

// Sprite indices exist in the skin; nothing the original views draw uses the monospace font.
bool skinOpsValid(const UiDrawList& l, const UiSkin& skin) {
    for (uint32_t i = 0; i < l.count(); ++i) {
        const DrawCmd& c = l.cmd(i);
        if (c.op == DrawOp::Sprite && c.icon >= skin.spriteCount()) return false;
        if (c.op == DrawOp::SkinText && c.scale >= uint8_t(SkinFont::Count)) return false;
        if (c.op == DrawOp::Text || c.op == DrawOp::Icon) return false;
    }
    return !l.overflowed();
}

bool inside(const UiDrawList& l, int w, int h) {
    for (uint32_t i = 0; i < l.count(); ++i) {
        const DrawCmd& c = l.cmd(i);
        if (c.x < 0 || c.y < 0 || c.x + c.w > w || c.y + c.h > h) {
            fprintf(stderr, "  command %u op %d at %d,%d %dx%d outside %dx%d\n", i, int(c.op), c.x, c.y, c.w, c.h, w, h);
            return false;
        }
    }
    for (uint32_t i = 0; i < l.hitCount(); ++i) {
        const HitRegion& r = l.hitAt(i);
        if (r.x < 0 || r.y < 0 || r.x + r.w > w || r.y + r.h > h) {
            fprintf(stderr, "  hit %u kind %d at %d,%d %dx%d outside\n", i, int(r.kind), r.x, r.y, r.w, r.h);
            return false;
        }
    }
    return true;
}

const HitRegion* findHit(const UiDrawList& l, HitKind kind, int index) {
    for (uint32_t i = 0; i < l.hitCount(); ++i)
        if (l.hitAt(i).kind == kind && l.hitAt(i).index == index) return &l.hitAt(i);
    return nullptr;
}

struct Driver {
    DualScreenUI& ui;
    UiInputMapper mapper;
    explicit Driver(DualScreenUI& u) : ui(u), mapper(bindings()) {}
    static UiKeyBindings bindings() {
        UiKeyBindings b;
        b.menu = hid::kStart;
        return b;
    }
    void frame(uint32_t down, uint32_t held, int tx = -1, int ty = -1, float dt = 1.0f / 30) {
        ui.update(mapper.map(down, held | down, tx, ty, dt), dt);
    }
    void press(uint32_t key) {
        frame(key, key);
        frame(0, 0);
    }
    void tap(int x, int y) {
        frame(hid::kTouch, hid::kTouch, x, y);
        frame(0, 0);
    }
    // Taps the middle of the region the current lower screen has for (kind, index).
    bool tapHit(HitKind kind, int index) {
        const HitRegion* r = findHit(ui.lowerScreen(), kind, index);
        if (!r) return false;
        tap(r->x + r->w / 2, r->y + r->h / 2);
        return true;
    }
};

void publishDemo(DualScreenUI& ui, demo::DemoGame& game) {
    game.publish(ui, 0.0f);
    HudState hud;
    hud.hp = {70, 100, true};
    hud.stamina = {40, 100, true};
    hud.lock_on = true, hud.lock_x = 200, hud.lock_y = 120;
    setBossBar(&hud, true, "Asylum Demon", 300, 500);
    ui.setHud(hud);
}

// --- tests --------------------------------------------------------------------------------------

void skinParsesValidFile() {
    const std::vector<uint8_t> f = makeSkin();
    UiSkin s;
    CHECK(s.load(f.data(), f.size()) == SkinError::None);
    CHECK(s.valid() && s.hasPageData());
    CHECK(s.pageCount() == 1 && s.page(0).width == kPageW && s.pageTexels(0) != nullptr);
    CHECK(s.pageTexels(0)[5] == uint8_t(5 * 7 + 3));
    CHECK(s.missingSprites() == 0 && s.missingPlaces() == 0 && s.missingColors() == 0);
    CHECK(s.spriteCount() == uint32_t(SkinSprite::Count) + 5);
    for (int i = 0; i < int(SkinSprite::Count); ++i) {
        const SkinSpriteRecord* r = s.sprite(SkinSprite(i));
        CHECK(r && std::strcmp(r->name, skinSpriteName(SkinSprite(i))) == 0);
        CHECK(s.spriteIndex(SkinSprite(i)) == i && s.spriteAt(uint32_t(i)) == r);
    }
    CHECK(s.sprite(SkinSprite::HudLock)->flags == 1);
    CHECK(s.spriteAt(s.spriteCount()) == nullptr);
    SkinRect rc;
    CHECK(s.place(SkinPlace::ItemIconC, &rc) && rc.x == 40 && rc.y == 60 && rc.w == 30 && rc.h == 34);
    CHECK(s.color(SkinColor::MenuText, 7) == (0xFF000000u | uint32_t(int(SkinColor::MenuText) * 0x010203)));
    // Icons: goods 2010 at its three sizes, the weapon model, nothing else.
    const int base = int(SkinSprite::Count);
    CHECK(s.iconSprite(uint8_t(ItemSpace::Goods), 2010, IconSize::Top) == base);
    CHECK(s.iconSprite(uint8_t(ItemSpace::Goods), 2010, IconSize::List) == base + 1);
    CHECK(s.iconSprite(uint8_t(ItemSpace::Goods), 2010, IconSize::Cluster) == base + 2);
    CHECK(s.iconSprite(kIconSpaceWeaponModel, 204, IconSize::Top) == base + 3);
    CHECK(s.iconSprite(kIconSpaceWeaponModel, 204, IconSize::List) == -1);
    CHECK(s.iconSprite(uint8_t(ItemSpace::Goods), 2011, IconSize::Top) == -1);
    CHECK(s.iconSprite(uint8_t(ItemSpace::Weapon), 2010, IconSize::Top) == -1);
    // Font metrics: 1/16-pixel advances, '?' for codes outside the font.
    CHECK(s.lineHeight(SkinFont::Small) == 11 && s.lineHeight(SkinFont::Body) == 14);
    CHECK(s.fontPage(SkinFont::Body) == 0);
    CHECK(s.textWidth(SkinFont::Body, "AB") == 10 && s.textWidth(SkinFont::Body, "AW") == 12);
    CHECK(s.textWidth(SkinFont::Body, "ABCD", 2) == 10 && s.textWidth(SkinFont::Body, nullptr) == 0);
    CHECK(s.glyph(SkinFont::Small, 200) == s.glyph(SkinFont::Small, '?'));
    CHECK(s.glyph(SkinFont::Small, '\n') == s.glyph(SkinFont::Small, '?'));
    CHECK(s.glyph(SkinFont::Count, 'A') == nullptr);
    CHECK(s.fitChars(SkinFont::Body, "ABCDEF", -1, 12) == 2 && s.fitChars(SkinFont::Body, "ABCDEF", 1, 100) == 1);
    CHECK(s.fitChars(SkinFont::Body, "ABC", -1, 0) == 0);
    s.reset();
    s.reset();
    CHECK(!s.valid() && s.sprite(SkinSprite::HudLock) == nullptr && s.textWidth(SkinFont::Body, "AB") == 0);
    CHECK(s.color(SkinColor::MenuText, 7) == 7 && s.iconSprite(1, 2010, IconSize::Top) == -1 && !s.place(SkinPlace::MsgBox, &rc));
}

void skinRejectsBadFiles() {
    struct Case {
        const char* what;
        SkinError want;
        std::function<void(Records&)> edit;
        std::function<void(std::vector<uint8_t>&)> patch;
    };
    auto hdr = [](std::vector<uint8_t>& f, size_t field_offset, uint32_t v, size_t bytes) {
        std::memcpy(f.data() + field_offset, &v, bytes);
    };
    const Case cases[] = {
        {"magic", SkinError::BadMagic, nullptr, [&](auto& f) { hdr(f, 0, 0x31534D44, 4); }},
        {"version", SkinError::BadVersion, nullptr, [&](auto& f) { hdr(f, 4, 2, 2); }},
        {"header size", SkinError::BadHeader, nullptr, [&](auto& f) { hdr(f, 6, 28, 2); }},
        {"file size", SkinError::BadHeader, nullptr, [](auto& f) { f.push_back(0); }},
        {"truncated", SkinError::BadHeader, nullptr, [](auto& f) { f.resize(f.size() - 16); }},
        {"section count", SkinError::BadHeader, nullptr, [&](auto& f) { hdr(f, 12, 200, 4); }},
        {"meta crc", SkinError::BadCrc, nullptr, [](auto& f) { f[40] ^= 1; }},
        {"page crc", SkinError::BadPageCrc, nullptr, [](auto& f) { f[f.size() - 1] ^= 1; }},
        {"no INFO", SkinError::BadSection, [](Records& r) { r.info = false; }, nullptr},
        {"no pages", SkinError::BadPage, [](Records& r) { r.pages.clear(); r.texels.clear(); }, nullptr},
        {"page format", SkinError::BadPage, [](Records& r) { r.pages[0].format = 7; }, nullptr},
        {"page not pow2", SkinError::BadPage,
         [](Records& r) { r.pages[0].width = 48; r.pages[0].size = 48 * 64 * 2; r.texels[0].resize(48 * 64 * 2); }, nullptr},
        {"page size", SkinError::BadPage, [](Records& r) { r.pages[0].size -= 2; r.texels[0].resize(r.pages[0].size); },
         nullptr},
        {"page offset", SkinError::BadPage, [](Records& r) { r.pages[0].offset = 64; }, nullptr},
        {"page past end", SkinError::BadPage, [](Records& r) { r.pages[0].offset = 1u << 20; }, nullptr},
        {"sprite outside", SkinError::BadSprite, [](Records& r) { r.sprites[3].x = kPageW - 2; }, nullptr},
        {"sprite page", SkinError::BadSprite, [](Records& r) { r.sprites[3].page = 1; }, nullptr},
        {"sprite empty", SkinError::BadSprite, [](Records& r) { r.sprites[3].w = 0; }, nullptr},
        {"sprite name", SkinError::BadSprite, [](Records& r) { std::memset(r.sprites[3].name, 'a', 24); }, nullptr},
        {"glyph outside", SkinError::BadGlyph, [](Records& r) { r.glyphs[10].y = kPageH - 4; }, nullptr},
        {"glyph code", SkinError::BadGlyph, [](Records& r) { r.glyphs[10].code = 999; }, nullptr},
        {"font count", SkinError::BadFont, [](Records& r) { r.fonts[1].glyph_count = 94; }, nullptr},
        {"font range", SkinError::BadFont, [](Records& r) { r.fonts[1].first_glyph = 150; }, nullptr},
        {"font page", SkinError::BadFont, [](Records& r) { r.fonts[0].page = 3; }, nullptr},
        {"no body font", SkinError::NoFont, [](Records& r) { r.fonts[1].id = 7; }, nullptr},
        {"icon sprite", SkinError::BadIcon, [](Records& r) { r.icons[2].sprite = 5000; }, nullptr},
        {"section size", SkinError::BadSection, nullptr,
         [&](auto& f) {  // PLAC count one too many: count x record != size
             dsf::FileHeader h;
             std::memcpy(&h, f.data(), sizeof(h));
             for (uint32_t i = 0; i < h.section_count; ++i) {
                 dsf::SectionEntry e;
                 std::memcpy(&e, f.data() + h.section_table_offset + i * sizeof(e), sizeof(e));
                 if (e.type != dsf::fourcc('P', 'L', 'A', 'C')) continue;
                 ++e.count;
                 std::memcpy(f.data() + h.section_table_offset + i * sizeof(e), &e, sizeof(e));
             }
             fixCrc(f);
         }},
    };
    for (const Case& c : cases) {
        std::vector<uint8_t> f = makeSkin(c.edit);
        if (c.patch) c.patch(f);
        UiSkin s;
        const SkinError e = s.load(f.data(), f.size());
        if (e != c.want) fprintf(stderr, "  case '%s': %s, expected %s\n", c.what, skinErrorName(e), skinErrorName(c.want));
        CHECK(e == c.want);
        CHECK(!s.valid() && s.spriteCount() == 0 && s.sprite(SkinSprite::MsgBox) == nullptr);
    }
    UiSkin s;
    const std::vector<uint8_t> f = makeSkin();
    CHECK(s.load(nullptr, 100) == SkinError::NoData);
    CHECK(s.load(f.data(), 10) == SkinError::TooSmall);
    // A failed load forgets the skin that was loaded before.
    CHECK(s.load(f.data(), f.size()) == SkinError::None);
    std::vector<uint8_t> bad = f;
    bad[0] ^= 1;
    CHECK(s.load(bad.data(), bad.size()) == SkinError::BadMagic && !s.valid());
    for (int e = 0; e <= int(SkinError::OutOfMemory); ++e) CHECK(std::strcmp(skinErrorName(SkinError(e)), "?") != 0);
}

void skinFileLifetime() {
    const char* path = "ui_skin_test.dsu";
    const std::vector<uint8_t> f = makeSkin();
    CHECK(writeFile(path, f));
    {
        CountingAllocator a;
        const UiAllocator api = a.api();
        UiSkin s;
        CHECK(s.loadFile(path, &api) == SkinError::None && a.allocs == 1);
        CHECK(s.fileBytes() == f.size() && s.residentBytes() == f.size());
        // After the upload the texels go; tables and lookups stay.
        CHECK(s.releasePageData());
        CHECK(a.allocs == 2 && a.frees == 1);
        CHECK(s.valid() && !s.hasPageData() && s.pageTexels(0) == nullptr);
        CHECK(s.residentBytes() < s.fileBytes() && s.fileBytes() == f.size());
        CHECK(s.missingSprites() == 0 && s.textWidth(SkinFont::Body, "AW") == 12);
        CHECK(s.iconSprite(uint8_t(ItemSpace::Goods), 2010, IconSize::List) == int(SkinSprite::Count) + 1);
        SkinRect rc;
        CHECK(s.place(SkinPlace::ItemIconC, &rc) && rc.w == 30);
        CHECK(std::strcmp(s.sprite(SkinSprite::UtilWhite)->name, "util.white") == 0);
        CHECK(!s.releasePageData() && a.allocs == 2);  // nothing left to drop
        s.reset();
        CHECK(a.frees == 2);
        for (int i = 0; i < 5; ++i) CHECK(s.loadFile(path, &api) == SkinError::None);
        s.reset();
        CHECK(a.allocs == a.frees);
        // The copy of the tables cannot be allocated: everything stays as it was.
        CHECK(s.loadFile(path, &api) == SkinError::None);
        a.fail_after = a.allocs;
        CHECK(!s.releasePageData() && s.hasPageData() && s.pageTexels(0) != nullptr);
        s.reset();
        CHECK(a.allocs == a.frees);
        // The file buffer cannot be allocated.
        CHECK(s.loadFile(path, &api) == SkinError::OutOfMemory && !s.valid());
        CHECK(a.allocs == a.frees);
    }
    {
        UiSkin s;
        CHECK(s.loadFile("does/not/exist.dsu") == SkinError::OpenFailed);
        CHECK(s.loadFile(nullptr) == SkinError::OpenFailed);
        // A skin parsed from someone else's memory owns nothing to drop.
        CHECK(s.load(f.data(), f.size()) == SkinError::None && !s.releasePageData() && s.hasPageData());
        // A damaged file is rejected and its buffer freed.
        std::vector<uint8_t> bad = f;
        bad[f.size() - 1] ^= 1;
        CHECK(writeFile(path, bad));
        CountingAllocator a;
        const UiAllocator api = a.api();
        CHECK(s.loadFile(path, &api) == SkinError::BadPageCrc && a.allocs == 1 && a.frees == 1);
        CHECK(writeFile(path, std::vector<uint8_t>(f.begin(), f.begin() + 20)));
        CHECK(s.loadFile(path, &api) == SkinError::TooSmall && a.allocs == a.frees);
    }
    std::remove(path);
}

void skinMissingNamesFallBack() {
    // Half of the sprites, places and colours are missing: counted, and the views skip them.
    const std::vector<uint8_t> f = makeSkin([](Records& r) {
        for (size_t i = 0; i < size_t(SkinSprite::Count); i += 2) setName(r.sprites[i].name, "unused.sprite");
        for (size_t i = 0; i < r.places.size(); i += 2) setName(r.places[i].name, "unused.place");
        for (size_t i = 0; i < r.colors.size(); i += 2) setName(r.colors[i].name, "unused.colour");
    });
    UiSkin s;
    CHECK(s.load(f.data(), f.size()) == SkinError::None);
    CHECK(s.missingSprites() == (uint32_t(SkinSprite::Count) + 1) / 2);
    CHECK(s.missingPlaces() == (uint32_t(SkinPlace::Count) + 1) / 2);
    CHECK(s.missingColors() == (uint32_t(SkinColor::Count) + 1) / 2);
    CHECK(s.sprite(SkinSprite(0)) == nullptr && s.spriteIndex(SkinSprite(0)) == -1);
    CHECK(s.color(SkinColor(0), 1234) == 1234);
    DualScreenUI ui;
    UiConfig cfg;
    cfg.catalog = &demo::demoCatalog();
    cfg.skin = &s;
    CHECK(ui.initialize(cfg) && ui.originalStyle());
    demo::DemoGame game;
    game.reset();
    publishDemo(ui, game);
    for (int screen = 0; screen < 4; ++screen) {
        if (screen) ui.openMenu(UiScreen(screen));
        CHECK(skinOpsValid(ui.lowerScreen(), s) && skinOpsValid(ui.upperHud(), s));
    }
}

void originalViewsDrawOnlyFromTheSkin() {
    const std::vector<uint8_t> f = makeSkin();
    UiSkin s;
    CHECK(s.load(f.data(), f.size()) == SkinError::None);
    demo::DemoGame game;
    game.reset();
    for (HudLayout layout : {HudLayout::Classic, HudLayout::Adapted}) {
        DualScreenUI ui;
        UiConfig cfg;
        cfg.catalog = &demo::demoCatalog();
        cfg.skin = &s;
        cfg.hud_layout = layout;
        CHECK(ui.initialize(cfg));
        CHECK(ui.model().list_rows == original::kListRows && ui.model().popup_rows == original::kPopupRows);
        publishDemo(ui, game);
        ui.postMessage("Message", 2.0f);
        ui.postItemNotice(goods(2010), 1, 2.0f);
        Driver d(ui);
        const long news = g_news;
        for (int screen = 0; screen < 4; ++screen) {
            if (screen) ui.openMenu(UiScreen(screen));
            const UiDrawList& lower = ui.lowerScreen();
            CHECK(skinOpsValid(lower, s) && inside(lower, kBottomWidth, kBottomHeight));
            CHECK(countOp(lower, DrawOp::Sprite) > 0 && countOp(lower, DrawOp::SkinText) > 0);
            CHECK(hasSprite(lower, s.spriteIndex(SkinSprite::MenuBackdrop)));
        }
        // Popups: item commands and the equipment picker.
        ui.openMenu(UiScreen::Inventory);
        d.press(hid::kA);
        CHECK(ui.model().popup == PopupKind::ItemCommands);
        CHECK(skinOpsValid(ui.lowerScreen(), s) && inside(ui.lowerScreen(), kBottomWidth, kBottomHeight));
        CHECK(findHit(ui.lowerScreen(), HitKind::PopupBackground, 0) != nullptr);
        d.press(hid::kB);
        ui.openMenu(UiScreen::Equipment);
        d.press(hid::kA);
        CHECK(ui.model().popup == PopupKind::EquipPicker);
        CHECK(skinOpsValid(ui.lowerScreen(), s) && inside(ui.lowerScreen(), kBottomWidth, kBottomHeight));
        d.press(hid::kB);
        ui.closeMenu();
        const UiDrawList& hud = ui.upperHud();
        CHECK(skinOpsValid(hud, s) && inside(hud, kTopWidth, kTopHeight));
        CHECK(hasSprite(hud, s.spriteIndex(SkinSprite::HudHpFill)) && hasSprite(hud, s.spriteIndex(SkinSprite::BossBg)));
        CHECK(hasSprite(hud, s.spriteIndex(SkinSprite::HudLock)) && hasSprite(hud, s.spriteIndex(SkinSprite::MsgBox)));
        CHECK(hasSprite(hud, s.spriteIndex(SkinSprite::GetBg)));
        CHECK(hasSkinText(hud, "Asylum Demon") && hasSkinText(hud, "Message") && hasSkinText(hud, "Dungeon Cell Key"));
        // Notice icon: the original icon of goods 2010.
        CHECK(hasSprite(hud, s.iconSprite(uint8_t(ItemSpace::Goods), 2010, IconSize::Top)));
        // The original has no low-HP warning (docs/ORIGINAL_UI_ASSETS.md): nothing says "LOW".
        CHECK(!hasSkinText(hud, "LOW"));
        // Layout A puts the four slots on the upper screen, layout B on the lower dashboard.
        const bool classic = layout == HudLayout::Classic;
        CHECK(hasSprite(hud, s.spriteIndex(SkinSprite::SlotClusterT)) == classic);
        const UiDrawList& dash = ui.lowerScreen();
        // Adapted: a frame per hand instead of the four-slot cluster (4dffab0).
        CHECK(!hasSprite(dash, s.spriteIndex(SkinSprite::SlotClusterC)));
        CHECK(hasSprite(dash, s.spriteIndex(SkinSprite::SlotFrameLC)) == !classic && hasSprite(dash, s.spriteIndex(SkinSprite::SlotFrameRC)) == !classic);
        CHECK(g_news == news);  // no allocation while building any of it
        if (!classic) {
            // Each displayed quick slot selects its own item.
            const HitRegion* r = findHit(dash, HitKind::QuickSlot, 1);
            CHECK(r);
            if (!r) continue;
            const HitRegion* h = dash.hitTest(r->x + r->w / 2, r->y + r->h / 2);
            CHECK(h && h->kind == HitKind::QuickSlot && h->index == 1);
            d.tap(r->x + r->w / 2, r->y + r->h / 2);
            const UIAction a = ui.consumeAction();
            CHECK(a.type == UIActionType::SelectItem && a.slot == 1 && a.item == game.equipment().quick[1]);
        }
        for (int q = 0; q < kQuickSlotCount; ++q) CHECK(findHit(ui.lowerScreen(), HitKind::QuickSlot, q) != nullptr);
        for (int t = 0; t < kMenuTabCount; ++t) CHECK(findHit(ui.lowerScreen(), HitKind::OpenMenu, t) != nullptr);
    }
}

void genericViewsUnchanged() {
    // Without a skin nothing of the skin path is used, and the generic list sizes stay.
    DualScreenUI ui;
    UiConfig cfg;
    cfg.catalog = &demo::demoCatalog();
    CHECK(ui.initialize(cfg) && !ui.originalStyle() && ui.presentationSkin() == nullptr);
    CHECK(ui.model().list_rows == 7 && ui.model().popup_rows == 6);
    demo::DemoGame game;
    game.reset();
    publishDemo(ui, game);
    ui.postItemNotice(goods(2010), 2, 2.0f);
    CHECK(std::strstr(ui.model().message, "Dungeon Cell Key") && std::strstr(ui.model().message, "x2"));
    for (int screen = 0; screen < 4; ++screen) {
        if (screen) ui.openMenu(UiScreen(screen));
        CHECK(countOp(ui.lowerScreen(), DrawOp::Sprite) == 0 && countOp(ui.lowerScreen(), DrawOp::SkinText) == 0);
    }
    CHECK(countOp(ui.upperHud(), DrawOp::Sprite) == 0 && countOp(ui.upperHud(), DrawOp::SkinText) == 0);
    // An invalid skin keeps the generic views.
    UiSkin empty;
    ui.setPresentation(&empty, HudLayout::Adapted);
    CHECK(!ui.originalStyle() && ui.model().list_rows == 7);
}

void presentationSwitchKeepsSelection() {
    const std::vector<uint8_t> f = makeSkin();
    UiSkin s;
    CHECK(s.load(f.data(), f.size()) == SkinError::None);
    DualScreenUI ui;
    UiConfig cfg;
    cfg.catalog = &demo::demoCatalog();
    CHECK(ui.initialize(cfg));
    demo::DemoGame game;
    game.reset();
    publishDemo(ui, game);
    Driver d(ui);
    ui.openMenu(UiScreen::Inventory);
    for (int i = 0; i < 9; ++i) d.press(hid::kDDown);
    const int cursor = ui.model().inv_cursor;
    CHECK(cursor == 9);
    const ItemRef selected = ui.model().inv_selected;
    const uint32_t rev = ui.lowerRevision();
    const long news = g_news;
    ui.setPresentation(&s, HudLayout::Adapted);
    CHECK(g_news == news);
    CHECK(ui.originalStyle() && ui.model().hud_layout == HudLayout::Adapted && ui.lowerRevision() != rev);
    const UiModel& m = ui.model();
    CHECK(m.list_rows == original::kListRows && m.inv_cursor == cursor && m.inv_selected == selected);
    CHECK(m.inv_scroll <= cursor && cursor < m.inv_scroll + m.list_rows);
    CHECK(m.inv_scroll + m.list_rows <= m.filtered_count);
    // The equipment list too.
    ui.openMenu(UiScreen::Equipment);
    for (int i = 0; i < kEquipRows; ++i) d.press(hid::kDDown);
    CHECK(m.equip_scroll <= m.equip_cursor && m.equip_cursor < m.equip_scroll + m.list_rows);
    ui.setPresentation(nullptr, HudLayout::Classic);
    CHECK(!ui.originalStyle() && m.list_rows == 7);
    CHECK(m.equip_scroll <= m.equip_cursor && m.equip_cursor < m.equip_scroll + m.list_rows);
    CHECK(m.equip_scroll + m.list_rows <= kEquipRows);
    // Before initialize() and after shutdown() it is a no-op.
    DualScreenUI idle;
    idle.setPresentation(&s, HudLayout::Classic);
    CHECK(!idle.originalStyle() || !idle.initialized());
}

void originalTouchRegions() {
    const std::vector<uint8_t> f = makeSkin();
    UiSkin s;
    CHECK(s.load(f.data(), f.size()) == SkinError::None);
    DualScreenUI ui;
    UiConfig cfg;
    cfg.catalog = &demo::demoCatalog();
    cfg.skin = &s;
    CHECK(ui.initialize(cfg));
    demo::DemoGame game;
    game.reset();
    publishDemo(ui, game);
    Driver d(ui);
    CHECK(d.tapHit(HitKind::OpenMenu, 0) && ui.screen() == UiScreen::Inventory);
    // Tabs and close button sit in the header and do not overlap.
    const UiDrawList& lower = ui.lowerScreen();
    for (int t = 0; t < kMenuTabCount; ++t) {
        const HitRegion* a = findHit(lower, HitKind::Tab, t);
        CHECK(a && a->y + a->h <= 40);
        const HitRegion* b = findHit(lower, HitKind::Tab, t + 1);
        if (a && b) CHECK(a->x + a->w <= b->x);
    }
    CHECK(findHit(lower, HitKind::CloseMenu, 0) != nullptr);
    for (int c = 0; c < kInvFilterCount; ++c) CHECK(findHit(lower, HitKind::Category, c) != nullptr);
    // Category Key: one row (goods 2010).
    CHECK(d.tapHit(HitKind::Category, int(InvFilter::Key)) && ui.model().filter == InvFilter::Key);
    CHECK(ui.model().filtered_count == 1 && ui.model().inv_selected == goods(2010));
    CHECK(d.tapHit(HitKind::Category, int(InvFilter::All)) && ui.model().filtered_count > original::kListRows);
    // Rows: first tap selects, second opens the commands, a tap outside closes them.
    CHECK(d.tapHit(HitKind::ListRow, 2) && ui.model().inv_cursor == 2 && ui.model().popup == PopupKind::None);
    CHECK(d.tapHit(HitKind::ListRow, 2) && ui.model().popup == PopupKind::ItemCommands);
    CHECK(findHit(ui.lowerScreen(), HitKind::Command, 0) != nullptr);
    d.tap(4, 230);
    CHECK(ui.model().popup == PopupKind::None);
    // Scroll regions page the list.
    const int scroll = ui.model().inv_scroll;
    CHECK(d.tapHit(HitKind::ScrollDown, 0) && ui.model().inv_scroll > scroll);
    const int down = ui.model().inv_scroll;
    CHECK(d.tapHit(HitKind::ScrollUp, 0) && ui.model().inv_scroll < down);
    // Rows beyond the page are not touchable.
    CHECK(findHit(ui.lowerScreen(), HitKind::ListRow, ui.model().inv_scroll + original::kListRows) == nullptr);
    CHECK(d.tapHit(HitKind::Tab, 1) && ui.screen() == UiScreen::Equipment);
    // Row 0 is selected already: a tap on it opens the picker, which a tap outside closes.
    CHECK(d.tapHit(HitKind::EquipRow, 0) && ui.model().popup == PopupKind::EquipPicker);
    CHECK(d.tapHit(HitKind::PopupBackground, 0) && ui.model().popup == PopupKind::None);
    CHECK(d.tapHit(HitKind::EquipRow, 1) && ui.model().equip_cursor == 1 && ui.model().popup == PopupKind::None);
    CHECK(d.tapHit(HitKind::Tab, 2) && ui.screen() == UiScreen::Status);
    CHECK(d.tapHit(HitKind::CloseMenu, 0) && ui.screen() == UiScreen::Dashboard);
}

void skinTextClipsAndWraps() {
    const std::vector<uint8_t> f = makeSkin();
    UiSkin s;
    CHECK(s.load(f.data(), f.size()) == SkinError::None);
    DrawCmd cmds[32];
    char text[512];
    HitRegion hits[4];
    UiDrawList l;
    l.attach({cmds, 32, text, sizeof(text), hits, 4});
    // 10 characters, 50 px: fits at 50, is cut to "AAAAAAA.." (45 px) at 49.
    CHECK(l.skinText(s, SkinFont::Body, 0, 0, "AAAAAAAAAA", 1, 50) == 50);
    const int w = l.skinText(s, SkinFont::Body, 0, 0, "AAAAAAAAAA", 1, 49);
    CHECK(w <= 49 && std::strcmp(l.textAt(l.cmd(1).text), "AAAAAAA..") == 0);
    CHECK(l.cmd(1).w == w && l.cmd(1).h == 14 && l.cmd(1).scale == uint8_t(SkinFont::Body));
    CHECK(l.skinText(s, SkinFont::Body, 0, 0, "AAAA", 1, 9) == 0);  // not even ".." fits
    CHECK(l.skinText(s, SkinFont::Body, 0, 0, "", 1) == 0 && l.skinText(s, SkinFont::Body, 0, 0, nullptr, 1) == 0);
    const uint32_t n = l.count();
    CHECK(l.skinTextRight(s, SkinFont::Small, 100, 0, "ABCD", 1) == 20 && l.cmd(n).x == 80);
    CHECK(l.skinTextCentered(s, SkinFont::Small, 0, 100, 0, "ABCD", 1) == 20 && l.cmd(n + 1).x == 40);
    UiSkin none;
    CHECK(l.skinText(none, SkinFont::Body, 0, 0, "A", 1) == 0);
    l.sprite(0, 0, 4, 4, -1, 1);  // a missing sprite draws nothing
    l.sprite(0, 0, 0, 4, 3, 1);
    CHECK(countOp(l, DrawOp::Sprite) == 0);
    // Wrapping: every line within the width; the last one leaves room for "..".
    const char* para = "Opens the starting cell door. A very long description that cannot fit in two lines at all.";
    const char* starts[3];
    int lengths[3];
    bool more = false;
    const int lines = wrapSkinText(s, SkinFont::Small, para, 100, 2, starts, lengths, &more);
    CHECK(lines == 2 && more);
    for (int i = 0; i < lines; ++i) CHECK(s.textWidth(SkinFont::Small, starts[i], lengths[i]) <= 100);
    CHECK(s.textWidth(SkinFont::Small, starts[1], lengths[1]) + s.textWidth(SkinFont::Small, "..") <= 100);
    CHECK(starts[0] == para && starts[0][lengths[0]] == ' ');  // broken at a space
    CHECK(wrapSkinText(s, SkinFont::Small, "Short", 100, 2, starts, lengths, &more) == 1 && !more);
    CHECK(wrapSkinText(s, SkinFont::Small, "One\nTwo", 100, 2, starts, lengths, &more) == 2 && lengths[0] == 3);
    // A word longer than a line is cut.
    CHECK(wrapSkinText(s, SkinFont::Small, "AAAAAAAAAAAAAAAAAAAAAAAAA", 50, 3, starts, lengths, &more) == 3);
    CHECK(lengths[0] == 10);
    CHECK(wrapSkinText(s, SkinFont::Small, para, 0, 2, starts, lengths, &more) == 0);
    // Overflow of a small list is reported, never written past.
    DrawCmd few[2];
    char small_text[8];
    UiDrawList tiny;
    tiny.attach({few, 2, small_text, sizeof(small_text), hits, 1});
    tiny.skinText(s, SkinFont::Body, 0, 0, "ABCDEFGHIJKL", 1);
    CHECK(tiny.overflowed() && tiny.count() == 0);
}

void noticeExpires() {
    const std::vector<uint8_t> f = makeSkin();
    UiSkin s;
    CHECK(s.load(f.data(), f.size()) == SkinError::None);
    DualScreenUI ui;
    UiConfig cfg;
    cfg.skin = &s;
    CHECK(ui.initialize(cfg));  // the game's catalog
    const int bg = s.spriteIndex(SkinSprite::GetBg);
    ui.postItemNotice(goods(2010), 1, 1.0f);
    CHECK(hasSprite(ui.upperHud(), bg) && hasSkinText(ui.upperHud(), "Dungeon Cell Key"));
    Driver d(ui);
    for (int i = 0; i < 20; ++i) d.frame(0, 0);  // 0.67 s
    CHECK(hasSprite(ui.upperHud(), bg));
    for (int i = 0; i < 20; ++i) d.frame(0, 0);
    CHECK(!hasSprite(ui.upperHud(), bg));
    ui.postItemNotice(ItemRef(), 1, 1.0f);
    ui.postItemNotice(goods(2010), 0, 1.0f);
    ui.postItemNotice(goods(2010), 1, 0.0f);
    CHECK(!hasSprite(ui.upperHud(), bg));
    DualScreenUI idle;
    idle.postItemNotice(goods(2010), 1, 1.0f);  // before initialize(): ignored
    CHECK(idle.model().notice_time == 0);
}

void weaponModelIcon() {
    CHECK(currentGameEquipment("WP_A_0204").slots[int(EquipSlot::RightHand1)].weapon_model == 204);
    CHECK(currentGameEquipment("WP_A_0204").slots[int(EquipSlot::RightHand1)].label[0] != 0);
    CHECK(currentGameEquipment("WP_A_204").slots[int(EquipSlot::RightHand1)].weapon_model == 0);
    CHECK(currentGameEquipment("WP_A_02045").slots[int(EquipSlot::RightHand1)].weapon_model == 0);
    CHECK(currentGameEquipment("WP_A_02a4").slots[int(EquipSlot::RightHand1)].weapon_model == 0);
    CHECK(currentGameEquipment("WP_B_0204").slots[int(EquipSlot::RightHand1)].weapon_model == 0);
    CHECK(currentGameEquipment(nullptr).slots[int(EquipSlot::RightHand1)].weapon_model == 0);
    const std::vector<uint8_t> f = makeSkin();
    UiSkin s;
    CHECK(s.load(f.data(), f.size()) == SkinError::None);
    DualScreenUI ui;
    UiConfig cfg;
    cfg.skin = &s;
    CHECK(ui.initialize(cfg));
    ui.setEquipment(currentGameEquipment("WP_A_0204"));
    CHECK(ui.model().equipment.slots[int(EquipSlot::RightHand1)].weapon_model == 204);
    CHECK(hasSprite(ui.upperHud(), s.iconSprite(kIconSpaceWeaponModel, 204, IconSize::Top)));
    ui.setPresentation(&s, HudLayout::Adapted);
    // Adapted's hand row draws items only (4dffab0); the game itself always knows the item (equipmentFromProgression).
    CHECK(!hasSprite(ui.lowerScreen(), s.iconSprite(kIconSpaceWeaponModel, 204, IconSize::Cluster)) && hasSprite(ui.lowerScreen(), s.spriteIndex(SkinSprite::SlotFrameRC)));
    // Another model has no icon in the skin: the slot shows the empty plate.
    ui.setEquipment(currentGameEquipment("WP_A_0300"));
    CHECK(!hasSprite(ui.lowerScreen(), s.iconSprite(kIconSpaceWeaponModel, 204, IconSize::Cluster)));
}

void initShutdownWithSkin() {
    const std::vector<uint8_t> f = makeSkin();
    UiSkin s;
    CHECK(s.load(f.data(), f.size()) == SkinError::None);
    UiConfig cfg;
    cfg.skin = &s;
    cfg.hud_layout = HudLayout::Adapted;
    CountingAllocator a;
    const UiAllocator api = a.api();
    DualScreenUI ui;
    for (int i = 0; i < 4; ++i) {
        CHECK(ui.initialize(cfg, &api) && ui.originalStyle() && ui.model().hud_layout == HudLayout::Adapted);
        CHECK(countOp(ui.lowerScreen(), DrawOp::Sprite) > 0);
        ui.shutdown();
        ui.shutdown();
        CHECK(!ui.initialized() && a.allocs == a.frees);
    }
    a.fail_after = a.allocs;
    CHECK(!ui.initialize(cfg, &api) && !ui.initialized());
    CHECK(a.allocs == a.frees);
}

// Command widths use advances; the last glyph's ink can overhang its advance.
// Check actual glyph rectangles against the physical screen as well.
bool glyphInkInside(const UiDrawList& list, const UiSkin& skin, int width, int height) {
    for (uint32_t i = 0; i < list.count(); ++i) {
        const DrawCmd& c = list.cmd(i);
        if (c.op != DrawOp::SkinText) continue;
        const char* text = list.textAt(c.text);
        if (std::strlen(text) != c.len) return false;
        uint32_t pen16 = 0;
        for (uint16_t k = 0; k < c.len; ++k) {
            const SkinGlyph* g = skin.glyph(SkinFont(c.scale), uint8_t(text[k]));
            if (!g) return false;
            const int x = c.x + int((pen16 + 8) >> 4) + g->left;
            if (g->w && g->h && (x < 0 || c.y < 0 || x + g->w > width || c.y + g->h > height)) {
                fprintf(stderr, "glyph '%c' in '%s' at %d,%d %ux%u outside %dx%d\n",
                        text[k], text, x, c.y, g->w, g->h, width, height);
                return false;
            }
            pen16 += g->advance16;
        }
    }
    return true;
}

bool confirmationOccludesRows(const UiDrawList& list, const UiSkin& skin) {
    for (uint32_t i = 1; i < list.count(); ++i) {
        const DrawCmd& box = list.cmd(i);
        if (box.op != DrawOp::Sprite || box.icon != skin.spriteIndex(SkinSprite::MsgBox)) continue;
        const DrawCmd& backing = list.cmd(i - 1);
        return backing.op == DrawOp::Rect && (backing.color >> 24) == 255 &&
            backing.x <= box.x && backing.y <= box.y &&
            backing.x + backing.w >= box.x + box.w && backing.y + backing.h >= box.y + box.h;
    }
    return false;
}

void levelingPhysicalLayout(const UiSkin& skin) {
    for (bool extremes : {false, true}) {
        DualScreenUI ui;
        UiConfig cfg;
        cfg.skin = &skin;
        CHECK(ui.initialize(cfg));
        LevelUpSnapshot d{};
        d.active = d.affordable = true;
        d.level = extremes ? 710 : 18;
        d.next_level = extremes ? 711 : 18;
        d.souls = extremes ? 999999999 : 35067;
        d.cost = extremes ? 8809590 : 0;
        d.hp = d.next_hp = extremes ? 1900 : 682;
        d.stamina = d.next_stamina = extremes ? 160 : 115;
        d.load = d.next_load = extremes ? 139 : 62;
        d.attack = d.next_attack = extremes ? 9999 : 89;
        d.defense = d.next_defense = extremes ? 999 : 37;
        d.roll = d.next_roll = extremes ? 4 : 2;
        for (unsigned i = 0; i < 8; ++i) d.base[i] = d.pending[i] = extremes ? 99 : 15;
        Driver input(ui);
        const long news = g_news;
        // Reopen from the same snapshot, as after reload or cancel.
        for (unsigned reopen = 0; reopen < 2; ++reopen) {
            ui.setLevelUp(d);
            for (unsigned row = 0; row < 9; ++row) {
                const auto& list = ui.lowerScreen();
                CHECK(inside(list, kBottomWidth, kBottomHeight));
                CHECK(glyphInkInside(list, skin, kBottomWidth, kBottomHeight));
                CHECK(hasSkinText(list, extremes ? "Souls 999999999  Cost 8809590" : "Souls 35067  Cost 0"));
                CHECK(hasSkinText(list, extremes ? "Remaining 991190409" : "Remaining 35067"));
                const auto revision = ui.lowerRevision();
                ui.lowerScreen();
                CHECK(ui.lowerRevision() == revision && !list.overflowed() && list.hitCount() == 0);
                input.press(hid::kDDown);
            }
            if (extremes) {
                input.press(hid::kA);
                CHECK(ui.model().level_confirm && !ui.model().level_yes);
                CHECK(glyphInkInside(ui.lowerScreen(), skin, kBottomWidth, kBottomHeight));
                CHECK(confirmationOccludesRows(ui.lowerScreen(), skin));
                input.press(hid::kB);
            }
            ui.setLevelUp({});
        }
        CHECK(g_news == news);
    }
}

// Exact purchase confirmation at the real 320x240 skin size, including wrapped
// source names and alpha warnings. Transactions are not changed by this layout.
void merchantConfirmation(const UiSkin& skin) {
    const char* path=std::getenv("DS_MERCHANT_DIALOGUE");CHECK(path && path[0]);if(!path)return;
    ds::gameplay::OscarDialogueBank bank;CHECK(bank.loadFile(path));
    auto compact=[](const std::string& text){std::string out;for(char c:text)if(c!=' ' && c!='\n' && c!='\r')out+=c;return out;};
    const char* warnings[]={"Use is not supported in this alpha.","Equip is not supported in this alpha."};
    for(unsigned i=0;i<23;++i)for(const char* warning:warnings) {
        const auto* line=i<21?bank.line(1000,uint16_t(i)):nullptr;
        if(i<21)CHECK(line);
        const char* name=line?line->text:i==21?"A deliberately long source item name that wraps across multiple lines":"Transient Curse";
        DialogueSnapshot d;d.active=d.vertical_choices=true;d.choice_count=2;
        std::snprintf(d.speaker,sizeof(d.speaker),"Undead Female Merchant");
        std::snprintf(d.text,sizeof(d.text),"%s\nPrice: 999999 souls\nStock: Unlimited\nCarried souls: 4294967295\n%s",name,warning);
        std::strcpy(d.choices[0],"Buy one");std::strcpy(d.choices[1],"Back");
        DualScreenUI ui;UiConfig cfg;cfg.skin=&skin;cfg.hud_layout=HudLayout::Adapted;CHECK(ui.initialize(cfg));ui.setDialogue(d);
        const auto& draw=ui.lowerScreen();CHECK(!draw.overflowed());CHECK(inside(draw,320,240));CHECK(glyphInkInside(draw,skin,320,240));
        std::string body;
        for(uint32_t c=0;c<draw.count();++c) {
            const auto& cmd=draw.cmd(c);
            if(cmd.op==DrawOp::SkinText && cmd.scale==uint8_t(SkinFont::Body)) {
                CHECK(cmd.y>=38 && cmd.y+15<=168);
                body.append(draw.textAt(cmd.text),cmd.len);
            }
        }
        CHECK(compact(body)==compact(d.text)); // includes every warning glyph, no ellipsis
        CHECK(draw.hitCount()==2);
        for(unsigned j=0;j<2;++j){const auto* h=findHit(draw,HitKind::DialogueAction,j);CHECK(h && h->y>=168 && h->y+h->h<=224 && h->w>=280);}
        CHECK(hasSkinText(draw,"Buy one") && hasSkinText(draw,"Back"));
    }
}

void realSkin() {
    const char* path = std::getenv("DS_UI_SKIN");
    if (!path || !path[0]) {
        printf("real skin: skipped (set DS_UI_SKIN=<ui_original.dsu>)\n");
        return;
    }
    UiSkin s;
    const SkinError e = s.loadFile(path);
    printf("real skin %s: %s, %u bytes, %u pages, %u sprites, missing %u/%u/%u\n", path, skinErrorName(e),
           s.fileBytes(), s.pageCount(), s.spriteCount(), s.missingSprites(), s.missingPlaces(), s.missingColors());
    CHECK(e == SkinError::None);
    if (e != SkinError::None) return;
    CHECK(s.missingSprites() == 0 && s.missingPlaces() == 0 && s.missingColors() == 0);
    levelingPhysicalLayout(s);
    merchantConfirmation(s);
    for (IconSize size : {IconSize::Top, IconSize::List, IconSize::Cluster})
        CHECK(s.iconSprite(uint8_t(ItemSpace::Goods), 2010, size) >= 0);
    CHECK(s.iconSprite(kIconSpaceWeaponModel, 204, IconSize::Top) >= 0);
    CHECK(s.iconSprite(kIconSpaceWeaponModel, 204, IconSize::Cluster) >= 0);
    for (char c = 32; c < 127; ++c) CHECK(s.glyph(SkinFont::Body, uint8_t(c)) != nullptr);
    for (HudLayout layout : {HudLayout::Classic, HudLayout::Adapted}) {
        DualScreenUI ui;
        UiConfig cfg;
        cfg.catalog = &demo::demoCatalog();
        cfg.skin = &s;
        cfg.hud_layout = layout;
        CHECK(ui.initialize(cfg));
        demo::DemoGame game;
        game.reset();
        publishDemo(ui, game);
        ui.postMessage("Equipped Demo Sword", 2.0f);
        ui.postItemNotice(goods(2010), 1, 2.0f);
        for (int screen = 0; screen < 4; ++screen) {
            if (screen) ui.openMenu(UiScreen(screen));
            CHECK(skinOpsValid(ui.lowerScreen(), s) && inside(ui.lowerScreen(), kBottomWidth, kBottomHeight));
        }
        ui.closeMenu();
        CHECK(skinOpsValid(ui.upperHud(), s) && inside(ui.upperHud(), kTopWidth, kTopHeight));
        // The notice background ends above the place menu.drb gives the boss name.
        SkinRect boss_name;
        CHECK(s.place(SkinPlace::BossName, &boss_name));
        const int get_bg = s.spriteIndex(SkinSprite::GetBg);
        CHECK(hasSprite(ui.upperHud(), get_bg));
        for (uint32_t i = 0; i < ui.upperHud().count(); ++i) {
            const DrawCmd& c = ui.upperHud().cmd(i);
            if (c.op == DrawOp::Sprite && c.icon == get_bg) CHECK(c.y + c.h <= boss_name.y);
        }
        // The game's own case: the catalog of the game, the weapon by model only.
        DualScreenUI game_ui;
        UiConfig gcfg;
        gcfg.skin = &s;
        gcfg.hud_layout = layout;
        CHECK(game_ui.initialize(gcfg));
        game_ui.setEquipment(currentGameEquipment("WP_A_0204"));
        InventorySnapshot inv;
        inv.entries[inv.count++] = {goods(2010), 1};
        game_ui.setInventory(inv);
        CHECK(skinOpsValid(game_ui.upperHud(), s) && skinOpsValid(game_ui.lowerScreen(), s));
        const int icon = s.iconSprite(kIconSpaceWeaponModel, 204,
                                      layout == HudLayout::Classic ? IconSize::Top : IconSize::Cluster);
        if (layout == HudLayout::Classic) CHECK(hasSprite(game_ui.upperHud(), icon));
        // Sweep (triage): every gauge length, every ailment picture, both boss bars and all five screens stay on the display.
        for (int32_t hp : {1, 2, 5, 50, 100, 594, 1300, 1900, 2600, 99999}) for (int32_t st : {1, 80, 91, 160, 161, 400}) for (int32_t part : {0, 1, 2}) {
            HudState hud;hud.hp = {hp * part / 2, hp, true};hud.stamina = {st * part / 2, st, true};
            setBossBar(&hud, true, "Bell Gargoyle", 300, 500);hud.boss2_visible = true;std::snprintf(hud.boss2_name, sizeof(hud.boss2_name), "Bell Gargoyle");hud.boss2_hp = 10;hud.boss2_hp_max = 20;
            PlayerStatusSnapshot status;status.ailment_buildup = {part * 50, 100, true};status.ailment_kind = uint8_t(part);status.ailments_active = uint8_t(part * 5);status.humanity = {99, 99, true};status.souls = {999999999, 0, true};
            game_ui.setHud(hud);game_ui.setPlayerStatus(status);
            CHECK(skinOpsValid(game_ui.upperHud(), s) && inside(game_ui.upperHud(), kTopWidth, kTopHeight));
        }
        for (int screen = 1; screen <= kMenuTabCount; ++screen) {
            game_ui.openMenu(UiScreen(screen));
            CHECK(inside(game_ui.lowerScreen(), kBottomWidth, kBottomHeight) && !game_ui.lowerScreen().overflowed());
        }
        game_ui.closeMenu();
        // Physical M4 regression: souls were saved and awarded, but Adapted hid their HUD plate.
        // Exercise the real gameplay adapter, both layouts, and invalidation after each change.
        PlayerVitals vitals;
        for (uint32_t count : {0u, 20u, 123u}) {
            vitals.souls = count;
            game_ui.setPlayerStatus(playerStatus(vitals));
            char text[16];
            std::snprintf(text, sizeof(text), "%u", count);
            CHECK(hasSprite(game_ui.upperHud(), s.spriteIndex(SkinSprite::SoulsPlate)));
            CHECK(hasSkinText(game_ui.upperHud(), text));
            CHECK(inside(game_ui.upperHud(), kTopWidth, kTopHeight));
        }
    }
    if(const char* merchant=std::getenv("DS_MERCHANT_DIALOGUE")) {
        ds::gameplay::OscarDialogueBank bank;CHECK(bank.loadFile(merchant));
        DialogueSnapshot dialogue;dialogue.active=true;dialogue.vertical_choices=true;
        std::snprintf(dialogue.speaker,sizeof(dialogue.speaker),"Undead Female Merchant");
        std::snprintf(dialogue.text,sizeof(dialogue.text),"Souls: 999999999\nL/R: page 7/7    B: Back");
        for(unsigned page=0;page<7;++page) {
            dialogue.choice_count=3;
            for(unsigned i=0;i<3;++i) {
                const auto* name=bank.line(1000,uint16_t(page*3+i));CHECK(name!=nullptr);
                const auto& item=ds::gameplay::firelink_encounter::kShop[page*3+i];
                if(name)std::snprintf(dialogue.choices[i],sizeof(dialogue.choices[i]),"%.25s %lu",name->text,(unsigned long)item.price);
            }
            DualScreenUI preview;UiConfig config;config.skin=&s;CHECK(preview.initialize(config));
            preview.setDialogue(dialogue);const auto& draw=preview.lowerScreen();
            CHECK(draw.hitCount()==dialogue.choice_count); // no hidden dashboard buttons
            CHECK(!draw.overflowed());CHECK(inside(draw,kBottomWidth,kBottomHeight));
            CHECK(glyphInkInside(draw,s,kBottomWidth,kBottomHeight));
            for(unsigned i=0;i<3;++i){const auto* hit=findHit(draw,HitKind::DialogueAction,i);CHECK(hit&&hit->w>=280&&hit->h>=24);}
            DualScreenUI fallback;UiConfig plain;CHECK(fallback.initialize(plain));fallback.setDialogue(dialogue);
            CHECK(inside(fallback.lowerScreen(),kBottomWidth,kBottomHeight));
        }
    } else std::printf("Merchant source text/layout skipped: DS_MERCHANT_DIALOGUE not set\n");
    CHECK(s.releasePageData() && !s.hasPageData() && s.missingSprites() == 0);
}

}  // namespace


// The control line names the buttons of what the hands hold: a bow is drawn and aimed, a crossbow fires from its own hand.
void launcherControls() {
    using gameplay::EquipmentSlot;
    constexpr uint32_t kSword=202000,kShield=1452000,kBow=1201000,kCrossbow=1250000;
    const std::vector<uint8_t> f = makeSkin();
    UiSkin s;
    CHECK(s.load(f.data(), f.size()) == SkinError::None);
    DualScreenUI ui;
    UiConfig cfg;
    cfg.catalog = &gameItemCatalog();
    cfg.skin = &s;
    CHECK(ui.initialize(cfg));
    const auto controls = [&](uint32_t right, uint32_t left, const char* line, bool two_hands = false) {
        gameplay::ProgressionState p;
        p.newGame();
        CHECK(p.initializeKnightEquipment());
        for (uint32_t id : {kBow, kCrossbow, 2000000u, 2100000u})
            CHECK(p.add(gameplay::inventoryKey(gameplay::ItemKind::Weapon, id), 2));
        CHECK(p.equip(EquipmentSlot::RightHand1, right) && (!left || p.equip(EquipmentSlot::LeftHand1, left)));
        EquipmentSnapshot e = equipmentFromProgression(p);
        e.two_hands = two_hands;
        ui.setEquipment(e);
        const bool shown = hasSkinText(ui.lowerScreen(), line);
        CHECK(shown);
        if (!shown) std::printf("  right=%u left=%u two hands=%d: no \"%s\"\n", unsigned(right), unsigned(left), int(two_hands), line);
    };
    controls(kSword, kShield, "R/Y attack   L guard   A evade");
    controls(kBow, kShield, "R draw/release - L aim - Y arrows");
    controls(kCrossbow, kShield, "R shoot   L guard   Y bolts");
    controls(kSword, kCrossbow, "R/Y attack   L shoot   A evade");
    controls(kCrossbow, kCrossbow, "R/L shoot   Y bolts   A evade");
    // Both hands on the right weapon: a sword guards on L whatever the left slot holds, a crossbow fires on either button.
    // The hand mode alone changes the line.
    controls(kSword, kCrossbow, "R/Y attack   L guard   A evade", true);
    controls(kSword, kCrossbow, "R/Y attack   L shoot   A evade");
    controls(kCrossbow, kShield, "R shoot   L guard   Y bolts");
    controls(kCrossbow, kShield, "R/L shoot   Y bolts   A evade", true);
    controls(kCrossbow, kCrossbow, "R/L shoot   Y bolts   A evade", true);
}

// Task 10: both original layouts have a hit area per hand. Adapted: the lower-screen hand frames
// themselves; Classic (hand frames on the upper screen): two buttons of their own on the dashboard.
// A tap asks for the other slot of that hand; an empty other slot is refused.
void handSwapBothLayouts() {
    const std::vector<uint8_t> f = makeSkin();
    UiSkin s;
    CHECK(s.load(f.data(), f.size()) == SkinError::None);
    for (HudLayout layout : {HudLayout::Classic, HudLayout::Adapted}) {
        DualScreenUI ui;
        UiConfig cfg;
        cfg.catalog = &demo::demoCatalog();
        cfg.skin = &s;
        cfg.hud_layout = layout;
        CHECK(ui.initialize(cfg));
        demo::DemoGame game;
        game.reset();
        publishDemo(ui, game);
        EquipmentSnapshot e = game.equipment();
        e.slots[int(EquipSlot::RightHand2)] = EquipSlotState();
        e.slots[int(EquipSlot::RightHand2)].supported = true;
        e.slots[int(EquipSlot::RightHand2)].item = {ItemSpace::Weapon, 9000300};  // Demo Club
        e.slots[int(EquipSlot::LeftHand2)].item = ItemRef();
        ui.setEquipment(e);
        PlayerStatusSnapshot st;
        st.activity = PlayerActivity::Idle;
        ui.setPlayerStatus(st);
        Driver d(ui);
        const UiDrawList& dash = ui.lowerScreen();
        CHECK(skinOpsValid(dash, s) && inside(dash, kBottomWidth, kBottomHeight));
        const HitRegion* r = findHit(dash, HitKind::SwapHand, 0);
        const HitRegion* l = findHit(dash, HitKind::SwapHand, 1);
        CHECK(r && l);
        if (!r || !l) continue;
        // One hit test per touch finds the button at its centre: nothing drawn later covers it.
        CHECK(dash.hitTest(r->x + r->w / 2, r->y + r->h / 2) == r && dash.hitTest(l->x + l->w / 2, l->y + l->h / 2) == l);
        CHECK(r->x + r->w <= kBottomWidth && l->x + l->w <= kBottomWidth && r->y + r->h <= kBottomHeight);
        CHECK(l->x + l->w <= r->x);  // left hand on the left, as the original cluster
        for (int q = 0; q < kQuickSlotCount; ++q)
            if (const HitRegion* h = findHit(dash, HitKind::QuickSlot, q))
                CHECK(h->y >= r->y + r->h || h->y + h->h <= r->y || h->x >= r->x + r->w || h->x + h->w <= r->x);
        if (layout == HudLayout::Adapted) {
            // The existing hand frames (SlotFrameLC/RC at 12/78, 34, 54 x 66).
            CHECK(l->x == 12 && l->y == 34 && l->w == 54 && l->h == 66);
            CHECK(r->x == 78 && r->y == 34 && r->w == 54 && r->h == 66);
        }
        e.can_two_hand = true;
        ui.setEquipment(e);
        const HitRegion* g = findHit(ui.lowerScreen(), HitKind::SwapHand, 3);
        CHECK(g && g->x + g->w <= kBottomWidth && g->w >= 48 && g->h >= 24 && hasSkinText(ui.lowerScreen(), "Two hands"));
        for (uint32_t i = 0; g && i < ui.lowerScreen().hitCount(); ++i) {
            const HitRegion& h = ui.lowerScreen().hitAt(i);
            CHECK(&h == g || h.x >= g->x + g->w || h.x + h.w <= g->x || h.y >= g->y + g->h || h.y + h.h <= g->y);
        }
        ui.setControls(0, true);
        CHECK(hasSkinText(ui.lowerScreen(), "X lock-on  Y use  D-pad: item, spell, hands"));
        ui.setControls(0, false);
        const uint32_t ignored = ui.stats().touches_ignored;
        CHECK(d.tapHit(HitKind::SwapHand, 0));
        UIAction a = ui.consumeAction();
        CHECK(a.type == UIActionType::ActivateHandSlot && a.slot == uint8_t(EquipSlot::RightHand2) && !a.item.valid());
        CHECK(d.tapHit(HitKind::SwapHand, 1));  // LH2 empty
        CHECK(ui.consumeAction().type == UIActionType::None && ui.stats().touches_ignored == ignored + 1);
        e.slots[int(EquipSlot::LeftHand2)].item = {ItemSpace::Weapon, 9000100};  // Demo Sword
        e.active_right = 1;
        ui.setEquipment(e);
        CHECK(skinOpsValid(ui.lowerScreen(), s) && inside(ui.lowerScreen(), kBottomWidth, kBottomHeight));
        CHECK(d.tapHit(HitKind::SwapHand, 1));
        a = ui.consumeAction();
        CHECK(a.type == UIActionType::ActivateHandSlot && a.slot == uint8_t(EquipSlot::LeftHand2));
        CHECK(d.tapHit(HitKind::SwapHand, 0));
        a = ui.consumeAction();
        CHECK(a.type == UIActionType::ActivateHandSlot && a.slot == uint8_t(EquipSlot::RightHand1));
        // Menu open: the buttons are not on the lower screen.
        ui.openMenu(UiScreen::Status);
        CHECK(findHit(ui.lowerScreen(), HitKind::SwapHand, 0) == nullptr);
    }
}

int main(int argc,char** argv) {
    if(argc==2 && !std::strcmp(argv[1],"--merchant-confirmation")) {
        UiSkin skin;const char* path=std::getenv("DS_UI_SKIN");CHECK(path);
        if(path)CHECK(skin.loadFile(path)==SkinError::None);
        if(skin.valid())merchantConfirmation(skin);
        std::printf("merchant confirmation: %d checks, %d failures\n",checks,failures);
        return failures?1:0;
    }
    skinParsesValidFile();
    skinRejectsBadFiles();
    skinFileLifetime();
    skinMissingNamesFallBack();
    originalViewsDrawOnlyFromTheSkin();
    genericViewsUnchanged();
    presentationSwitchKeepsSelection();
    originalTouchRegions();
    handSwapBothLayouts();
    launcherControls();
    skinTextClipsAndWraps();
    noticeExpires();
    weaponModelIcon();
    initShutdownWithSkin();
    realSkin();
    printf("ui skin tests: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
