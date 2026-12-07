// The original-UI skin (`ui_original.dsu`, DSU1): sprites cut from the game's menu textures, item
// icons, the menu font's glyphs, placements and colours from menu.drb. Built on the PC by
// tools/asset_converter/dsconv/ui/ui_convert.py from the player's own game files; never bundled.
//
// UiSkin only parses and validates; it keeps pointers into the file data and allocates nothing
// (loadFile() makes the one allocation for the file buffer). Everything is looked up by name once at
// load: a name the file does not have is reported as missing and the views draw their fallback for
// it. Platform independent (host-tested); the 3DS renderer uploads the pages (UiRenderer3ds::setSkin).
#pragma once

#include <cstddef>
#include <cstdint>

#include "ui_types.h"

namespace ds::ui {

struct UiAllocator;

// X(enum name, file name). The names are the manifest ids (tools/asset_converter/dsconv/ui/
// ui_asset_manifest.json); tests/converter/test_ui_skin.py checks that every one is there.
#define DS_UI_SKIN_SPRITES(X)                                                                          \
    X(HudBarBg, "hud.bar_bg") X(HudBarStart, "hud.bar_start") X(HudBarFrame, "hud.bar_frame")          \
    X(HudBarEnd, "hud.bar_end") X(HudBarTrail, "hud.bar_trail") X(HudHpFill, "hud.hp_fill")            \
    X(HudStFill, "hud.st_fill") X(HudLock, "hud.lock")                                                 \
    X(BossBg, "boss.bg") X(BossFrameL, "boss.frame_l") X(BossFrameC, "boss.frame_c")                   \
    X(BossFrameR, "boss.frame_r") X(SoulsPlate, "souls.plate") X(SoulsLine, "souls.line")              \
    X(MsgBox, "msg.box") X(GetBg, "get.bg") X(GetFrame, "get.frame")                                   \
    X(SlotClusterT, "slot.cluster.t") X(SlotFrameMagicT, "slot.frame_mg.t") X(SlotFrameLT, "slot.frame_l.t") \
    X(SlotFrameRT, "slot.frame_r.t") X(SlotFrameItemT, "slot.frame_it.t") X(SlotPlateT, "slot.plate.t") \
    X(SlotEmptyT, "slot.empty.t") X(SlotLightT, "slot.light.t") X(SlotNumberT, "slot.number.t")        \
    X(SlotClusterC, "slot.cluster.c") X(SlotFrameMagicC, "slot.frame_mg.c") X(SlotFrameLC, "slot.frame_l.c") \
    X(SlotFrameRC, "slot.frame_r.c") X(SlotFrameItemC, "slot.frame_it.c") X(SlotPlateC, "slot.plate.c") \
    X(SlotEmptyC, "slot.empty.c") X(SlotLightC, "slot.light.c") X(SlotNumberC, "slot.number.c")        \
    X(MenuBackdrop, "menu.backdrop") X(MenuTitleLine, "menu.title_line") X(MenuTitleLine2, "menu.title_line2") \
    X(MenuEmblemItems, "menu.emblem_items") X(MenuEmblemEquip, "menu.emblem_equip")                   \
    X(MenuEmblemStatus, "menu.emblem_status") X(MenuTabItemsOn, "menu.tab_items_on")                   \
    X(MenuTabEquipOn, "menu.tab_equip_on") X(MenuTabStatusOn, "menu.tab_status_on")                    \
    X(MenuTabItems, "menu.tab_items") X(MenuTabEquip, "menu.tab_equip") X(MenuTabStatus, "menu.tab_status") \
    X(MenuBigItems, "menu.big_items") X(MenuBigEquip, "menu.big_equip") X(MenuBigStatus, "menu.big_status") \
    X(MenuArrow, "menu.arrow") X(MenuArrowBack, "menu.arrow_back") X(MenuArrowUp, "menu.arrow_up")     \
    X(MenuArrowDown, "menu.arrow_down") X(MenuCursorRow, "menu.cursor_row")                            \
    X(MenuCursorIcon, "menu.cursor_icon") X(MenuItemButton, "menu.item_button")                        \
    X(MenuListLine, "menu.list_line") X(MenuScrollbar, "menu.scrollbar") X(MenuIconFrame, "menu.icon_frame") \
    X(MenuTabCursor, "menu.tab_cursor") X(MenuTabBlackout, "menu.tab_blackout")                        \
    X(MenuCatConsumable, "menu.cat_consumable") X(MenuCatMaterial, "menu.cat_material")                \
    X(MenuCatKey, "menu.cat_key") X(MenuCatWeapon, "menu.cat_weapon") X(MenuCatArmor, "menu.cat_armor") \
    X(MenuCatRing, "menu.cat_ring") X(MenuPopupBg, "menu.popup_bg") X(MenuHintBox, "menu.hint_box")    \
    X(DeathBanner, "death.banner") X(SacrificeBanner, "death.sacrifice") X(UtilWhite, "util.white") \
    X(StatusFill, "status.fill") X(StatusFrame, "status.frame") X(StatusStart, "status.start") X(StatusEnd, "status.end")

#define DS_UI_SKIN_PLACES(X)                                                                           \
    X(HudBarBgHp, "hud.bar_bg_hp") X(HudBarBgSt, "hud.bar_bg_st") X(HudBarStart, "hud.bar_start")      \
    X(HudHpPlate, "hud.hp_plate") X(HudHpFrame, "hud.hp_frame") X(HudHpEnd, "hud.hp_end")              \
    X(HudStPlate, "hud.st_plate") X(HudStFrame, "hud.st_frame") X(HudStEnd, "hud.st_end")              \
    X(HudLock, "hud.lock") X(HudSoulsPlate, "hud.souls_plate") X(HudSoulsLine, "hud.souls_line")       \
    X(HudSoulsText, "hud.souls_text") X(HudItemName, "hud.item_name")                                  \
    X(BossBar, "boss.bar") X(BossFrameL, "boss.frame_l") X(BossFrameC, "boss.frame_c")                 \
    X(BossFrameR, "boss.frame_r") X(BossName, "boss.name") X(MsgBox, "msg.box") X(MsgText, "msg.text") \
    X(GetRow, "get.row") X(GetFrame, "get.frame") X(GetPlate, "get.plate") X(GetIcon, "get.icon")      \
    X(GetName, "get.name") X(GetCount, "get.count")                                                    \
    X(ClusterT, "slot.cluster.t") X(MagicFrameT, "slot.mg_frame.t") X(MagicPlateT, "slot.mg_plate.t")  \
    X(MagicIconT, "slot.mg_icon.t") X(LeftFrameT, "slot.l_frame.t") X(LeftPlateT, "slot.l_plate.t")    \
    X(LeftIconT, "slot.l_icon.t") X(RightFrameT, "slot.r_frame.t") X(RightPlateT, "slot.r_plate.t")    \
    X(RightIconT, "slot.r_icon.t") X(ItemFrameT, "slot.it_frame.t") X(ItemPlateT, "slot.it_plate.t")   \
    X(ItemIconT, "slot.it_icon.t") X(ItemCountT, "slot.it_count.t") X(ItemNumberT, "slot.it_number.t") \
    X(ClusterC, "slot.cluster.c") X(MagicFrameC, "slot.mg_frame.c") X(MagicPlateC, "slot.mg_plate.c")  \
    X(MagicIconC, "slot.mg_icon.c") X(LeftFrameC, "slot.l_frame.c") X(LeftPlateC, "slot.l_plate.c")    \
    X(LeftIconC, "slot.l_icon.c") X(RightFrameC, "slot.r_frame.c") X(RightPlateC, "slot.r_plate.c")    \
    X(RightIconC, "slot.r_icon.c") X(ItemFrameC, "slot.it_frame.c") X(ItemPlateC, "slot.it_plate.c")   \
    X(ItemIconC, "slot.it_icon.c") X(ItemCountC, "slot.it_count.c") X(ItemNumberC, "slot.it_number.c") \
    X(StatusPlate, "status.plate") X(StatusFrame, "status.frame") X(StatusStart, "status.start") X(StatusEnd, "status.end")

#define DS_UI_SKIN_COLORS(X)                                                                           \
    X(HudText, "hud_text") X(MenuText, "menu_text") X(BossName, "boss_name") X(GetName, "get_name")    \
    X(HpPlate, "hp_plate") X(BossTrail, "boss_trail") X(BossFill, "boss_fill") X(Grayout, "grayout")   \
    X(Scrollbar, "scrollbar") X(TabCursor, "tab_cursor") X(TabBlackout, "tab_blackout") X(StatusPlate, "status.plate")

#define DS_UI_SKIN_ENUM(name, str) name,
enum class SkinSprite : uint16_t { DS_UI_SKIN_SPRITES(DS_UI_SKIN_ENUM) Count };
enum class SkinPlace : uint16_t { DS_UI_SKIN_PLACES(DS_UI_SKIN_ENUM) Count };
enum class SkinColor : uint8_t { DS_UI_SKIN_COLORS(DS_UI_SKIN_ENUM) Count };
#undef DS_UI_SKIN_ENUM

enum class SkinFont : uint8_t { Small, Body, Count };    // font ids 0 and 1 of the file
enum class IconSize : uint8_t { Top, List, Cluster };     // 't', 'b', 'c' in the file
// Item id spaces of the ICON table: ItemSpace values, plus weapons known only by model number.
constexpr uint8_t kIconSpaceWeaponModel = 5;

constexpr uint32_t kSkinMagic = 0x31555344;  // "DSU1"
constexpr uint16_t kSkinVersion = 1;

// File records (little-endian, as written by ui_convert.py).
struct SkinPageRecord {
    uint16_t width, height;
    uint8_t format;           // GPU_TEXCOLOR
    uint8_t bytes_per_texel;  // 0: 4 bits (ETC1)
    uint16_t reserved;
    uint32_t offset, size, crc32;
};
struct SkinSpriteRecord {
    char name[24];
    uint8_t page, flags;      // flags bit 0: additive
    uint16_t x, y, w, h;      // texels in the page
    uint16_t reserved;
    uint32_t tint;            // menu.drb colour, packed like rgba()
};
struct SkinFontRecord {
    uint8_t id, line_height, page, reserved;
    uint16_t first_code, last_code, first_glyph, glyph_count;
};
struct SkinGlyph {
    uint16_t code, x, y;
    uint8_t w, h;             // 0 x 0: nothing to draw (space)
    int8_t left;
    uint8_t reserved;
    uint16_t advance16;       // 1/16 pixel
};
struct SkinIconRecord {
    uint8_t space, size;
    uint16_t sprite;          // SPRT index
    uint32_t id;
    uint16_t icon_id, reserved;  // the game's iconId (EquIcon_<icon_id>)
};
struct SkinPlaceRecord {
    char name[24];
    int16_t x, y, w, h;
};
struct SkinColorRecord {
    char name[24];
    uint32_t color;
};
static_assert(sizeof(SkinPageRecord) == 20 && sizeof(SkinSpriteRecord) == 40 && sizeof(SkinFontRecord) == 12 &&
                  sizeof(SkinGlyph) == 12 && sizeof(SkinIconRecord) == 12 && sizeof(SkinPlaceRecord) == 32 &&
                  sizeof(SkinColorRecord) == 28,
              "DSU1 record layout");

struct SkinRect {
    int16_t x = 0, y = 0, w = 0, h = 0;
};

enum class SkinError : uint8_t {
    None, NoData, TooSmall, BadMagic, BadVersion, BadHeader, BadCrc, BadSection, BadPage, BadPageCrc,
    BadSprite, BadFont, BadGlyph, BadIcon, NoFont, OpenFailed, ReadFailed, OutOfMemory,
};
const char* skinErrorName(SkinError e);

class UiSkin {
public:
    UiSkin() = default;
    ~UiSkin();
    UiSkin(const UiSkin&) = delete;
    UiSkin& operator=(const UiSkin&) = delete;

