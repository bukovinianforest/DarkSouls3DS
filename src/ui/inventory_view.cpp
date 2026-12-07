#include "ui_layout.h"
#include "ui_views.h"

namespace ds::ui {

using namespace layout;

void buildInventory(const UiModel& m, UiDrawList& out) {
    out.rect(0, kTabsH + 1, kBottomWidth, kBottomHeight - kTabsH - 1, kBackground);

    for (int i = 0; i < kInvFilterCount; ++i) {
        const int x = 4 + i * kCategoryW;
        const bool on = int(m.filter) == i;
        if (on) {
            out.rect(x, kSubY, kCategoryW - 2, kSubH, kPanelLight);
            out.rect(x, kSubY + kSubH - 2, kCategoryW - 2, 2, kAccent);
        }
        const char* label = filterLabel(InvFilter(i));
        out.text(x + (kCategoryW - 2 - textWidth(label)) / 2, kSubY + 4, label, on ? kText : kTextDim);
        out.hit(x, kSubY, kCategoryW, kSubH, HitKind::Category, uint16_t(i));
    }

    const int list_h = kListRows * kRowH;
    out.rect(kListX, kListY, kListW, list_h, kPanel);
    if (m.filtered_count == 0) {
        const char* empty = m.inventory.count == 0 ? "No items" : "Nothing in this category";
        out.text(kListX + (kListW - textWidth(empty)) / 2, kListY + list_h / 2 - 4, empty, kTextDim);
    }
    for (int r = 0; r < kListRows; ++r) {
        const int i = m.inv_scroll + r;
        if (i >= m.filtered_count) break;
        const InventoryEntry& e = m.inventory.entries[m.filtered[i]];
        const int y = kListY + r * kRowH;
        if (i == m.inv_cursor) {
            out.rect(kListX, y, kListW, kRowH, kSelection);
            out.rect(kListX, y, 2, kRowH, kAccent);
        }
        drawItemIcon(out, m.catalog, e.item, kListX + 6, y + 1);
        Line name, qty;
        name.item(m.catalog, e.item);
        qty.quantity(e.quantity);
        const int qx = kListX + kListW - 4;
        out.text(kListX + 28, y + 5, name.c_str(), i == m.inv_cursor ? kText : kTextDim, qx - textWidth(qty.c_str()) - 8 - (kListX + 28));
        out.textRight(qx, y + 5, qty.c_str(), kTextDim);
        out.hit(kListX, y, kListW, kRowH, HitKind::ListRow, uint16_t(i));
    }
    drawScrollColumn(out, kListY, list_h, m.inv_scroll, kListRows, m.filtered_count);

    // Details of the selected item.
    out.rect(0, kDetailY - 2, kBottomWidth, 1, kBorder);
    out.rect(0, kDetailY - 1, kBottomWidth, kBottomHeight - kDetailY + 1, kPanel);
    const InventoryEntry* sel = m.selectedEntry();
    if (!sel) {
        out.text(8, kDetailY + 8, "Select an item", kTextDim);
        return;
    }
    const ItemInfo* info = m.catalog ? m.catalog->find(sel->item) : nullptr;
    drawItemIcon(out, m.catalog, sel->item, 8, kDetailY + 4);
    Line name;
    name.item(m.catalog, sel->item);
    out.text(30, kDetailY + 8, name.c_str(), kAccent, kBottomWidth - 38);
    Line sub;
    sub.add(categoryName(info ? info->category : categoryOf(m.catalog, sel->item))).add("   ").quantity(sel->quantity);
    out.text(30, kDetailY + 20, sub.c_str(), kTextDim, kBottomWidth - 38);
    const char* desc = info ? info->description : "No catalog data for this id.";
    if (!desc) desc = "No description.";
    const char* starts[kDescLines];
    int lengths[kDescLines];
    bool more = false;
    const int lines = wrapText(desc, kDescCols, kDescLines, starts, lengths, &more);
    for (int l = 0; l < lines; ++l) {
        const bool cut = more && l == lines - 1;
        const int n = cut && lengths[l] > kDescCols - 2 ? kDescCols - 2 : lengths[l];
        out.textSpan(8, kDetailY + 34 + l * 11, starts[l], n, info ? kText : kTextDim, cut);
    }
}

}  // namespace ds::ui
