// Palette and pixel layout shared by the views (320x240 lower screen, 400x240 upper HUD).
#pragma once

#include "ui_draw_list.h"

namespace ds::ui::layout {

// Dark, restrained, high contrast.
constexpr uint32_t kBackground = rgba(14, 15, 18);
constexpr uint32_t kPanel = rgba(24, 26, 31);
constexpr uint32_t kPanelLight = rgba(34, 37, 44);
constexpr uint32_t kBorder = rgba(62, 66, 76);
constexpr uint32_t kText = rgba(232, 228, 216);
constexpr uint32_t kTextDim = rgba(150, 146, 136);
constexpr uint32_t kTextDisabled = rgba(92, 90, 84);
constexpr uint32_t kAccent = rgba(205, 166, 92);       // selection, active tab
constexpr uint32_t kSelection = rgba(52, 45, 33);
constexpr uint32_t kHp = rgba(176, 52, 46);
constexpr uint32_t kStamina = rgba(66, 146, 84);
constexpr uint32_t kBarBack = rgba(40, 42, 48);
constexpr uint32_t kWarning = rgba(226, 88, 80);
constexpr uint32_t kBoss = rgba(150, 40, 32);
constexpr uint32_t kHudBack = rgba(0, 0, 0, 150);
constexpr uint32_t kIconTint = rgba(214, 206, 188);

// Lower screen.
constexpr int kTabsH = 20;              // menu header: tabs + close button
constexpr int kTabW = 68;
constexpr int kCloseX = 292, kCloseW = 28;
constexpr int kSubY = 24, kSubH = 16;   // category chips / column titles
constexpr int kCategoryW = 44;
constexpr int kListY = 42, kRowH = 18, kListRows = 7;
constexpr int kListX = 4, kListW = 292;  // rows; the scroll column is to the right
constexpr int kScrollX = 298, kScrollW = 20;
constexpr int kDetailY = 172;
constexpr int kDescCols = 38, kDescLines = 3;
constexpr int kPopupX = 150, kPopupW = 164, kPopupRowH = 18, kPopupRows = 6;

// Upper HUD.
constexpr int kBossBarX = 60, kBossBarW = 280, kBossBarY = 218, kBossBarH = 6;

}  // namespace ds::ui::layout
