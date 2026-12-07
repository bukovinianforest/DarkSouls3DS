// View builders: UiModel -> UiDrawList. They only read the model and write commands; text is
// formatted on the stack (no printf, no allocation).
#pragma once

#include "ui_draw_list.h"
#include "ui_model.h"

namespace ds::ui {

void buildHud(const UiModel& m, UiDrawList& out);        // hud_view.cpp (upper screen, 400x240)
void buildDashboard(const UiModel& m, UiDrawList& out);  // dashboard_view.cpp
void buildInventory(const UiModel& m, UiDrawList& out);  // inventory_view.cpp
void buildEquipment(const UiModel& m, UiDrawList& out);  // equipment_view.cpp
void buildStatus(const UiModel& m, UiDrawList& out);     // status_view.cpp
void buildSystem(const UiModel& m, UiDrawList& out);     // shared generic/original system submenu
void buildDialoguePanel(const DialogueSnapshot& dialogue, UiDrawList& out);

// Shared pieces (ui_view_common.cpp).
void buildMenuHeader(const UiModel& m, UiDrawList& out);
void buildPopup(const UiModel& m, UiDrawList& out);
void drawScrollColumn(UiDrawList& out, int y, int h, int first, int visible, int total);
void drawBar(UiDrawList& out, int x, int y, int w, int h, int32_t value, int32_t max, uint32_t color);
void drawItemIcon(UiDrawList& out, const ItemCatalog* catalog, ItemRef item, int x, int y);

// A small fixed buffer for building one line of text.
class Line {
public:
    Line& add(const char* s);
    Line& add(char c);
    Line& num(int64_t v);
    Line& quantity(uint32_t q);  // "x3"; very large stacks are capped at "x99999+"
    Line& item(const ItemCatalog* catalog, ItemRef item);  // catalog name, else "Goods 2010"
    const char* c_str() const { return buf_; }
    int size() const { return len_; }

private:
    char buf_[64] = {};
    int len_ = 0;
};

const char* popupLabel(const UiModel& m, const PopupEntry& e, Line* line);

}  // namespace ds::ui
