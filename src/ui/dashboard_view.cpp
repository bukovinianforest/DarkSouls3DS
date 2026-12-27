// Lower screen while the menu is closed: vitals, what is in hand, quick slots, the context hint and
// buttons that open the menu.
#include "ui_layout.h"
#include "ui_views.h"

namespace ds::ui {

using namespace layout;

namespace {

void vital(UiDrawList& out, int y, const char* label, const Meter& m, uint32_t color) {
    out.text(8, y + 2, label, kTextDim);
    if (!m.supported) {
        out.text(36, y + 2, "not tracked", kTextDisabled);
        return;
    }
    drawBar(out, 36, y, 196, 12, m.value, m.max, color);
    Line v;
    v.num(m.value).add('/').num(m.max);
    out.textRight(312, y + 2, v.c_str(), kText);
}

// A hand button (HitKind::SwapHand, index 0 right, 1 left): the active slot ("R1".."L2") and its item,
// then, dimmed, the other slot of that hand, which a tap swaps in.
void handRow(const UiModel& m, UiDrawList& out, int y, bool left) {
    const unsigned active = (left ? m.equipment.active_left : m.equipment.active_right) ? 1 : 0;
    const int first = left ? int(EquipSlot::LeftHand1) : int(EquipSlot::RightHand1);
    const EquipSlotState& s = m.equipment.slots[first + int(active)];
    const EquipSlotState& o = m.equipment.slots[first + 1 - int(active)];
    out.hit(8, y, kBottomWidth - 16, 18, HitKind::SwapHand, left ? 1 : 0);
    Line label;
    label.add(left ? 'L' : 'R').num(active + 1);
    out.text(8, y + 4, label.c_str(), kTextDim);
    if (o.supported) {
        Line other;
        other.add(left ? 'L' : 'R').num(2 - active).add(' ');
        if (o.item.valid()) other.item(m.catalog, o.item);
        else other.add(o.label[0] ? o.label : "empty");
        out.text(212, y + 4, other.c_str(), kTextDisabled, kBottomWidth - 8 - 212);
    }
    if (!s.supported) {
        out.text(36, y + 4, "-", kTextDisabled);
        return;
    }
    Line name;
    if (s.item.valid()) {
        drawItemIcon(out, m.catalog, s.item, 32, y);
        name.item(m.catalog, s.item);
    } else {
        name.add(s.label[0] ? s.label : "empty");
    }
    out.text(54, y + 4, name.c_str(), s.item.valid() || s.label[0] ? kText : kTextDisabled, 150);
}

}  // namespace

void buildDashboard(const UiModel& m, UiDrawList& out) {
    out.rect(0, 0, kBottomWidth, kBottomHeight, kBackground);
    const PlayerStatusSnapshot& s = m.status;

    vital(out, 8, "HP", s.hp, kHp);
    vital(out, 26, "ST", s.stamina, kStamina);
    out.rect(8, 44, kBottomWidth - 16, 1, kBorder);

    handRow(m, out, 50, false);
    handRow(m, out, 70, true);
    if(m.equipment.ranged) {
        Line ammo;ammo.item(m.catalog,m.equipment.ammo).add(" ").quantity(m.equipment.ammo_quantity).add(m.equipment.under_stats?"  Stats too low":m.equipment.ranged_two_hands?"  two hands":"");
        out.text(8,88,ammo.c_str(),m.equipment.ammo_quantity?kText:kTextDisabled,304);
    }

    // Selected consumable and the quick slots.
    const EquipmentSnapshot& e = m.equipment;
    out.text(8, 98, "Item", kTextDim);
    if (!e.quick_supported) {
        out.text(54, 98, "quick items not supported", kTextDisabled);
    } else {
        const ItemRef active = e.quick[e.active_quick];
        if (active.valid()) {
            uint32_t qty = 0;
            for (uint32_t i = 0; i < m.inventory.count; ++i)
                if (m.inventory.entries[i].item == active) qty = m.inventory.entries[i].quantity;
            Line line;
            line.item(m.catalog, active).add("  ").quantity(qty);
            out.text(54, 98, line.c_str(), qty ? kText : kTextDisabled, 256);
        } else {
            out.text(54, 98, "none", kTextDisabled);
        }
        for (int q = 0; q < kQuickSlotCount; ++q) {
            const int x = 8 + q * 62, y = 112;
            const bool on = q == e.active_quick;
            out.rect(x, y, 56, 30, on ? kPanelLight : kPanel);
            out.frame(x, y, 56, 30, on ? kAccent : kBorder);
            Line n;
            n.num(q + 1);
            out.text(x + 3, y + 3, n.c_str(), kTextDim);
            if (e.quick[q].valid()) drawItemIcon(out, m.catalog, e.quick[q], x + 20, y + 7);
            out.hit(x, y, 56, 30, HitKind::QuickSlot, uint16_t(q));
        }
    }
    out.rect(8, 150, kBottomWidth - 16, 1, kBorder);

    // Context hint and compact status.
    if (s.context_hint[0]) {
        out.rect(8, 156, kBottomWidth - 16, 18, kPanel);
        out.text(14, 161, s.context_hint, kAccent, kBottomWidth - 28);
    }
    Line status;
    status.add(activityName(s.activity,s.action));
    if (s.guarding) status.add("  Guard");
    if (s.locked_on) status.add("  Locked on");
    for(unsigned i=0;i<m.hud.enemy_count;++i)if(m.hud.enemies[i].locked) {
        status.add(" HP ").num(m.hud.enemies[i].hp.value).add('/').num(m.hud.enemies[i].hp.max);break;
    }
    out.text(8, 182, status.c_str(), kTextDim, kBottomWidth - 16 - (e.can_two_hand ? 84 : 0));
    if (e.can_two_hand) {
        out.rect(232, 176, 80, 22, kPanel);
        out.frame(232, 176, 80, 22, kBorder);
        out.text(238, 183, e.two_hands ? "One hand" : "Two hands", kText);
        out.hit(232, 176, 80, 22, HitKind::SwapHand, 3);
    }

    // Menu buttons.
    static const char* const kTabs[kMenuTabCount] = {"ITEMS", "EQUIP", "STATUS", "SYSTEM"};
    for (int i = 0; i < kMenuTabCount; ++i) {
        const int x = 8 + i * 77, y = 204;
        out.rect(x, y, 73, 30, kPanel);
        out.frame(x, y, 73, 30, kBorder);
        out.text(x + (73 - textWidth(kTabs[i])) / 2, y + 11, kTabs[i], kText);
        out.hit(x, y, 73, 30, HitKind::OpenMenu, uint16_t(i));
    }
}

void buildDialoguePanel(const DialogueSnapshot& d, UiDrawList& out) {
    if (!d.active) return;
    if(d.vertical_choices && d.choice_count) {
        out.rect(0,0,kBottomWidth,kBottomHeight,rgba(0,0,0,240));
        out.frame(8,8,304,224,kAccent);out.text(18,18,d.speaker,kAccent,284);
        const char* lines[6]{};int lengths[6]{};bool truncated=false;
        const int rows=wrapText(d.text,36,6,lines,lengths,&truncated);
        for(int i=0;i<rows;++i)out.textSpan(18,40+i*10,lines[i],lengths[i],kText,false);
        const int count=d.choice_count>3?3:d.choice_count;
        for(int i=0;i<count;++i) {
            const int y=118+i*30;const bool selected=i==d.selected_choice;
            if(selected)out.rect(14,y,292,25,kSelection);
            out.frame(14,y,292,25,selected?kAccent:kBorder);
            out.text(22,y+8,d.choices[i],selected?kText:kTextDim,276);
            out.hit(14,y,292,25,HitKind::DialogueAction,uint16_t(i));
        }
        out.text(18,218,"D-pad/touch choose A confirm B back",kTextDim,284);return;
    }
    constexpr int x = 8, y = 118, w = 304, h = 114;
    out.rect(x - 3, y - 3, w + 6, h + 6, rgba(0, 0, 0, 230));
    out.rect(x, y, w, h, kPanelLight);
    out.frame(x, y, w, h, kAccent);
    out.text(x + 10, y + 7, d.speaker[0] ? d.speaker : "Oscar", kAccent, w - 20);
    out.rect(x + 8, y + 20, w - 16, 1, kBorder);
    const char* starts[6]{};
    int lengths[6]{};
    bool truncated = false;
    const int rows = wrapText(d.text, 36, 5, starts, lengths, &truncated);
    for (int i = 0; i < rows; ++i) out.textSpan(x + 10, y + 28 + i * 9, starts[i], lengths[i], kText, false);
    const int button_y = y + 78;
    if (d.choice_count) {
        const int count = d.choice_count > 3 ? 3 : d.choice_count;
        const int button_w = (w - 24 - (count - 1) * 8) / count;
        for (int i = 0; i < count; ++i) {
            const int bx = x + 8 + i * (button_w + 8);
            if (i == d.selected_choice) out.rect(bx, button_y, button_w, 20, kSelection);
            out.frame(bx, button_y, button_w, 20, i == d.selected_choice ? kAccent : kBorder);
            out.text(bx + 5, button_y + 6, d.choices[i], i == d.selected_choice ? kText : kTextDim, button_w - 10);
            out.hit(bx, button_y, button_w, 20, HitKind::DialogueAction, uint16_t(i));
        }
        out.text(x + 10, y + 102, "D-pad: choose   A: confirm   B: close", kTextDim, w - 20);
    } else {
        out.rect(x + 8, button_y, w - 16, 20, kPanel);
        out.frame(x + 8, button_y, w - 16, 20, kBorder);
        out.text(x + 16, button_y + 6, "A / touch: continue", kText, w - 32);
        out.hit(x + 8, button_y, w - 16, 20, HitKind::DialogueAction, 0);
        if (d.cancelable) out.text(x + 10, y + 102, "B: end conversation", kTextDim, w - 20);
    }
    (void)truncated;
}

}  // namespace ds::ui