    // Parses a DSU1 image in memory. `data` must stay valid and unchanged until reset(). Every
    // section, record and page is bounds-checked; a page's texels are CRC-checked too.
    SkinError load(const void* data, size_t size);
    // Reads a file into one allocation (allocator nullptr: malloc/free) and loads it.
    SkinError loadFile(const char* path, const UiAllocator* allocator = nullptr);
    void reset();  // forgets everything (and frees loadFile's buffer); safe to call repeatedly
    bool valid() const { return valid_; }
    // Once the renderer has uploaded the pages (UiRenderer3ds::setSkin), a skin from loadFile() can
    // drop their texels: the tables are copied into one smaller allocation and the file buffer is
    // freed. pageTexels() is nullptr afterwards. False (nothing changed) when there is nothing to
    // drop or the copy cannot be allocated.
    bool releasePageData();
    bool hasPageData() const { return valid_ && texels_; }

    const SkinSpriteRecord* sprite(SkinSprite s) const { return valid_ ? sprites_[int(s)] : nullptr; }
    int spriteIndex(SkinSprite s) const;       // SPRT index, -1 when missing
    const SkinSpriteRecord* spriteAt(uint32_t index) const;
    uint32_t spriteCount() const { return sprite_count_; }
    bool place(SkinPlace p, SkinRect* out) const;
    uint32_t color(SkinColor c, uint32_t fallback) const;
    // The icon of an item at one size: SPRT index, -1 when the file has none.
    int iconSprite(uint8_t space, uint32_t id, IconSize size) const;

