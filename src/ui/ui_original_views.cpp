// Original Dark Souls presentation (ui_original_views.h). Sprites, glyphs, colours and upper-screen
// positions come from the skin; what the skin lacks is left out (never replaced by a made-up look).
#include "ui_original_views.h"
#include "hud_view.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

#include "ui_layout.h"
#include "ui_skin.h"
#include "ui_views.h"

namespace ds::ui::original {
namespace {

constexpr uint32_t kWhite = rgba(255, 255, 255);

// Lower-screen layout (320 x 240), shared by the menu screens.
constexpr int kTitleX = 44, kTitleY = 9;
constexpr int kTabX = 198, kTabStep = 24, kTabY = 6, kTabSize = 22;
constexpr int kCloseX = 294;
constexpr int kCatX = 10, kCatStep = 30, kCatY = 40, kCatW = 26, kCatH = 27;
constexpr int kListX = 18, kListW = 290, kRowY = 74, kRowH = 24;
constexpr int kEquipRowY = 46, kEquipRowH = 28;
constexpr int kScrollX = 10, kScrollHitW = 18;
constexpr int kPopupX = 150, kPopupW = 164, kPopupY = 66, kPopupTitleH = 18, kPopupRowH = 20;

struct Ctx {
    const UiModel& m;
    const UiSkin& skin;
    UiDrawList& out;
    uint32_t text, hud_text, dim;

    Ctx(const UiModel& model, const UiSkin& s, UiDrawList& o) : m(model), skin(s), out(o) {
        text = skin.color(SkinColor::MenuText, layout::kText);
        hud_text = skin.color(SkinColor::HudText, layout::kText);
        dim = (text & 0x00FFFFFFu) | (uint32_t(120) << 24);
    }

