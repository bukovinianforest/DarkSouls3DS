#include "ui_layout.h"
#include "ui_views.h"

namespace ds::ui {

using namespace layout;

namespace {

struct RowView {
    const char* slot;
    ItemRef item;
    const char* label;  // the game's text when it has no item id
    bool supported;
    bool active;        // the selected quick slot
};

RowView rowAt(const UiModel& m, int row, Line* slot_text) {
    RowView v{};
    if (row < kEquipSlotCount) {
        const EquipSlotState& s = m.equipment.slots[row];
        v.slot = slotName(EquipSlot(row));
        v.item = s.item;
        v.label = s.label;
        v.supported = s.supported;
        v.active = row<4 && unsigned(row%2)==(row<2?m.equipment.active_right:m.equipment.active_left);
    } else {
        const int q = row - kEquipSlotCount;
        v.slot = slot_text->add("Quick ").num(q + 1).c_str();
        v.item = m.equipment.quick[q];
        v.label = "";
        v.supported = m.equipment.quick_supported && q<m.equipment.quick_capacity;
        v.active = v.supported && q == m.equipment.active_quick;
    }
    return v;
}

}  // namespace

void buildEquipment(const UiModel& m, UiDrawList& out) {
    out.rect(0, kTabsH + 1, kBottomWidth, kBottomHeight - kTabsH - 1, kBackground);
    out.text(kListX + 6, kSubY + 4, "Slot", kTextDim);
    out.text(kListX + 106, kSubY + 4, "Equipped", kTextDim);

    const int list_h = kListRows * kRowH;
    out.rect(kListX, kListY, kListW, list_h, kPanel);
    for (int r = 0; r < kListRows; ++r) {
        const int i = m.equip_scroll + r;
        if (i >= kEquipRows) break;
        Line slot_text;
        const RowView v = rowAt(m, i, &slot_text);
        const int y = kListY + r * kRowH;
        const bool sel = i == m.equip_cursor;
        if (sel) {
            out.rect(kListX, y, kListW, kRowH, kSelection);
            out.rect(kListX, y, 2, kRowH, kAccent);
        }
        out.text(kListX + 6, y + 5, v.slot, v.active ? kAccent : (v.supported ? kTextDim : kTextDisabled), 96);
        const int x = kListX + 106;  // "Right hand 1" (12 glyphs) fits
        if (!v.supported) {
            out.text(x, y + 5, "not supported", kTextDisabled);
        } else if (v.item.valid()) {
            drawItemIcon(out, m.catalog, v.item, x, y + 1);
            Line name;
            name.item(m.catalog, v.item);
            out.text(x + 20, y + 5, name.c_str(), sel ? kText : kTextDim, kListX + kListW - 4 - (x + 20));
        } else if (v.label && v.label[0]) {
            out.text(x + 20, y + 5, v.label, sel ? kText : kTextDim, kListX + kListW - 4 - (x + 20));
        } else {
            out.text(x + 20, y + 5, "-", kTextDisabled);
        }
        out.hit(kListX, y, kListW, kRowH, HitKind::EquipRow, uint16_t(i));
    }
    drawScrollColumn(out, kListY, list_h, m.equip_scroll, kListRows, kEquipRows);

    out.rect(0, kDetailY - 2, kBottomWidth, 1, kBorder);
    out.rect(0, kDetailY - 1, kBottomWidth, kBottomHeight - kDetailY + 1, kPanel);
    Line slot_text;
    const RowView v = rowAt(m, m.equip_cursor, &slot_text);
    out.text(8, kDetailY + 8, v.slot, kAccent);
    if (!v.supported) {
        out.text(8, kDetailY + 22, "Not supported by the game yet.", kTextDim);
        return;
    }
    if (!v.item.valid()) {
        if (v.label && v.label[0]) {
            out.text(8, kDetailY + 22, v.label, kText, kBottomWidth - 16);
            out.text(8, kDetailY + 36, "The game reports no item id for it.", kTextDim);
        } else {
            out.text(8, kDetailY + 22, "Empty. A: choose an item.", kTextDim);
        }
        return;
    }
    Line name;
    name.item(m.catalog, v.item);
    out.text(8, kDetailY + 22, name.c_str(), kText, kBottomWidth - 16);
    const ItemInfo* info = m.catalog ? m.catalog->find(v.item) : nullptr;
    if (!info || !info->stat_count || !info->stats) {
        out.text(8, kDetailY + 36, "No stat data.", kTextDim);
        return;
    }
    for (int s = 0; s < info->stat_count && s < 4; ++s) {
        const int x = 8 + (s % 2) * 152, y = kDetailY + 36 + (s / 2) * 12;
        Line value;
        value.num(info->stats[s].value);
        out.text(x, y, info->stats[s].name, kTextDim, 104);
        out.textRight(x + 144, y, value.c_str(), kText);
    }
}

}  // namespace ds::ui