    // Text in the menu font. Codes outside the font draw '?' (when the font has it).
    const SkinGlyph* glyph(SkinFont f, uint8_t code) const;
    int lineHeight(SkinFont f) const;
    int fontPage(SkinFont f) const;
    int textWidth(SkinFont f, const char* s, int n = -1) const;  // pixels (rounded up)
    // How many characters of s (at most n) fit in max_width pixels.
    int fitChars(SkinFont f, const char* s, int n, int max_width) const;

    uint32_t pageCount() const { return page_count_; }
    const SkinPageRecord& page(uint32_t i) const { return pages_[i]; }
    const uint8_t* pageTexels(uint32_t i) const { return texels_ ? base_ + pages_[i].offset : nullptr; }

    // What the file did not have (for the log): names looked up but absent.
    uint32_t missingSprites() const { return missing_sprites_; }
    uint32_t missingPlaces() const { return missing_places_; }
    uint32_t missingColors() const { return missing_colors_; }
    uint32_t fileBytes() const { return file_size_; }
    uint32_t residentBytes() const { return size_; }  // what the skin holds now (file or tables only)

private:
    SkinError fail(SkinError e) {
        reset();
        return e;
    }
    SkinError parse(const void* data, size_t size, bool texels);

    const uint8_t* base_ = nullptr;
    uint32_t size_ = 0, file_size_ = 0, meta_end_ = 0;
    bool valid_ = false, texels_ = false;
    const SkinPageRecord* pages_ = nullptr;
    uint32_t page_count_ = 0;
    const SkinSpriteRecord* sprite_table_ = nullptr;
    uint32_t sprite_count_ = 0;
    const SkinFontRecord* fonts_[int(SkinFont::Count)] = {};
    const SkinGlyph* glyphs_ = nullptr;
    uint32_t glyph_count_ = 0;
    const SkinIconRecord* icons_ = nullptr;
    uint32_t icon_count_ = 0;
    const SkinSpriteRecord* sprites_[int(SkinSprite::Count)] = {};
    const SkinPlaceRecord* places_[int(SkinPlace::Count)] = {};
    uint32_t colors_[int(SkinColor::Count)] = {};
    bool has_color_[int(SkinColor::Count)] = {};
    uint32_t missing_sprites_ = 0, missing_places_ = 0, missing_colors_ = 0;
    void* owned_ = nullptr;   // loadFile's buffer
    void* (*alloc_)(size_t, void*) = nullptr;
    void (*release_)(void*, void*) = nullptr;
    void* release_user_ = nullptr;
};

const char* skinSpriteName(SkinSprite s);
const char* skinPlaceName(SkinPlace p);
const char* skinColorName(SkinColor c);

}  // namespace ds::ui
