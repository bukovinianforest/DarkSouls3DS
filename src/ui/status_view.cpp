#include "ui_layout.h"
#include "ui_views.h"

namespace ds::ui {

using namespace layout;

namespace {

void meterRow(UiDrawList& out, int y, const char* label, const Meter& meter, uint32_t color) {
    out.text(8, y, label, kTextDim);
    if (!meter.supported) {
        out.text(96, y, "not tracked", kTextDisabled);
        return;
    }
    drawBar(out, 96, y - 1, 144, 10, meter.value, meter.max, color);
    Line v;
    v.num(meter.value).add(" / ").num(meter.max);
    out.textRight(312, y, v.c_str(), kText);
}

void valueRow(UiDrawList& out, int y, const char* label, const char* value, uint32_t color) {
    out.text(8, y, label, kTextDim);
    out.text(96, y, value, color, kBottomWidth - 104);
}

void slotRow(const UiModel& m, UiDrawList& out, int y, const char* label, EquipSlot slot) {
    const EquipSlotState& s = m.equipment.slots[int(slot)];
    Line v;
    if (!s.supported) v.add("not supported");
    else if (s.item.valid()) v.item(m.catalog, s.item);
    else if (s.label[0]) v.add(s.label);
    else v.add("-");
    valueRow(out, y, label, v.c_str(), s.supported ? kText : kTextDisabled);
}

}  // namespace

void buildStatus(const UiModel& m, UiDrawList& out) {
    out.rect(0, kTabsH + 1, kBottomWidth, kBottomHeight - kTabsH - 1, kBackground);
    const PlayerStatusSnapshot& s = m.status;
    int y = 30;
    meterRow(out, y, "HP", s.hp, kHp);
    meterRow(out, y += 14, "Stamina", s.stamina, kStamina);
    out.rect(8, y += 14, kBottomWidth - 16, 1, kBorder);

    valueRow(out, y += 8, "State", activityName(s.activity,s.action), kText);
    valueRow(out, y += 12, "Guard", s.guarding ? "raised" : "lowered", kText);
    valueRow(out, y += 12, "Name", s.character_name, kText);
    valueRow(out, y += 12, "Location", s.location[0] ? s.location : "-", kText);
    out.rect(8, y += 14, kBottomWidth - 16, 1, kBorder);

    Line level, souls;
    if (s.level.supported) level.num(s.level.value);
    else level.add("not tracked");
    if (s.souls.supported) souls.num(s.souls.value);
    else souls.add("not tracked");
    valueRow(out, y += 8, "Level", level.c_str(), s.level.supported ? kText : kTextDisabled);
    valueRow(out, y += 12, "Souls", souls.c_str(), s.souls.supported ? kText : kTextDisabled);
    Line humanity;
    if(s.humanity.supported)humanity.num(s.humanity.value);
    else humanity.add("not tracked");
    if(s.form_supported)humanity.add(s.human?" (Human)":" (Hollow)");
    valueRow(out, y += 12, "Humanity", humanity.c_str(), s.humanity.supported?kText:kTextDisabled);
    out.rect(8, y += 14, kBottomWidth - 16, 1, kBorder);

    slotRow(m, out, y += 8, "Right hand", EquipSlot(int(EquipSlot::RightHand1)+m.equipment.active_right));
    slotRow(m, out, y += 12, "Left hand", EquipSlot(int(EquipSlot::LeftHand1)+m.equipment.active_left));
    int keys = 0;
    for (uint32_t i = 0; i < m.inventory.count; ++i)
        if (categoryOf(m.catalog, m.inventory.entries[i].item) == ItemCategory::Key) ++keys;
    Line carried;
    carried.num(m.inventory.count).add(" kinds, ").num(keys).add(keys == 1 ? " key item" : " key items");
    valueRow(out, y += 12, "Carrying", carried.c_str(), kText);
    valueRow(out, y += 12, "Load", m.equipment.load_summary, kText);
}

}  // namespace ds::ui
