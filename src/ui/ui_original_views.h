// View builders for the original Dark Souls presentation: UiModel + UiSkin -> UiDrawList. Same
// contract as ui_views.h (read the model, write commands, no allocation); the touch regions mean the
// same as in the generic views, so DualScreenUI handles both alike.
//
// Upper screen: every element is placed where menu.drb puts it (the skin's PLAC records, scaled to
// 400 x 240). Lower screen: a layout made for 320 x 240 from the original sprites, font and colours;
// the original menus are 1280 x 720 screens and do not fit as they are (docs/ORIGINAL_UI_ARCHITECTURE.md).
#pragma once

#include "ui_draw_list.h"
#include "ui_model.h"

namespace ds::ui {

class UiSkin;

namespace original {

constexpr int kListRows = 5;   // inventory and equipment rows per page
constexpr int kPopupRows = 4;

void buildHud(const UiModel& m, const UiSkin& skin, UiDrawList& out);    // upper screen
void buildLower(const UiModel& m, const UiSkin& skin, UiDrawList& out);  // dashboard or menu + popup
void buildLevelUp(const UiModel& model, UiDrawList& out);
void buildDialoguePanel(const DialogueSnapshot& dialogue, const UiSkin& skin, UiDrawList& out);

}  // namespace original
}  // namespace ds::ui
