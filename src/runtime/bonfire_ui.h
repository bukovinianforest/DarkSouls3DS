// Shows the stage a bonfire menu is in: its lists on the service page, its questions and notices as dialogue.
#pragma once
#include "ui/ui_gameplay_adapter.h"
#include "ui/ui_system.h"

namespace ds {
inline void showBonfireMenu(ui::DualScreenUI& ui,const gameplay::BonfireMenu& menu,const gameplay::ProgressionState& state) {
    ui.setDialogue(ui::bonfireDialogue(menu,state));
    ui.setService(ui::bonfireService(menu,state));
}
} // namespace ds