    int idx(SkinSprite s) const { return skin.spriteIndex(s); }
    uint32_t tint(SkinSprite s) const {
        const SkinSpriteRecord* r = skin.sprite(s);
        return r ? r->tint : kWhite;
    }
    // A sprite with the tint menu.drb gives it.
    void sprite(SkinSprite s, int x, int y, int w, int h) const { out.sprite(x, y, w, h, idx(s), tint(s)); }
    void sprite(SkinSprite s, int x, int y) const {
        if (const SkinSpriteRecord* r = skin.sprite(s)) out.sprite(x, y, r->w, r->h, idx(s), r->tint);
    }
    // A sprite drawn over a menu.drb placement.
    bool placed(SkinSprite s, SkinPlace p, uint32_t tint_override = 0) const {
        SkinRect r;
        if (!skin.place(p, &r)) return false;
        out.sprite(r.x, r.y, r.w, r.h, idx(s), tint_override ? tint_override : tint(s));
        return true;
    }
    int textW(SkinFont f, const char* s) const { return skin.textWidth(f, s); }
};

// The icon of an item at one size, or -1 (the item has no original icon in the skin).
int itemIcon(const UiSkin& skin, ItemRef item, IconSize size) {
    return item.valid() ? skin.iconSprite(uint8_t(item.space), item.id, size) : -1;
}

int slotIcon(const UiSkin& skin, const EquipSlotState& s, IconSize size) {
    if (s.item.valid()) return itemIcon(skin, s.item, size);
    if (s.weapon_model) return skin.iconSprite(kIconSpaceWeaponModel, s.weapon_model, size);
    return -1;
}

// The inventory tab icon that stands for a category (used where an item has no icon of its own).
SkinSprite categorySprite(ItemCategory c) {
    switch (c) {
        case ItemCategory::Consumable: return SkinSprite::MenuCatConsumable;
        case ItemCategory::Key: return SkinSprite::MenuCatKey;
        case ItemCategory::Material: return SkinSprite::MenuCatMaterial;
        case ItemCategory::Weapon:
        case ItemCategory::Shield: return SkinSprite::MenuCatWeapon;
        case ItemCategory::Armor: return SkinSprite::MenuCatArmor;
        case ItemCategory::Ring: return SkinSprite::MenuCatRing;
        default: return SkinSprite::Count;
    }
}

// An item's picture in a w x h box: its own icon from the skin or the game's catalogue, else its category's tab icon.
void itemPicture(const Ctx& c, ItemRef item, int x, int y, int w, int h, IconSize size) {
    const int icon = itemIcon(c.skin, item, size);
    if (icon >= 0) {
        c.out.sprite(x, y, w, h, icon, kWhite);
        return;
    }
    if (const int picture = itemPictureIndex(item); picture >= 0) {
        c.out.itemPicture(x, y, w, h, picture, kWhite);
        return;
    }
    const SkinSprite cat = categorySprite(categoryOf(c.m.catalog, item));
    if (cat != SkinSprite::Count) c.sprite(cat, x + (w - h) / 2, y, h, h);
}

uint32_t questCount(const UiModel& m, ItemRef item) {
    for (uint32_t i = 0; i < m.inventory.count; ++i)
        if (m.inventory.entries[i].item == item) return m.inventory.entries[i].quantity;
    return 0;
}

// --- upper screen ------------------------------------------------------------------------------

void bar(const Ctx& c, const Meter& meter, SkinPlace bg, SkinPlace plate, SkinPlace frame, SkinPlace end,
         SkinSprite fill, int32_t full_at) {
    if (!meter.supported) return;
    SkinRect p;
    c.placed(SkinSprite::HudBarBg, bg);
    int cut = 0;  // how much shorter than the drb layout this gauge is drawn
    if (c.skin.place(plate, &p)) {
        const int length = gaugeLength(p.w, meter.max, full_at);
        cut = p.w - length;
        c.out.rect(p.x, p.y, length, p.h, c.skin.color(SkinColor::HpPlate, rgba(10, 10, 10)));
        const int w = meter.max > 0 ? int(int64_t(length) * std::max<int32_t>(0, std::min(meter.value, meter.max)) / meter.max) : 0;
        if (w > 0) c.out.sprite(p.x, p.y, w, p.h, c.idx(fill), c.tint(fill));
    }
    SkinRect r;
    if (c.skin.place(frame, &r)) c.sprite(SkinSprite::HudBarFrame, r.x, r.y, std::max(1, r.w - cut), r.h);
    if (c.skin.place(end, &r)) c.sprite(SkinSprite::HudBarEnd, r.x - cut, r.y, r.w, r.h);
}

void ailmentStatus(const Ctx& c) {
    const auto& status=c.m.status;
    const auto& meter=status.ailment_buildup;
    const bool building=meter.supported && meter.value>0;
    if(!building && !status.ailments_active)return;
    SkinRect p;
    // The original status bar's plate, frame, fill and tint come from menu.drb.
    // Its dynamic icon binding is not reconstructed; use the existing source
    // font for an explicit label, including on an older skin without this row.
    const bool placed=c.skin.place(SkinPlace::StatusPlate,&p);
    if(!placed)p={148,140,104,5};
    char text[kAilmentTextBytes];
    if(status.ailments_active)
        c.out.skinTextCentered(c.skin,SkinFont::Small,p.x-24,p.w+48,p.y-(building?28:14),ailmentsActiveText(status.ailments_active,text),c.hud_text);
    if(!building)return;
    c.out.skinTextCentered(c.skin,SkinFont::Small,p.x-24,p.w+48,p.y-14,ailmentName(status.ailment_kind),c.hud_text);
    if(!placed)return;
    c.out.rect(p.x,p.y,p.w,p.h,c.skin.color(SkinColor::StatusPlate,rgba(50,50,50)));
    const int width=meter.max>0?int(int64_t(p.w)*meter.value/meter.max):0;
    if(width>0)c.out.sprite(p.x,p.y,width,p.h,c.idx(SkinSprite::StatusFill),c.tint(SkinSprite::StatusFill));
    c.placed(SkinSprite::StatusFrame,SkinPlace::StatusFrame);
    c.placed(SkinSprite::StatusStart,SkinPlace::StatusStart);
    c.placed(SkinSprite::StatusEnd,SkinPlace::StatusEnd);
}

struct SlotPlaces {
    SkinPlace frame, plate, icon;
    SkinSprite frame_sprite;
};

void slot(const Ctx& c, const SlotPlaces& s, ItemRef item, int icon, bool top) {
    SkinRect r;
    c.placed(s.frame_sprite, s.frame);
    c.placed(top ? SkinSprite::SlotPlateT : SkinSprite::SlotPlateC, s.plate);
    if (!c.skin.place(s.icon, &r)) return;
    if (icon >= 0) c.out.sprite(r.x, r.y, r.w, r.h, icon, kWhite);
    else if (itemPictureIndex(item) >= 0) c.out.itemPicture(r.x, r.y, r.w, r.h, itemPictureIndex(item), kWhite);
    else c.sprite(top ? SkinSprite::SlotEmptyT : SkinSprite::SlotEmptyC, r.x, r.y, r.w, r.h);
}

// The four equipment slots (magic, left hand, right hand, item) at the top (`top`) or lower-screen
// placements. Returns the active quick item.
ItemRef slotCluster(const Ctx& c, bool top) {
    const UiModel& m = c.m;
    const IconSize size = top ? IconSize::Top : IconSize::Cluster;
    c.placed(top ? SkinSprite::SlotClusterT : SkinSprite::SlotClusterC, top ? SkinPlace::ClusterT : SkinPlace::ClusterC);
    // The magic slot: the selected spell and its uses.
    slot(c, top ? SlotPlaces{SkinPlace::MagicFrameT, SkinPlace::MagicPlateT, SkinPlace::MagicIconT, SkinSprite::SlotFrameMagicT}
                : SlotPlaces{SkinPlace::MagicFrameC, SkinPlace::MagicPlateC, SkinPlace::MagicIconC, SkinSprite::SlotFrameMagicC},
         m.equipment.spell, itemIcon(c.skin, m.equipment.spell, size), top);
    if (m.equipment.spell.valid()) {
        SkinRect r;
        if (c.skin.place(top ? SkinPlace::MagicIconT : SkinPlace::MagicIconC, &r)) {
            Line n;
            n.num(m.equipment.spell_uses);
            c.out.skinTextCentered(c.skin, SkinFont::Small, r.x - 4, r.w + 8, r.y + (itemPictureIndex(m.equipment.spell) < 0 ? r.h / 2 - 6 : r.h - 10), n.c_str(),
                                   m.equipment.spell_uses ? c.hud_text : c.dim);
        }
    }
    const EquipSlotState& left = m.equipment.slots[int(EquipSlot::LeftHand1)+m.equipment.active_left];
    slot(c, top ? SlotPlaces{SkinPlace::LeftFrameT, SkinPlace::LeftPlateT, SkinPlace::LeftIconT, SkinSprite::SlotFrameLT}
                : SlotPlaces{SkinPlace::LeftFrameC, SkinPlace::LeftPlateC, SkinPlace::LeftIconC, SkinSprite::SlotFrameLC},
         left.item, slotIcon(c.skin, left, size), top);
    const EquipSlotState& right = m.equipment.slots[int(EquipSlot::RightHand1)+m.equipment.active_right];
    slot(c, top ? SlotPlaces{SkinPlace::RightFrameT, SkinPlace::RightPlateT, SkinPlace::RightIconT, SkinSprite::SlotFrameRT}
                : SlotPlaces{SkinPlace::RightFrameC, SkinPlace::RightPlateC, SkinPlace::RightIconC, SkinSprite::SlotFrameRC},
         right.item, slotIcon(c.skin, right, size), top);
    const ItemRef active = m.equipment.quick_supported ? m.equipment.quick[m.equipment.active_quick] : ItemRef();
    slot(c, top ? SlotPlaces{SkinPlace::ItemFrameT, SkinPlace::ItemPlateT, SkinPlace::ItemIconT, SkinSprite::SlotFrameItemT}
                : SlotPlaces{SkinPlace::ItemFrameC, SkinPlace::ItemPlateC, SkinPlace::ItemIconC, SkinSprite::SlotFrameItemC},
         active, itemIcon(c.skin, active, size), top);
    if (active.valid()) {
        SkinRect r;
        c.placed(top ? SkinSprite::SlotNumberT : SkinSprite::SlotNumberC, top ? SkinPlace::ItemNumberT : SkinPlace::ItemNumberC);
        if (c.skin.place(top ? SkinPlace::ItemCountT : SkinPlace::ItemCountC, &r)) {
            Line n;
            n.num(questCount(m, active));
            c.out.skinTextCentered(c.skin, SkinFont::Small, r.x - 4, r.w + 8, r.y, n.c_str(), c.hud_text);
        }
    }
    return active;
}

void lockOn(const Ctx& c) {
    const HudState& h = c.m.hud;
    if (!h.lock_on) return;
    SkinRect r;
    if (!c.skin.place(SkinPlace::HudLock, &r)) r.w = r.h = 23;
    c.sprite(SkinSprite::HudLock, h.lock_x - r.w / 2, h.lock_y - r.h / 2, r.w, r.h);
}

void bossBarAt(const Ctx& c, const char* name, int32_t hp, int32_t hp_max, int32_t trail_hp, int32_t damage, int dy) {
    SkinRect r;
    if (c.skin.place(SkinPlace::BossBar, &r)) {
        r.y += dy;
        c.sprite(SkinSprite::BossBg, r.x, r.y, r.w, r.h);
        const int trail=hp_max>0?int(int64_t(r.w)*trail_hp/hp_max):0;
        if(trail>0)c.out.sprite(r.x,r.y,trail,r.h,c.idx(SkinSprite::HudBarTrail),
                                  c.skin.color(SkinColor::BossTrail,kWhite));
        const int w = hp_max > 0 ? int(int64_t(r.w) * hp / hp_max) : 0;
        // menu.drb tints the boss bar's fill with its own colour (F20_boss_HP0).
        if (w > 0) c.out.sprite(r.x, r.y, w, r.h, c.idx(SkinSprite::HudHpFill), c.skin.color(SkinColor::BossFill, kWhite));
    }
    const SkinSprite frames[3] = {SkinSprite::BossFrameL, SkinSprite::BossFrameC, SkinSprite::BossFrameR};
    const SkinPlace places[3] = {SkinPlace::BossFrameL, SkinPlace::BossFrameC, SkinPlace::BossFrameR};
    for (unsigned i = 0; i < 3; ++i)
        if (c.skin.place(places[i], &r)) c.out.sprite(r.x, r.y + dy, r.w, r.h, c.idx(frames[i]), c.tint(frames[i]));
    if (c.skin.place(SkinPlace::BossName, &r))
        c.out.skinText(c.skin, SkinFont::Small, r.x, r.y + dy - 1, name[0] ? name : "Boss",
                       c.skin.color(SkinColor::BossName, kWhite), r.w);
    if(damage>0 && c.skin.place(SkinPlace::BossBar,&r)) {
        Line amount;amount.num(damage);
        c.out.skinTextRight(c.skin,SkinFont::Small,r.x+r.w,r.y+dy-14,amount.c_str(),c.hud_text,54);
    }
}
void bossBar(const Ctx& c) {
    const HudState& h = c.m.hud;
    if (h.boss_visible) bossBarAt(c, h.boss_name, h.boss_hp, h.boss_hp_max, h.boss_trail, h.boss_damage, 0);
    // Adapted placement: one bar plus its name line above the first (no DSR two-bar layout reconstructed).
    if (h.boss2_visible)
        bossBarAt(c, h.boss2_name, h.boss2_hp, h.boss2_hp_max, h.boss2_trail, h.boss2_damage, h.boss_visible ? -24 : 0);
}

void enemyHealth(const Ctx& c) {
    for(unsigned i=0;i<c.m.hud.enemy_count&&i<HudState::kMaxEnemyBars;++i) {
        const auto& e=c.m.hud.enemies[i];
        if(!e.hp.supported||e.hp.max<=0)continue;
        // Reuse original HP sprites at a compact world-projected placement.
        // This is an adapted layout, not reconstructed DSR enemy-bar dimensions.
        c.sprite(SkinSprite::HudBarBg,e.x-21,e.y-1,42,5);
        const int trail=int(int64_t(40)*e.trail/e.hp.max);
        const int hp=int(int64_t(40)*e.hp.value/e.hp.max);
        if(trail>0)c.out.sprite(e.x-20,e.y,trail,3,c.idx(SkinSprite::HudBarTrail),
                                   c.skin.color(SkinColor::BossTrail,kWhite));
        if(hp>0)c.out.sprite(e.x-20,e.y,hp,3,c.idx(SkinSprite::HudHpFill),c.tint(SkinSprite::HudHpFill));
        if(e.damage>0) {
            Line amount;amount.num(e.damage);
            c.out.skinTextRight(c.skin,SkinFont::Small,e.x+20,e.y-13,amount.c_str(),c.hud_text,54);
        }
    }
}

void souls(const Ctx& c) {
    const Meter& s = c.m.status.souls;
    if (!s.supported) return;  // the game does not track souls: nothing is shown, not a made-up 0
    SkinRect r;
    c.placed(SkinSprite::SoulsPlate, SkinPlace::HudSoulsPlate);
    c.placed(SkinSprite::SoulsLine, SkinPlace::HudSoulsLine);
    if (c.skin.place(SkinPlace::HudSoulsText, &r)) {
        Line n;
        n.num(s.value);
        c.out.skinTextRight(c.skin, SkinFont::Small, r.x + r.w, r.y - 1, n.c_str(), c.hud_text, r.w);
    }
}

void notice(const Ctx& c) {
    const UiModel& m = c.m;
    if (!m.notice_item.valid() || m.notice_time <= 0) return;
    SkinRect r;
    // F25_MultiLine3_BG is 102 of the row's 130 units, at its top (x -8): the rest is spacing,
    // where the boss name sits, so the background keeps its own size.
    if (c.skin.place(SkinPlace::GetRow, &r)) c.sprite(SkinSprite::GetBg, r.x - 2, r.y);
    if (c.skin.place(SkinPlace::GetIcon, &r)) itemPicture(c, m.notice_item, r.x, r.y, r.w, r.h, IconSize::Top);
    c.placed(SkinSprite::GetFrame, SkinPlace::GetFrame);
    c.placed(SkinSprite::SlotPlateT, SkinPlace::GetPlate);
    const uint32_t name_color = c.skin.color(SkinColor::GetName, kWhite) | 0xFF000000u;
    if (c.skin.place(SkinPlace::GetName, &r)) {
        Line name;
        name.item(m.catalog, m.notice_item);
        c.out.skinText(c.skin, SkinFont::Small, r.x, r.y - 1, name.c_str(), name_color, r.w - 16);
    }
    if (c.skin.place(SkinPlace::GetCount, &r)) {
        Line n;
        n.num(m.notice_count);
        c.out.skinTextRight(c.skin, SkinFont::Small, r.x + r.w, r.y - 1, n.c_str(), name_color, 32);
    }
}

void message(const Ctx& c) {
    if (!c.m.message[0]) return;
    SkinRect box, text;
    if (!c.skin.place(SkinPlace::MsgBox, &box)) return;
    c.sprite(SkinSprite::MsgBox, box.x, box.y, box.w, box.h);
    if (!c.skin.place(SkinPlace::MsgText, &text)) text = box;
    // The original has no warning style: warnings are drawn like any message.
    c.out.skinTextCentered(c.skin, SkinFont::Small, text.x, text.w, text.y - 1, c.m.message, c.hud_text);
}

// --- lower screen: shared pieces ---------------------------------------------------------------

void backdrop(const Ctx& c) {
    // The parchment is opaque: black only shows (and costs a texture switch) when it is missing.
    if (c.idx(SkinSprite::MenuBackdrop) >= 0) c.sprite(SkinSprite::MenuBackdrop, 0, 0, kBottomWidth, kBottomHeight);
    else c.out.rect(0, 0, kBottomWidth, kBottomHeight, rgba(0, 0, 0));
}

void header(const Ctx& c, SkinSprite emblem, const char* title) {
    if(emblem!=SkinSprite::Count)c.sprite(emblem, 8, 5, 30, 30);
    c.out.skinText(c.skin, SkinFont::Body, kTitleX, kTitleY, title, c.text, kTabX - kTitleX - 8);
    c.sprite(SkinSprite::MenuTitleLine, kTitleX - 2, 26, kTabX - kTitleX - 4, 3);
    c.sprite(SkinSprite::MenuTitleLine2, kTitleX - 2, 31, kTabX - kTitleX - 4, 2);
    static const SkinSprite kOn[3] = {SkinSprite::MenuTabItemsOn, SkinSprite::MenuTabEquipOn,
                                                  SkinSprite::MenuTabStatusOn};
    static const SkinSprite kOff[3] = {SkinSprite::MenuTabItems, SkinSprite::MenuTabEquip,
                                                   SkinSprite::MenuTabStatus};
    const int active = int(c.m.screen) - 1;
    for (int i = 0; i < kMenuTabCount; ++i) {
        const int x = kTabX + i * kTabStep;
        if(i<3)c.sprite(i == active ? kOn[i] : kOff[i], x, kTabY, kTabSize, kTabSize);
        else c.out.skinTextCentered(c.skin,SkinFont::Small,x,kTabSize,kTabY+5,"SYS",i==active?c.text:c.dim);
        if(!c.m.quit_confirm)c.out.hit(x - 1, 0, kTabStep, 32, HitKind::Tab, uint16_t(i));
    }
    c.sprite(SkinSprite::MenuArrowBack, kCloseX + 6, 11, 12, 12);
    c.out.hit(kCloseX, 0, kBottomWidth - kCloseX, 32, HitKind::CloseMenu, 0);
}

// A scroll thumb in the original's red at x, over a list of `visible` rows from `y` (h pixels).
void scrollbar(const Ctx& c, int y, int h, int first, int visible, int total, int which) {
    if (total > visible && visible > 0) {
        int thumb = h * visible / total;
        thumb = thumb < 8 ? 8 : thumb;
        const int pos = (h - thumb) * first / (total - visible);
        c.out.sprite(kScrollX, y + pos, 2, thumb, c.idx(SkinSprite::MenuScrollbar),
                     c.skin.color(SkinColor::Scrollbar, c.tint(SkinSprite::MenuScrollbar)));
        if (first > 0) c.sprite(SkinSprite::MenuArrowUp, kScrollX - 5, y - 13, 12, 12);
        if (first + visible < total) c.sprite(SkinSprite::MenuArrowDown, kScrollX - 5, y + h + 1, 12, 12);
    }
    c.out.hit(0, y, kScrollHitW, h / 2, HitKind::ScrollUp, uint16_t(which));
    c.out.hit(0, y + h / 2, kScrollHitW, h - h / 2, HitKind::ScrollDown, uint16_t(which));
}

void selectedRow(const Ctx& c, int x, int y, int w, int h) {
    c.sprite(SkinSprite::MenuCursorRow, x, y, w, h);
}

// Description lines of an item in the Small font.
void description(const Ctx& c, const char* desc, int x, int y, int w, int lines, uint32_t color) {
    const char* starts[4];
    int lengths[4];
    bool more = false;
    if (lines > 4) lines = 4;
    const int n = wrapSkinText(c.skin, SkinFont::Small, desc, w, lines, starts, lengths, &more);
    for (int l = 0; l < n; ++l)
        c.out.skinTextSpan(c.skin, SkinFont::Small, x, y + l * (c.skin.lineHeight(SkinFont::Small) + 1), starts[l],
                           lengths[l], color, more && l == n - 1);
}

// --- lower screen: views -----------------------------------------------------------------------

void inventory(const Ctx& c) {
    const UiModel& m = c.m;
    header(c, SkinSprite::MenuEmblemItems, "Inventory");

    // Category tabs: the original greys inactive tabs out and frames the active one.
    for (int i = 0; i < kInvFilterCount; ++i) {
        const int x = kCatX + i * kCatStep;
        const bool on = int(m.filter) == i;
        if (InvFilter(i) == InvFilter::All) {
            c.sprite(SkinSprite::MenuTabItemsOn, x + 2, kCatY + 2, kCatW - 4, kCatW - 4);
        } else {
            static const ItemCategory kCat[kInvFilterCount] = {ItemCategory::Unknown, ItemCategory::Consumable,
                                                               ItemCategory::Key, ItemCategory::Material,
                                                               ItemCategory::Weapon, ItemCategory::Armor,
                                                               ItemCategory::Ring};
            c.sprite(categorySprite(kCat[i]), x, kCatY, kCatW, kCatH);
        }
        if (!on) c.sprite(SkinSprite::MenuTabBlackout, x, kCatY, kCatW, kCatH);
        else c.out.sprite(x - 1, kCatY - 1, kCatW + 2, kCatH + 2, c.idx(SkinSprite::MenuTabCursor),
                          c.skin.color(SkinColor::TabCursor, c.tint(SkinSprite::MenuTabCursor)));
        c.out.hit(x - 2, kCatY - 2, kCatStep, kCatH + 4, HitKind::Category, uint16_t(i));
    }
    Line count;
    count.num(m.filtered_count);
    c.out.skinTextRight(c.skin, SkinFont::Small, kListX + kListW - 2, kCatY + 8, count.c_str(), c.dim);

    const int rows = m.list_rows;
    const int list_h = rows * kRowH;
    c.sprite(SkinSprite::MenuListLine, kListX, kRowY - 6, kListW, 6);
    c.sprite(SkinSprite::MenuListLine, kListX, kRowY + list_h, kListW, 6);
    if (m.filtered_count == 0) {
        c.out.skinTextCentered(c.skin, SkinFont::Body, kListX, kListW, kRowY + list_h / 2 - 7,
                               m.inventory.count == 0 ? "No items" : "Nothing in this category", c.dim);
    }
    for (int r = 0; r < rows; ++r) {
        const int i = m.inv_scroll + r;
        if (i >= m.filtered_count) break;
        const InventoryEntry& e = m.inventory.entries[m.filtered[i]];
        const int y = kRowY + r * kRowH;
        if (i == m.inv_cursor) {
            selectedRow(c, kListX + 30, y + 1, kListW - 30, kRowH - 2);
            c.sprite(SkinSprite::MenuCursorIcon, kListX + 2, y - 1, 26, 26);
        }
        c.sprite(SkinSprite::MenuItemButton, kListX + 4, y, 22, kRowH);
        itemPicture(c, e.item, kListX + 4, y, 22, kRowH, IconSize::List);
        Line name, qty;
        name.item(m.catalog, e.item);
        qty.num(e.quantity);
        const int qw = c.textW(SkinFont::Body, qty.c_str());
        const int nx = kListX + 34;
        c.out.skinText(c.skin, SkinFont::Body, nx, y + 5, name.c_str(), c.text, kListX + kListW - 8 - qw - 8 - nx);
        c.out.skinTextRight(c.skin, SkinFont::Body, kListX + kListW - 6, y + 5, qty.c_str(), c.text);
        c.out.hit(kListX, y, kListW, kRowH, HitKind::ListRow, uint16_t(i));
    }
    scrollbar(c, kRowY, list_h, m.inv_scroll, rows, m.filtered_count, 0);

    const int dy = kRowY + list_h + 8;
    const InventoryEntry* sel = m.selectedEntry();
    if (!sel) return;
    const ItemInfo* info = m.catalog ? m.catalog->find(sel->item) : nullptr;
    Line name;
    name.item(m.catalog, sel->item);
    const char* category = categoryName(categoryOf(m.catalog, sel->item));
    const int cw = c.textW(SkinFont::Small, category);
    c.out.skinText(c.skin, SkinFont::Body, kListX + 2, dy, name.c_str(), kWhite, kListW - 4 - cw - 8);
    c.out.skinTextRight(c.skin, SkinFont::Small, kListX + kListW - 4, dy + 2, category, c.dim);
    description(c, itemDescription(m.catalog, sel->item), kListX + 2, dy + 15, kListW - 4, 2, info ? c.text : c.dim);
}

struct EquipRowView {
    const char* slot;
    ItemRef item;
    const EquipSlotState* state;  // nullptr for quick slots
    bool supported, active;
};

EquipRowView equipRow(const UiModel& m, int row, Line* slot_text) {
    EquipRowView v{};
    if (row < kEquipSlotCount) {
        const EquipSlotState& s = m.equipment.slots[row];
        v.slot = slotName(EquipSlot(row));
        v.item = s.item;
        v.state = &s;
        v.supported = s.supported;
        v.active = row<4 && unsigned(row%2)==(row<2?m.equipment.active_right:m.equipment.active_left);
    } else {
        const int q = row - kEquipSlotCount;
        v.slot = slot_text->add("Quick item ").num(q + 1).c_str();
        v.item = m.equipment.quick[q];
        v.supported = m.equipment.quick_supported;
        v.active = v.supported && q == m.equipment.active_quick;
    }
    return v;
}

void equipment(const Ctx& c) {
    const UiModel& m = c.m;
    header(c, SkinSprite::MenuEmblemEquip, "Equipment");
    const int rows = m.list_rows;
    const int list_h = rows * kEquipRowH;
    c.sprite(SkinSprite::MenuListLine, kListX, kEquipRowY - 6, kListW, 6);
    c.sprite(SkinSprite::MenuListLine, kListX, kEquipRowY + list_h, kListW, 6);
    const uint32_t grayout = c.skin.color(SkinColor::Grayout, rgba(40, 40, 40, 128));
    for (int r = 0; r < rows; ++r) {
        const int i = m.equip_scroll + r;
        if (i >= kEquipRows) break;
        Line slot_text;
        const EquipRowView v = equipRow(m, i, &slot_text);
        const int y = kEquipRowY + r * kEquipRowH;
        if (i == m.equip_cursor) {
            selectedRow(c, kListX + 30, y + 2, kListW - 30, kEquipRowH - 4);
            c.sprite(SkinSprite::MenuCursorIcon, kListX + 1, y + 1, 26, 26);
        }
        const int icon = v.state ? slotIcon(c.skin, *v.state, IconSize::List) : itemIcon(c.skin, v.item, IconSize::List);
        if (icon >= 0) c.out.sprite(kListX + 4, y + 2, 20, 23, icon, kWhite);
        else if (v.item.valid()) itemPicture(c, v.item, kListX + 4, y + 2, 20, 23, IconSize::List);
        c.sprite(SkinSprite::MenuIconFrame, kListX + 3, y, 22, kEquipRowH);
        c.out.skinText(c.skin, SkinFont::Small, kListX + 34, y + 2, v.slot, v.active ? kWhite : c.dim, 120);
        Line name;
        if (!v.supported) name.add("-");
        else if (v.item.valid()) name.item(m.catalog, v.item);
        else if (v.state && v.state->label[0]) name.add(v.state->label);
        else name.add("Empty");
        c.out.skinText(c.skin, SkinFont::Body, kListX + 34, y + 12, name.c_str(),
                       v.supported && (v.item.valid() || (v.state && v.state->label[0])) ? c.text : c.dim, kListW - 40);
        if (!v.supported) c.out.rect(kListX + 3, y, kListW - 3, kEquipRowH - 1, grayout);
        c.out.hit(kListX, y, kListW, kEquipRowH, HitKind::EquipRow, uint16_t(i));
    }
    scrollbar(c, kEquipRowY, list_h, m.equip_scroll, rows, kEquipRows, 0);

    const int dy = kEquipRowY + list_h + 9;
    for(unsigned i=0;i<3;++i)c.out.skinText(c.skin,SkinFont::Small,kListX+2,dy+int(i)*12,m.equipment.details[i],c.text,kListW-4);
}

void statusRow(const Ctx& c, int y, const char* label, const char* value, bool known) {
    c.out.skinText(c.skin, SkinFont::Body, 20, y, label, c.text, 110);
    c.out.skinTextRight(c.skin, SkinFont::Body, 304, y, value, known ? kWhite : c.dim, 170);
}

void meterRow(const Ctx& c, int y, const char* label, const Meter& meter, SkinSprite fill) {
    Line v;
    if (meter.supported) v.num(meter.value).add(" / ").num(meter.max);
    else v.add("not tracked");
    statusRow(c, y, label, v.c_str(), meter.supported);
    if (!meter.supported) return;
    const int x = 132, w = 90, h = 4;
    c.out.rect(x, y + 6, w, h, c.skin.color(SkinColor::HpPlate, rgba(10, 10, 10)));
    const int fw = meter.max > 0 ? int(int64_t(w) * meter.value / meter.max) : 0;
    if (fw > 0) c.sprite(fill, x, y + 6, fw, h);
    c.sprite(SkinSprite::HudBarFrame, x - 1, y + 4, w + 2, 8);
}

void handRow(const Ctx& c, int y, const char* label, const EquipSlotState& slot) {
    Line v;
    if (!slot.supported) v.add("not supported");
    else if (slot.item.valid()) v.item(c.m.catalog, slot.item);
    else if (slot.label[0]) v.add(slot.label);
    else v.add("-");
    statusRow(c, y, label, v.c_str(), slot.supported);
}

void status(const Ctx& c) {
    const UiModel& m = c.m;
    const PlayerStatusSnapshot& s = m.status;
    header(c, SkinSprite::MenuEmblemStatus, "Status");
    int y = 40;
    const int step = 14;
    meterRow(c, y, "HP", s.hp, SkinSprite::HudHpFill);
    meterRow(c, y += step, "Stamina", s.stamina, SkinSprite::HudStFill);
    c.sprite(SkinSprite::MenuListLine, kListX, y += step, kListW, 6);
    statusRow(c, y += 6, "State", activityName(s.activity,s.action), true);
    statusRow(c, y += step, "Guard", s.guarding ? "raised" : "lowered", true);
    statusRow(c, y += step, "Name", s.character_name, true);
    statusRow(c, y += step, "Location", s.location[0] ? s.location : "-", s.location[0] != 0);
    c.sprite(SkinSprite::MenuListLine, kListX, y += step, kListW, 6);
    Line level, souls_v;
    if (s.level.supported) level.num(s.level.value);
    else level.add("not tracked");
    if (s.souls.supported) souls_v.num(s.souls.value);
    else souls_v.add("not tracked");
    statusRow(c, y += 6, "Level", level.c_str(), s.level.supported);
    statusRow(c, y += step, "Souls", souls_v.c_str(), s.souls.supported);
    Line humanity;
    if(s.humanity.supported)humanity.num(s.humanity.value);
    else humanity.add("not tracked");
    if(s.form_supported)humanity.add(s.human?" (Human)":" (Hollow)");
    statusRow(c, y += step, "Humanity", humanity.c_str(), s.humanity.supported);
    c.sprite(SkinSprite::MenuListLine, kListX, y += step, kListW, 6);
    handRow(c, y += 6, "Right hand", m.equipment.slots[int(EquipSlot::RightHand1)+m.equipment.active_right]);
    handRow(c, y += step, "Left hand", m.equipment.slots[int(EquipSlot::LeftHand1)+m.equipment.active_left]);
    int keys = 0;
    for (uint32_t i = 0; i < m.inventory.count; ++i)
        if (categoryOf(m.catalog, m.inventory.entries[i].item) == ItemCategory::Key) ++keys;
    Line carried;
    carried.num(m.inventory.count).add(" kinds, ").num(keys).add(keys == 1 ? " key item" : " key items");
    statusRow(c, y += step, "Carrying", carried.c_str(), true);
    statusRow(c, y += step, "Load", m.equipment.load_summary, m.equipment.load_summary[0]!=0);
}

void popup(const Ctx& c) {
    const UiModel& m = c.m;
    c.out.hit(0, 0, kBottomWidth, kBottomHeight, HitKind::PopupBackground, 0);
    const int rows = m.popup_count < m.popup_rows ? m.popup_count : m.popup_rows;
    const bool scroll = m.popup_count > m.popup_rows;
    const int h = kPopupTitleH + (rows > 0 ? rows : 1) * kPopupRowH + 10;
    c.sprite(SkinSprite::MenuPopupBg, kPopupX - 6, kPopupY - 4, kPopupW + 12, h + 8);
    c.out.skinText(c.skin, SkinFont::Small, kPopupX + 10, kPopupY + 4,
                   m.popup == PopupKind::EquipPicker ? "Choose" : "Item", c.dim);
    const int row_w = kPopupW - (scroll ? 22 : 8);
    const uint32_t grayout = c.skin.color(SkinColor::Grayout, rgba(40, 40, 40, 128));
    for (int r = 0; r < rows; ++r) {
        const int i = m.popup_scroll + r;
        if (i >= m.popup_count) break;
        const PopupEntry& e = m.popup_entries[i];
        const int ry = kPopupY + kPopupTitleH + r * kPopupRowH;
        if (i == m.popup_cursor) selectedRow(c, kPopupX + 4, ry + 1, row_w, kPopupRowH - 2);
        Line line;
        c.out.skinText(c.skin, SkinFont::Body, kPopupX + 12, ry + 3, popupLabel(m, e, &line), c.text, row_w - 14);
        if (!e.enabled) c.out.rect(kPopupX + 8, ry + 2, row_w - 6, kPopupRowH - 4, grayout);
        c.out.hit(kPopupX, ry, row_w, kPopupRowH, HitKind::Command, uint16_t(i));
    }
    if (m.popup_count == 0) {
        Line line;
        PopupEntry none;
        c.out.skinText(c.skin, SkinFont::Body, kPopupX + 12, kPopupY + kPopupTitleH + 3, popupLabel(m, none, &line),
                       c.dim, row_w - 14);
    }
    if(m.popup==PopupKind::EquipPicker) {
        c.out.rect(8,198,304,36,rgba(8,8,8,255));
        for(unsigned i=0;i<3;++i)c.out.skinText(c.skin,SkinFont::Small,12,198+int(i)*12,m.equipment.details[i],c.text,296);
    }
    if (scroll) {
        const int sx = kPopupX + kPopupW - 18, sy = kPopupY + kPopupTitleH, sh = rows * kPopupRowH;
        if (m.popup_scroll > 0) c.sprite(SkinSprite::MenuArrowUp, sx + 3, sy + 2, 12, 12);
        if (m.popup_scroll + rows < m.popup_count) c.sprite(SkinSprite::MenuArrowDown, sx + 3, sy + sh - 14, 12, 12);
        c.out.hit(sx, sy, 18, sh / 2, HitKind::ScrollUp, 1);
        c.out.hit(sx, sy + sh / 2, 18, sh - sh / 2, HitKind::ScrollDown, 1);
    }
}

void menuButtons(const Ctx& c, int y) {
    static const SkinSprite kBig[3] = {SkinSprite::MenuBigItems, SkinSprite::MenuBigEquip,
                                                   SkinSprite::MenuBigStatus};
    static const char* const kNames[kMenuTabCount] = {"Items", "Equip", "Status", "System"};
    for (int i = 0; i < kMenuTabCount; ++i) {
        const int x = 8 + i * 77;
        if(i<3)c.sprite(kBig[i], x + 2, y+2, 22, 26);
        c.out.skinText(c.skin, SkinFont::Small, x+(i<3?27:8), y+10, kNames[i], c.text, i<3?46:60);
        c.out.hit(x, y - 2, 73, 34, HitKind::OpenMenu, uint16_t(i));
    }
}

void hint(const Ctx& c, int y) {
    const PlayerStatusSnapshot& s = c.m.status;
    if (!s.context_hint[0]) return;
    c.sprite(SkinSprite::MenuHintBox, 8, y, 304, 37);
    c.out.skinTextCentered(c.skin, SkinFont::Body, 22, 276, y + 11, s.context_hint, c.hud_text);
}

void quickSlots(const Ctx& c, int x0, int y, int step) {
    const EquipmentSnapshot& e = c.m.equipment;
    if (!e.quick_supported) return;
    for (int q = 0; q < kQuickSlotCount; ++q) {
        const int x = x0 + q * step;
        if (q == e.active_quick) c.sprite(SkinSprite::MenuCursorIcon, x - 2, y - 1, 32, 37);
        c.sprite(SkinSprite::SlotFrameItemT, x, y, 28, 35);
        if (e.quick[q].valid()) itemPicture(c, e.quick[q], x + 1, y + 2, 26, 29, IconSize::Top);
        else c.sprite(SkinSprite::SlotEmptyT, x + 2, y + 4, 24, 25);
        if(e.quick[q].valid()) {
            Line count;count.quantity(questCount(c.m,e.quick[q]));
            c.out.skinText(c.skin,SkinFont::Small,x+30,y+22,count.c_str(),questCount(c.m,e.quick[q])?c.text:c.dim,step-32);
        }
        c.out.hit(x - 2, y - 2, step, 40, HitKind::QuickSlot, uint16_t(q));
    }
}

// The other slot of a hand, small, in a w x h box: its item, else the original empty-slot plate.
// Drawn on the hand's swap button (HitKind::SwapHand), which a tap swaps in.
void otherHandSlot(const Ctx& c, bool left, int x, int y, int w, int h) {
    const EquipmentSnapshot& e = c.m.equipment;
    const int first = left ? int(EquipSlot::LeftHand1) : int(EquipSlot::RightHand1);
    const EquipSlotState& s = e.slots[first + ((left ? e.active_left : e.active_right) ? 0 : 1)];
    if (!s.supported) return;
    const int icon = slotIcon(c.skin, s, IconSize::List);
    if (s.item.valid()) itemPicture(c, s.item, x, y, w, h, IconSize::List);
    else if (icon >= 0) c.out.sprite(x, y, w, h, icon, kWhite);
    else c.sprite(SkinSprite::SlotEmptyT, x, y, w, h);
}

// Classic keeps the hand frames on the upper screen, so its dashboard gets one swap button per hand
// (left hand on the left, as in the original cluster): the hand's frame with the active item, the
// slot ("Right 1"), the item's name, and the other slot small at the right.
void handButtons(const Ctx& c, int y) {
    const EquipmentSnapshot& e = c.m.equipment;
    constexpr int kW = 148, kH = 36;
    for (int hand = 0; hand < 2; ++hand) {
        const bool left = hand == 0;
        const int x = 8 + hand * 156;
        const unsigned active = (left ? e.active_left : e.active_right) ? 1 : 0;
        const EquipSlotState& s = e.slots[(left ? int(EquipSlot::LeftHand1) : int(EquipSlot::RightHand1)) + int(active)];
        c.sprite(left ? SkinSprite::SlotFrameLT : SkinSprite::SlotFrameRT, x, y, 28, 35);
        const int icon = slotIcon(c.skin, s, IconSize::Top);
        if (s.item.valid()) itemPicture(c, s.item, x + 1, y + 2, 26, 29, IconSize::Top);
        else if (icon >= 0) c.out.sprite(x + 1, y + 2, 26, 29, icon, kWhite);
        else c.sprite(SkinSprite::SlotEmptyT, x + 2, y + 4, 24, 25);
        Line slot;
        slot.add(left ? "Left " : "Right ").num(active + 1);
        c.out.skinText(c.skin, SkinFont::Small, x + 32, y + 3, slot.c_str(), c.dim, kW - 58);
        Line name;
        if (s.item.valid()) name.item(c.m.catalog, s.item);
        else name.add(s.label[0] ? s.label : "Empty");
        c.out.skinText(c.skin, SkinFont::Small, x + 32, y + 19, name.c_str(), c.text, kW - 58);
        otherHandSlot(c, left, x + kW - 22, y + 7, 20, 22);
        c.out.hit(x, y, kW, kH, HitKind::SwapHand, left ? 1 : 0);
    }
}

// The attuned spell row (shown once a spell is attuned): name and uses; a tap selects the next spell.
void spellRow(const Ctx& c, int x, int y, int w) {
    const EquipmentSnapshot& e = c.m.equipment;
    if (!e.spell.valid()) return;
    // The school before the colon does not fit beside the uses.
    Line name, row;
    name.item(c.m.catalog, e.spell);
    const char* colon = std::strchr(name.c_str(), ':');
    row.add(colon && colon[1] == ' ' ? colon + 2 : name.c_str()).add("  ").num(e.spell_uses).add('/').num(e.spell_max);
    if (e.spell_count > 1) row.add("  >");
    c.out.skinText(c.skin, SkinFont::Small, x, y, row.c_str(), e.spell_uses ? c.hud_text : c.dim, w);
    if (e.spell_count > 1) c.out.hit(x - 2, y - 3, w + 4, 18, HitKind::SwapHand, 2);
}

// One hand <-> two hands, at the top right of the touch screen: the thumb of A/B/X/Y reaches it. The label says what a tap does.
void gripButton(const Ctx& c) {
    if (!c.m.equipment.can_two_hand) return;
    constexpr int kX = 236, kY = 2, kW = 80, kH = 27;
    c.sprite(SkinSprite::MenuCursorRow, kX, kY, kW, kH);
    c.out.skinTextCentered(c.skin, SkinFont::Small, kX, kW, kY + 7, c.m.equipment.two_hands ? "One hand" : "Two hands", c.text);
    c.out.hit(kX, kY, kW, kH, HitKind::SwapHand, 3);
}

void dashboard(const Ctx& c) {
    const UiModel& m = c.m;
    const PlayerStatusSnapshot& s = m.status;
    Line state;
    state.add(activityName(s.activity,s.action));
    if (s.guarding) state.add("  Guard");
    if (s.locked_on) state.add("  Locked on");
    if (m.hud_layout == HudLayout::Adapted) {
        // Reuse source equipment frames/icons in a compact two-hand row, leaving
        // the full-width quick panel its own non-overlapping touch region.
        for(unsigned hand=0;hand<2;++hand) {
            const unsigned slot=hand?m.equipment.active_right:2+m.equipment.active_left;
            const int hx=12+int(hand)*66;
            c.sprite(hand?SkinSprite::SlotFrameRC:SkinSprite::SlotFrameLC,hx,34,54,66);
            if(m.equipment.slots[slot].item.valid())itemPicture(c,m.equipment.slots[slot].item,hx+4,40,46,52,IconSize::Cluster);
            // The frame is the hand's swap button; the other slot sits small in its corner.
            otherHandSlot(c,!hand,hx+34,78,18,20);
            c.out.hit(hx,34,54,66,HitKind::SwapHand,uint16_t(hand?0:1));
        }
        const ItemRef active=m.equipment.quick[m.equipment.active_quick];
        const int x = 164;
        if (active.valid()) {
            Line name;
            name.item(m.catalog, active);
            c.out.skinText(c.skin, SkinFont::Body, x, 44, name.c_str(), kWhite, kBottomWidth - x - 8);
        }
        c.out.skinText(c.skin, SkinFont::Small, x, 62, state.c_str(), c.dim, kBottomWidth - x - 8);
        if (!m.equipment.ranged) spellRow(c, 164, 76, 148);
        quickSlots(c, 12, 116, 60);
        // Touch selects only the explicitly displayed quick slot; use remains Down.
    } else {
        c.out.skinText(c.skin, SkinFont::Body, 14, 12, state.c_str(), c.text, kBottomWidth - (m.equipment.can_two_hand ? 104 : 28));
        c.sprite(SkinSprite::MenuListLine, kListX, 30, kListW, 6);
        const EquipmentSnapshot& e = m.equipment;
        if (e.quick_supported) {
            quickSlots(c, 62, 46, 42);
            const ItemRef active = e.quick[e.active_quick];
            if (active.valid()) {
                Line name;
                name.item(m.catalog, active).add("  ").quantity(questCount(m, active));
                c.out.skinTextCentered(c.skin, SkinFont::Body, 14, kBottomWidth - 28, 92, name.c_str(), kWhite);
            }
        } else {
            c.out.skinTextCentered(c.skin, SkinFont::Body, 14, kBottomWidth - 28, 60, "No quick items in this game yet",
                                   c.dim);
        }
        c.sprite(SkinSprite::MenuListLine, kListX, 112, kListW, 6);
        handButtons(c, 119);
        spellRow(c, 12, 157, kBottomWidth - 24);
    }
    if(m.hud_layout==HudLayout::Adapted) {
        const HudState::EnemyHealth* target=nullptr;
        for(unsigned i=0;i<m.hud.enemy_count;++i)if(m.hud.enemies[i].locked){target=&m.hud.enemies[i];break;}
        if(target||m.hud.boss_visible) {
            Line health;health.add(target?"Target HP ":"Boss HP ").num(target?target->hp.value:m.hud.boss_hp)
                .add('/').num(target?target->hp.max:m.hud.boss_hp_max);
            c.out.skinText(c.skin,SkinFont::Small,164,96,health.c_str(),c.hud_text,148);
        }
    }
    if(m.equipment.ranged) {
        Line ammo;ammo.item(m.catalog,m.equipment.ammo).add(" ").quantity(m.equipment.ammo_quantity);
        c.out.skinText(c.skin,SkinFont::Small,164,76,ammo.c_str(),m.equipment.ammo_quantity?c.hud_text:c.dim,148);
        Line rating;rating.add("AR ").num(m.equipment.ranged_attack)
            .add(m.equipment.under_stats?"  Stats too low":"").add(m.equipment.ranged_two_hands?"  Two hands - shield inactive":"");
        c.out.skinTextCentered(c.skin,SkinFont::Small,8,304,158,rating.c_str(),c.dim);
    }
    gripButton(c);
    if(!s.context_hint[0]) {
        const auto& e=m.equipment;const bool r=m.remastered_controls;
        const bool left_shoots=e.two_hands?e.crossbow_right:e.crossbow_left;  // both hands on one crossbow: either button
        c.out.skinTextCentered(c.skin,SkinFont::Small,8,304,174,
            e.ranged_two_hands?(r?"R draw/release - L aim - ZR arrows":"R draw/release - L aim - Y arrows"):
            e.crossbow_right?(left_shoots?(r?"R/L shoot   ZR bolts   A evade":"R/L shoot   Y bolts   A evade"):r?"R shoot   L guard   ZR bolts":"R shoot   L guard   Y bolts"):
            left_shoots?(r?"R/ZR attack   L shoot   A evade":"R/Y attack   L shoot   A evade"):
            r?"R/ZR attack   L guard   A evade":"R/Y attack   L guard   A evade",c.dim);
        c.out.skinTextCentered(c.skin,SkinFont::Small,8,304,188,r?"X lock-on  Y use  D-pad: item, spell, hands":"Up lock-on  Down use  X next item",c.dim);
    }
    hint(c, 164);
    menuButtons(c, 206);
}

}  // namespace

int gaugeLength(int full, int32_t max, int32_t full_at) {
    if (full <= 0) return 0;
    const int shortest = std::max(1, full / 8);
    if (max <= 0 || full_at <= 0) return shortest;
    const int64_t length = int64_t(full) * max / full_at;
    return int(std::max<int64_t>(shortest, std::min<int64_t>(full, length)));
}

void buildHud(const UiModel& m, const UiSkin& skin, UiDrawList& out) {
    const Ctx c(m, skin, out);
    const HudState& h = m.hud;
    bar(c, h.hp, SkinPlace::HudBarBgHp, SkinPlace::HudHpPlate, SkinPlace::HudHpFrame, SkinPlace::HudHpEnd,
        SkinSprite::HudHpFill, kHpGaugeFullAt);
    bar(c, h.stamina, SkinPlace::HudBarBgSt, SkinPlace::HudStPlate, SkinPlace::HudStFrame, SkinPlace::HudStEnd,
        SkinSprite::HudStFill, kStaminaGaugeFullAt);
    if ((h.hp.supported || h.stamina.supported) && skin.sprite(SkinSprite::HudBarStart)) {
        SkinRect r;
        if (skin.place(SkinPlace::HudBarStart, &r)) c.sprite(SkinSprite::HudBarStart, r.x, r.y, r.w, r.h);
    }
    if(m.status.humanity.supported) {
        SkinRect r;
        if(skin.place(SkinPlace::HudBarStart,&r) && r.x>24) {
            Line amount;amount.add("H: ").num(m.status.humanity.value);
            c.out.skinTextRight(skin,SkinFont::Small,r.x-5,r.y+2,amount.c_str(),
                m.status.form_supported && !m.status.human?c.dim:c.hud_text,r.x-9);
        }
    }
    if (m.hud_layout == HudLayout::Classic) {
        const ItemRef active = slotCluster(c, true);
        SkinRect r;
        if (active.valid() && skin.place(SkinPlace::HudItemName, &r)) {
            Line name;
            name.item(m.catalog, active);
            out.skinText(skin, SkinFont::Small, r.x, r.y - 2, name.c_str(), kWhite, r.w + 40);
        }
    }
    // Both layouts use the original souls plate on the upper screen. Adapted moves only the
    // equipment cluster to the touchscreen; the authoritative currency must remain visible.
    souls(c);
    ailmentStatus(c);
    drawProjectileLines(h,out);
    if (h.loot_visible) {
        out.rect(h.loot_x - 4, h.loot_y - 1, 9, 3, 0xFFE4D0B0u);
        out.rect(h.loot_x - 1, h.loot_y - 5, 3, 10, 0xFFFFF0D8u);
    }
    if (h.recovery_visible) {
        out.rect(h.recovery_x - 5, h.recovery_y - 2, 11, 4, 0xFF50B040u);
        out.rect(h.recovery_x - 2, h.recovery_y - 6, 4, 12, 0xFF80DF70u);
    }
    bossBar(c);
    enemyHealth(c);
    lockOn(c);
    notice(c);
    message(c);
}

void buildLower(const UiModel& m, const UiSkin& skin, UiDrawList& out) {
    const Ctx c(m, skin, out);
    backdrop(c);
    switch (m.screen) {
        case UiScreen::Dashboard: dashboard(c); return;
        case UiScreen::Inventory: inventory(c); break;
        case UiScreen::Equipment: equipment(c); break;
        case UiScreen::Status: status(c); break;
        case UiScreen::System: buildSystem(m,out);header(c,SkinSprite::Count,"System");break;
    }
    if (m.popup != PopupKind::None) popup(c);
}

void buildLevelUp(const UiModel& m,UiDrawList& out) {
    const auto& d=m.leveling;const UiSkin* skin=m.skin;
    const uint32_t ink=skin?skin->color(SkinColor::MenuText,layout::kText):layout::kText;
    const uint32_t changed=rgba(135,190,235),dim=rgba(155,151,140);
    out.rect(0,0,320,240,rgba(14,13,11));
    if(skin)Ctx(m,*skin,out).sprite(SkinSprite::MenuBackdrop,0,0,320,240);
    auto text=[&](int x,int y,const char* t,uint32_t color,int width) {
        if(skin)out.skinText(*skin,SkinFont::Small,x,y,t,color,width);
        else out.text(x,y,t,color,width);
    };
    auto line=[&](int x,int y,const char* label,unsigned a,unsigned b,int width) {
        char buf[64];std::snprintf(buf,sizeof(buf),"%s %u > %u",label,a,b);text(x,y,buf,a!=b?changed:ink,width);
    };
    if(skin)out.sprite(9,5,20,20,skin->spriteIndex(SkinSprite::MenuEmblemStatus),rgba(255,255,255));
    text(34,8,"Level Up",ink,104);
    line(140,8,"Lv",d.level,d.next_level,168);
    char buf[96];std::snprintf(buf,sizeof(buf),"Souls %lu  Cost %lu",(unsigned long)d.souls,(unsigned long)d.cost);
    text(12,25,buf,d.affordable?ink:rgba(225,120,100),296);
    std::snprintf(buf,sizeof(buf),"Remaining %lu",(unsigned long)(d.affordable?d.souls-d.cost:0));
    text(12,39,buf,d.affordable?ink:rgba(225,120,100),296);
    out.rect(12,54,296,1,dim);
    static const char* names[]={"Vitality","Attunement","Endurance","Strength","Dexterity","Resistance","Intelligence","Faith"};
    for(unsigned i=0;i<8;++i) {
        const int y=60+int(i)*16;
        if(m.level_cursor==i) {
            if(skin)out.sprite(8,y-2,150,17,skin->spriteIndex(SkinSprite::MenuCursorRow),rgba(85,62,30));
            else out.rect(8,y-2,150,17,rgba(74,58,28));
        }
        text(13,y,names[i],ink,88);
        std::snprintf(buf,sizeof(buf),"%u > %u",d.base[i],d.pending[i]);text(105,y,buf,d.base[i]!=d.pending[i]?changed:ink,50);
    }
    line(166,60,"HP",d.hp,d.next_hp,144);
    line(166,76,"SP",d.stamina,d.next_stamina,144);
    std::snprintf(buf,sizeof(buf),"Load %.0f > %.0f",d.load,d.next_load);text(166,92,buf,d.load!=d.next_load?changed:ink,144);
    text(166,108,"Roll",ink,144);std::snprintf(buf,sizeof(buf),"%s > %s",loadClassName(d.roll),loadClassName(d.next_roll));text(166,122,buf,d.roll!=d.next_roll?changed:ink,144);
    line(166,139,"ATK",unsigned(d.attack),unsigned(d.next_attack),144);
    line(166,155,"DEF",unsigned(d.defense),unsigned(d.next_defense),144);
    text(166,172,"Spells unavailable",dim,144);
    if(m.level_cursor==8)out.rect(10,189,300,19,rgba(74,58,28));
    text(14,192,"Confirm allocation",d.cost&&d.affordable?ink:dim,290);
    text(12,214,"Up/Down select   Left/Right adjust",ink,296);
    text(12,228,"A confirm   B cancel",ink,296);
    if(m.level_confirm) {
        // The source message-box sprite has transparent/feathered areas. Hide the
        // attribute rows beneath this modal before drawing its original decoration.
        out.rect(22,74,276,93,rgba(22,20,17));
        if(skin)out.sprite(22,74,276,93,skin->spriteIndex(SkinSprite::MsgBox),rgba(255,255,255));
        std::snprintf(buf,sizeof(buf),"Spend %lu souls?",(unsigned long)d.cost);text(38,92,buf,ink,248);
        text(50,127,m.level_yes?"> Yes":"  Yes",m.level_yes?changed:ink,90);
        text(190,127,m.level_yes?"  No":"> No",m.level_yes?ink:changed,90);
        text(38,151,"A choose   B back",ink,248);
    }
}

void buildService(const UiModel& m,UiDrawList& out) {
    constexpr int kRowTop=32,kRow=22,kLeft=22,kRight=306,kDetail=kRowTop+kRow*ServiceSnapshot::kRows+8;
    const auto& s=m.service;const UiSkin* skin=m.skin;
    const uint32_t ink=skin?skin->color(SkinColor::MenuText,layout::kText):layout::kText;
    const uint32_t dim=rgba(125,120,110),marked=rgba(135,190,235);
    out.rect(0,0,320,240,rgba(14,13,11));
    // Sprites in the tint menu.drb gives them: the cursor row is plain white in the texture.
    if(skin)Ctx(m,*skin,out).sprite(SkinSprite::MenuBackdrop,0,0,320,240);
    const auto text=[&](int x,int y,const char* t,uint32_t color,int width) {
        if(skin)out.skinText(*skin,SkinFont::Small,x,y,t,color,width);
        else out.text(x,y,t,color,width);
    };
    const auto right=[&](int x,int y,const char* t,uint32_t color) {
        if(skin)out.skinTextRight(*skin,SkinFont::Small,x,y,t,color);
        else out.textRight(x,y,t,color);
    };
    const auto width=[&](const char* t){return skin?skin->textWidth(SkinFont::Small,t):textWidth(t);};
    text(12,9,s.title,ink,150);
    right(kRight+2,9,s.status,ink);
    out.rect(12,26,296,1,dim);
    for(int r=0;r<s.rows;++r) {
        const auto& row=s.row[r];const int y=kRowTop+r*kRow;
        if(r==s.cursor) {
            if(skin)Ctx(m,*skin,out).sprite(SkinSprite::MenuCursorRow,kLeft-4,y,kRight-kLeft+8,kRow);
            else out.rect(kLeft-4,y,kRight-kLeft+8,kRow,rgba(74,58,28));
        }
        int x=kLeft+2;
        if(row.item.valid()) {
            if(skin){const Ctx c(m,*skin,out);itemPicture(c,row.item,x,y+1,18,20,IconSize::List);}
            else drawItemIcon(out,m.catalog,row.item,x,y+3);
            x+=24;
        }
        Line name;
        if(!row.text[0])name.item(m.catalog,row.item);
        const uint32_t color=row.dim?dim:row.marked?marked:ink;
        const int value=row.value[0]?width(row.value)+10:0;
        text(x,y+5,row.text[0]?row.text:name.c_str(),color,kRight-x-value);
        if(value)right(kRight-2,y+5,row.value,color);
        out.hit(kLeft-4,y,kRight-kLeft+8,kRow,HitKind::ServiceRow,uint16_t(r));
    }
    if(!s.total)text(kLeft,kRowTop+5,s.empty,dim,kRight-kLeft);
    if(s.total>s.rows && s.rows) {
        const int h=kRow*ServiceSnapshot::kRows,thumb=std::max(10,h*s.rows/s.total);
        out.rect(9,kRowTop+(h-thumb)*s.first/(s.total-s.rows),3,thumb,ink);
        out.hit(0,kRowTop,kLeft-4,h/2,HitKind::ScrollUp,0);
        out.hit(0,kRowTop+h/2,kLeft-4,h-h/2,HitKind::ScrollDown,0);
    }
    out.rect(12,kDetail-4,296,1,dim);
    const char* lines[3]{};int lengths[3]{};bool more=false;
    const int count=skin?wrapSkinText(*skin,SkinFont::Small,s.detail,292,3,lines,lengths,&more):
                         wrapText(s.detail,292/UiDrawList::kGlyph,3,lines,lengths,&more);
    for(int i=0;i<count;++i) {
        const bool cut=more && i==count-1;
        if(skin)out.skinTextSpan(*skin,SkinFont::Small,14,kDetail+i*14,lines[i],lengths[i],ink,cut);
        else out.textSpan(14,kDetail+i*14,lines[i],lengths[i],ink,cut);
    }
    Line hint;hint.add("A ").add(s.pick[0]?s.pick:"Select");
    text(14,226,hint.c_str(),ink,110);
    text(132,226,"B Back",ink,60);
    out.hit(124,218,72,22,HitKind::ServiceBack,0);
    if(s.total>s.rows)right(kRight+2,226,"Left/Right page",dim);
}

void buildDialoguePanel(const DialogueSnapshot& d, const UiSkin& skin, UiDrawList& out) {
    if (!d.active) return;
    const UiModel empty{};
    const Ctx c(empty, skin, out);
    if(d.vertical_choices && d.choice_count) {
        const int box=skin.spriteIndex(SkinSprite::MsgBox);
        if(box>=0)out.sprite(0,0,kBottomWidth,kBottomHeight,box,c.tint(SkinSprite::MsgBox));
        else out.rect(0,0,kBottomWidth,kBottomHeight,rgba(0,0,0,240));
        out.skinText(skin,SkinFont::Small,14,14,d.speaker,skin.color(SkinColor::MenuText,c.text),292);
        // Two-choice purchase confirmation reserves eight wrapped body rows.
        // Keep the three-choice menu/shop geometry unchanged. At 320x240 the
        // last body row ends before the buttons and the bottom input hint.
        const int count=d.choice_count>3?3:d.choice_count;
        const int choice_y=count==2?168:118;
        const char* lines[8]{};int lengths[8]{};bool truncated=false;
        const int rows=wrapSkinText(skin,SkinFont::Body,d.text,292,d.quantity_controls?6:count==2?8:4,lines,lengths,&truncated);
        for(int i=0;i<rows;++i)out.skinTextSpan(skin,SkinFont::Body,14,38+i*15,lines[i],lengths[i],kWhite,truncated&&i==rows-1);
        if(d.quantity_controls) {
            c.sprite(SkinSprite::MenuHintBox,14,136,140,25);
            c.sprite(SkinSprite::MenuHintBox,166,136,140,25);
            out.skinText(skin,SkinFont::Small,50,143,"- Quantity",c.text,100);
            out.skinText(skin,SkinFont::Small,198,143,"+ Quantity",c.text,100);
            out.hit(14,136,140,25,HitKind::DialogueAction,3);
            out.hit(166,136,140,25,HitKind::DialogueAction,4);
        }
        for(int i=0;i<count;++i) {
            const int y=choice_y+i*30;const bool selected=i==d.selected_choice;
            c.sprite(selected?SkinSprite::MenuCursorRow:SkinSprite::MenuHintBox,14,y,292,25);
            out.skinText(skin,SkinFont::Small,22,y+7,d.choices[i],selected?c.text:c.dim,276);
            out.hit(14,y,292,25,HitKind::DialogueAction,uint16_t(i));
        }
        out.skinText(skin,SkinFont::Small,14,228,"D-pad/touch choose  A confirm  B back",c.hud_text,292);
        return;
    }
    constexpr int x = 0, y = 142, w = kBottomWidth, h = 98;
    const int box = skin.spriteIndex(SkinSprite::MsgBox);
    if (box >= 0) out.sprite(x, y, w, h, box, c.tint(SkinSprite::MsgBox));
    else out.rect(x, y, w, h, rgba(0, 0, 0, 220));

    out.skinText(skin, SkinFont::Small, 14, 148, d.speaker[0] ? d.speaker : "Oscar",
                 skin.color(SkinColor::MenuText, c.text), w - 28);
    const char* starts[4]{};
    int lengths[4]{};
    bool truncated = false;
    const int rows = wrapSkinText(skin, SkinFont::Body, d.text, w - 28, 3, starts, lengths, &truncated);
    for (int i = 0; i < rows; ++i)
        out.skinTextSpan(skin, SkinFont::Body, 14, 163 + i * 15, starts[i], lengths[i], kWhite,
                         truncated && i == rows - 1);

    if (d.choice_count) {
        const int count = d.choice_count > 3 ? 3 : d.choice_count;
        const int by = 207, gap = 8, bw = (w - 28 - gap * (count - 1)) / count;
        for (int i = 0; i < count; ++i) {
            const int bx = 14 + i * (bw + gap);
            const uint32_t color = i == d.selected_choice ? skin.color(SkinColor::MenuText, kWhite)
                                                           : skin.color(SkinColor::HudText, c.dim);
            c.sprite(i == d.selected_choice ? SkinSprite::MenuCursorRow : SkinSprite::MenuHintBox, bx, by, bw, 20);
            out.skinTextCentered(skin, SkinFont::Small, bx + 4, bw - 8, by + 4, d.choices[i], color);
            out.hit(bx, by, bw, 20, HitKind::DialogueAction, uint16_t(i));
        }
        out.skinText(skin, SkinFont::Small, 14, 229, "D-pad/touch choose  A confirm  B end", c.hud_text,
                     w - 28);
    } else {
        out.skinTextRight(skin, SkinFont::Small, w - 14, 229,
                          d.cancelable ? "A/touch continue  B end" : "A/touch continue", c.hud_text, w - 28);
        out.hit(8, 142, w - 16, h, HitKind::DialogueAction, 0);
    }
}

}  // namespace ds::ui::original
