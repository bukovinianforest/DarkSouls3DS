#include "ui_icons.h"
#include "ui_layout.h"
#include "ui_views.h"
#include "ui_skin.h"

namespace ds::ui {

using namespace layout;

Line& Line::add(const char* s) {
    while (s && *s && len_ + 1 < int(sizeof(buf_))) buf_[len_++] = *s++;
    buf_[len_] = 0;
    return *this;
}

Line& Line::add(char c) {
    if (len_ + 1 < int(sizeof(buf_))) buf_[len_++] = c;
    buf_[len_] = 0;
    return *this;
}

Line& Line::num(int64_t v) {
    char tmp[24];
    int n = 0;
    const bool neg = v < 0;
    uint64_t u = neg ? uint64_t(-(v + 1)) + 1 : uint64_t(v);
    do {
        tmp[n++] = char('0' + u % 10);
        u /= 10;
    } while (u && n < int(sizeof(tmp)));
    if (neg) add('-');
    while (n) add(tmp[--n]);
    return *this;
}

Line& Line::quantity(uint32_t q) {
    add('x');
    if (q > 99999) return num(99999).add('+');
    return num(q);
}

Line& Line::item(const ItemCatalog* catalog, ItemRef item) {
    if (const ItemInfo* info = catalog ? catalog->find(item) : nullptr)
        if (info->name && info->name[0]) return add(info->name);
    switch (item.space) {
        case ItemSpace::Goods: add("Goods "); break;
        case ItemSpace::Weapon: add("Weapon "); break;
        case ItemSpace::Armor: add("Armor "); break;
        case ItemSpace::Ring: add("Ring "); break;
        default: return add("-");
    }
    return num(item.id);
}

void drawBar(UiDrawList& out, int x, int y, int w, int h, int32_t value, int32_t max, uint32_t color) {
    out.rect(x, y, w, h, kBarBack);
    if (max > 0 && value > 0) {
        const int fill = int(int64_t(w - 2) * (value > max ? max : value) / max);
        out.rect(x + 1, y + 1, fill, h - 2, color);
    }
    out.frame(x, y, w, h, kBorder);
}

void drawItemIcon(UiDrawList& out, const ItemCatalog* catalog, ItemRef item, int x, int y) {
    const ItemInfo* info = catalog ? catalog->find(item) : nullptr;
    const ItemCategory cat = info ? info->category : categoryOf(catalog, item);
    out.icon(x, y, info ? info->icon : uint16_t(kIconNone), categorySymbol(cat), kIconTint);
}

void drawScrollColumn(UiDrawList& out, int y, int h, int first, int visible, int total) {
    out.rect(kScrollX, y, kScrollW, h, kPanel);
    const bool up = first > 0, down = first + visible < total;
    const char kUp[2] = {char(0x1E), 0}, kDown[2] = {char(0x1F), 0};
    out.text(kScrollX + 6, y + 4, kUp, up ? kText : kTextDisabled);
    out.text(kScrollX + 6, y + h - 12, kDown, down ? kText : kTextDisabled);
    if (total > visible && visible > 0) {
        const int track = h - 32;
        int thumb = track * visible / total;
        thumb = thumb < 6 ? 6 : thumb;
        const int pos = (track - thumb) * first / (total - visible);
        out.rect(kScrollX + 8, y + 16 + pos, 4, thumb, kBorder);
    }
    out.hit(kScrollX, y, kScrollW, h / 2, HitKind::ScrollUp, 0);
    out.hit(kScrollX, y + h / 2, kScrollW, h - h / 2, HitKind::ScrollDown, 0);
}

void buildMenuHeader(const UiModel& m, UiDrawList& out) {
    static const char* const kTabs[kMenuTabCount] = {"ITEMS", "EQUIP", "STATUS", "SYSTEM"};
    out.rect(0, 0, kBottomWidth, kTabsH, kPanel);
    const int active = int(m.screen) - 1;
    for (int i = 0; i < kMenuTabCount; ++i) {
        const int x = 4 + i * (kTabW + 4);
        if (i == active) {
            out.rect(x, 2, kTabW, kTabsH - 2, kPanelLight);
            out.rect(x, kTabsH - 2, kTabW, 2, kAccent);
        }
        out.text(x + (kTabW - textWidth(kTabs[i])) / 2, 7, kTabs[i], i == active ? kText : kTextDim);
        if(!m.quit_confirm)out.hit(x, 0, kTabW, kTabsH, HitKind::Tab, uint16_t(i));
    }
    out.text(kCloseX + 10, 7, "X", kTextDim);
    out.hit(kCloseX, 0, kCloseW, kTabsH, HitKind::CloseMenu, 0);
    out.rect(0, kTabsH, kBottomWidth, 1, kBorder);
}

void buildSystem(const UiModel& m,UiDrawList& out) {
    // Reuse the loaded source skin/font. The 320x240 layout and application exit
    // are adaptations; no unimplemented settings or guessed source icon binding.
    const UiSkin* skin=m.skin;
    const uint32_t ink=skin?skin->color(SkinColor::MenuText,kText):kText;
    if(!skin)out.rect(0,0,320,240,kBackground);
    auto label=[&](int x,int y,int w,const char* s) {
        if(skin)out.skinTextCentered(*skin,SkinFont::Body,x,w,y,s,ink);
        else out.text(x+(w-textWidth(s))/2,y,s,ink,w);
    };
    auto sprite=[&](SkinSprite id,int x,int y,int w,int h) {
        if(const auto* source=skin->sprite(id))out.sprite(x,y,w,h,skin->spriteIndex(id),source->tint);
    };
    auto button=[&](int x,int y,int w,const char* s,bool selected,HitKind kind,unsigned index) {
        if(skin){
            if(selected)sprite(SkinSprite::MenuCursorRow,x,y,w,30);
            else sprite(SkinSprite::MenuListLine,x+2,y+27,w-4,3);
        }
        else {out.rect(x,y,w,30,kPanel);out.frame(x,y,w,30,selected?kAccent:kBorder);}
        label(x,y+8,w,s);out.hit(x,y,w,30,kind,uint16_t(index));
    };
    if(m.quit_confirm) {
        if(skin)sprite(SkinSprite::MsgBox,12,60,296,126);
        label(20,78,280,"Quit the game?");
        label(20,104,280,"Your progress will be saved.");
        button(40,142,110,"YES",m.quit_yes,HitKind::QuitChoice,1);
        button(170,142,110,"NO",!m.quit_yes,HitKind::QuitChoice,0);
    } else {
        button(28,82,264,"Quit Game",true,HitKind::QuitGame,0);
        label(20,128,280,"Save progress and close the game.");
    }
    label(20,214,280,"A: Select     B: Back");
}

const char* popupLabel(const UiModel& m, const PopupEntry& e, Line* line) {
    switch (e.kind) {
        case CommandKind::Activate:return line->add("Use this hand slot").c_str();
        case CommandKind::Use: return line->add("Use").c_str();
        case CommandKind::Ammo:return line->add("Select ammunition").c_str();
        case CommandKind::Equip:
            line->add("Equip");
            if (e.enabled) line->add(" (").add(slotName(EquipSlot(e.slot))).add(')');
            else line->add(" (no slot)");
            return line->c_str();
        case CommandKind::QuickSlot:
            if (!e.enabled) return line->add("Quick slot (none)").c_str();
            return line->add("Assign quick slot...").c_str();
        case CommandKind::Assign:
            line->add("Slot ").num(e.slot+1).add(": ");
            if(m.equipment.quick[e.slot].valid())line->item(m.catalog,m.equipment.quick[e.slot]);
            else line->add("Empty");
            return line->c_str();
        case CommandKind::Remove: return line->add("Remove ").item(m.catalog, e.item).c_str();
        case CommandKind::Pick: return line->item(m.catalog, e.item).c_str();
        default:
            return line->add(m.popup == PopupKind::EquipPicker ? "Nothing fits this slot" : "No actions").c_str();
    }
}

void buildPopup(const UiModel& m, UiDrawList& out) {
    out.hit(0, 0, kBottomWidth, kBottomHeight, HitKind::PopupBackground, 0);  // a tap outside closes it
    const int rows = m.popup_count < kPopupRows ? m.popup_count : kPopupRows;
    const bool scroll = m.popup_count > kPopupRows;
    const int title_h = 16;
    const int h = title_h + rows * kPopupRowH + 4;
    const int y = kListY + 4;
    out.rect(kPopupX - 2, y - 2, kPopupW + 4, h + 4, rgba(0, 0, 0, 160));
    out.rect(kPopupX, y, kPopupW, h, kPanelLight);
    out.frame(kPopupX, y, kPopupW, h, kAccent);
    out.text(kPopupX + 6, y + 5, m.popup == PopupKind::EquipPicker ? "Choose" : "Item", kTextDim);
    const int row_w = kPopupW - (scroll ? 20 : 4);
    for (int r = 0; r < rows; ++r) {
        const int i = m.popup_scroll + r;
        if (i >= m.popup_count) break;
        const PopupEntry& e = m.popup_entries[i];
        const int ry = y + title_h + r * kPopupRowH;
        if (i == m.popup_cursor) {
            out.rect(kPopupX + 2, ry, row_w, kPopupRowH - 1, kSelection);
            out.rect(kPopupX + 2, ry, 2, kPopupRowH - 1, kAccent);
        }
        Line line;
        out.text(kPopupX + 8, ry + 5, popupLabel(m, e, &line), e.enabled ? kText : kTextDisabled, row_w - 10);
        out.hit(kPopupX, ry, row_w, kPopupRowH, HitKind::Command, uint16_t(i));
    }
    if (scroll) {
        const int sx = kPopupX + kPopupW - 18, sy = y + title_h, sh = rows * kPopupRowH;
        const char kUp[2] = {char(0x1E), 0}, kDown[2] = {char(0x1F), 0};
        out.text(sx + 5, sy + 2, kUp, m.popup_scroll > 0 ? kText : kTextDisabled);
        out.text(sx + 5, sy + sh - 10, kDown, m.popup_scroll + rows < m.popup_count ? kText : kTextDisabled);
        out.hit(sx, sy, 18, sh / 2, HitKind::ScrollUp, 1);
        out.hit(sx, sy + sh / 2, 18, sh - sh / 2, HitKind::ScrollDown, 1);
    }
}

}  // namespace ds::ui
