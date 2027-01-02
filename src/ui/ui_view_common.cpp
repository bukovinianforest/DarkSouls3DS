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

const char* upscalerLabel(uint8_t upscaler) {
    static const char* const kNames[kUpscalerCount] = {"Off", "Nearest", "Bilinear", "PicaSharpen"};
    return upscaler < kUpscalerCount ? kNames[upscaler] : "Off";
}

const char* resolutionLabel(uint8_t resolution) {
    static const char* const kNames[kResolutionCount] = {"Dynamic", "90%", "80%", "70%", "60%", "50%"};
    return resolution < kResolutionCount ? kNames[resolution] : "80%";
}

namespace {
// One line of help for the selected System row (the original's menu shows such a line under the list).
const char* systemHelp(const GraphicsSnapshot& g, uint8_t row) {
    if (row == kSystemQuit) return "Save progress and close the game.";
    if (row == kSystemContrast) return "Contrast and colour of the world (this session).";
    if (row == kSystemCamera) return "Right stick camera turn speed (this session).";
    if (row == kSystemControls) return "Remastered needs ZR and a second stick.";
    if (g.unavailable) return "Not enough video memory. Rendering stays native.";
    if (row == kSystemUpscaler) {
        switch (g.upscaler) {
            case kUpscalerNearest: return "Enlarges the world without smoothing.";
            case kUpscalerBilinear: return "Smooths the enlarged world.";
            case kUpscalerSharpen: return "Smooths, then sharpens edges slightly.";
            default: return "The world renders at full resolution.";
        }
    }
    if (g.upscaler == kUpscalerOff) return "Turn the upscaler on to choose a resolution.";
    return g.resolution == kResolutionDynamic ? "Lowers resolution only when the GPU lags."
                                              : "Renders the world smaller, then enlarges it.";
}
}  // namespace

void buildSystem(const UiModel& m,UiDrawList& out) {
    // Reuse the loaded source skin/font. The 320x240 layout, the graphics options and application
    // exit are adaptations: label left, value between the original's arrows on the right, a help line
    // in the original's hint box under the list.
    const UiSkin* skin=m.skin;
    const uint32_t ink=skin?skin->color(SkinColor::MenuText,kText):kText;
    const uint32_t dim=skin?((ink&0x00FFFFFFu)|(uint32_t(120)<<24)):kTextDim;
    if(!skin)out.rect(0,0,320,240,kBackground);
    auto label=[&](int x,int y,int w,const char* s) {
        if(skin)out.skinTextCentered(*skin,SkinFont::Body,x,w,y,s,ink);
        else out.text(x+(w-textWidth(s))/2,y,s,ink,w);
    };
    auto text=[&](SkinFont font,int x,int y,int w,const char* s,uint32_t color,bool centred) {
        if(skin){
            if(centred)out.skinTextCentered(*skin,font,x,w,y,s,color);
            else out.skinText(*skin,font,x,y,s,color,w);
        }
        else out.text(centred?x+(w-textWidth(s))/2:x,y,s,color,w);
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
        label(20,214,280,"A: Select     B: Back");
        return;
    }
    const GraphicsSnapshot& g=m.graphics;
    if(!g.supported) {
        button(28,82,264,"Quit Game",true,HitKind::QuitGame,0);
        label(20,128,280,"Save progress and close the game.");
        label(20,214,280,"A: Select     B: Back");
        return;
    }
    constexpr int kRowX=14,kRowW=292,kRowH=21,kValueX=170,kValueW=124;
    auto row=[&](int y,uint8_t index,const char* name,const char* value,bool enabled) {
        const bool selected=m.system_cursor==index;
        if(skin){
            if(selected)sprite(SkinSprite::MenuCursorRow,kRowX,y,kRowW,kRowH);
            sprite(SkinSprite::MenuListLine,kRowX+2,y+kRowH-2,kRowW-4,2);
        } else {
            out.rect(kRowX,y,kRowW,kRowH,selected?kPanelLight:kPanel);
            if(selected)out.frame(kRowX,y,kRowW,kRowH,kAccent);
        }
        text(SkinFont::Body,kRowX+10,y+4,kValueX-kRowX-14,name,ink,false);
        if(value) {
            if(enabled){
                if(skin){  // the original's arrows, in the menu text colour (their own tint is faint here)
                    out.sprite(kValueX,y+5,12,12,skin->spriteIndex(SkinSprite::MenuArrowBack),ink);
                    out.sprite(kValueX+kValueW-12,y+5,12,12,skin->spriteIndex(SkinSprite::MenuArrow),ink);
                }
                else {out.text(kValueX+2,y+4,"<",ink);out.text(kValueX+kValueW-8,y+4,">",ink);}
            }
            text(SkinFont::Body,kValueX+14,y+4,kValueW-28,value,enabled?ink:dim,true);
            out.hit(kRowX,y,kValueX-kRowX,kRowH,HitKind::SystemRow,index);
            out.hit(kValueX,y,kValueW/2,kRowH,HitKind::OptionPrev,index);
            out.hit(kValueX+kValueW/2,y,kRowX+kRowW-kValueX-kValueW/2,kRowH,HitKind::OptionNext,index);
        } else {
            out.hit(kRowX,y,kRowW,kRowH,HitKind::QuitGame,0);
        }
    };
    text(SkinFont::Small,kRowX+10,30,200,"Graphics",dim,false);
    const bool on=g.upscaler!=kUpscalerOff && !g.unavailable;
    row(40,kSystemUpscaler,"Upscaler",upscalerLabel(g.upscaler),true);
    row(61,kSystemResolution,"Resolution",on?resolutionLabel(g.resolution):"Native",on);
    static const char* const kContrasts[kContrastCount]={"Low","Medium","High"};
    row(82,kSystemContrast,"Contrast",kContrasts[g.contrast],true);
    text(SkinFont::Small,kRowX+10,104,200,"Game",dim,false);
    Line speed;speed.num(unsigned(cameraSpeedScale(m.camera_speed)*100+.5f)).add('%');
    row(113,kSystemCamera,"Camera speed",speed.c_str(),true);
    static const char* const kLayouts[kControlLayoutCount]={"Auto","Classic","Remastered"};
    row(134,kSystemControls,"Controls",kLayouts[m.control_layout],true);
    row(155,kSystemQuit,"Quit Game",nullptr,true);
    // Help line between the original's title rules, plus what the world renders at now (Dynamic
    // changes it as the controller steps).
    if(skin)sprite(SkinSprite::MenuTitleLine,kRowX,177,kRowW,3);
    else out.rect(kRowX,177,kRowW,1,kBorder);
    text(SkinFont::Small,kRowX+10,181,kRowW-20,systemHelp(g,m.system_cursor),ink,false);
    if(m.system_cursor<=kSystemResolution) {
        Line now;now.add("World ").num(g.world_width).add('x').num(g.world_height);
        now.add(g.world_width>=400?"  (native)":"  HUD native");
        text(SkinFont::Small,kRowX+10,193,kRowW-20,now.c_str(),dim,false);
    }
    if(skin)sprite(SkinSprite::MenuTitleLine2,kRowX,206,kRowW,2);
    else out.rect(kRowX,206,kRowW,1,kBorder);
    text(SkinFont::Small,20,216,280,"Left/Right: Change    A: Select    B: Back",ink,true);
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
