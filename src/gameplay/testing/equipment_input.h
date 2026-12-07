#pragma once
#include "ui/ui_model.h"
#include "ui/ui_input.h"
#include "gameplay/progression/progression_state.h"
#include "gameplay/progression/bonfire_menu.h"
#include <cmath>
namespace ds::gameplay {
// Read-only fixed-step UI observer. The only output is a bounded ordinary HID
// request (including one touch on the existing Equipment dashboard button).
class EquipmentInput {
public:
 struct Input {uint32_t key=0;bool exit=false;Vec3 direction{};};
 Input tick(unsigned mode,float dt,const ds::ui::UiModel& ui,const ProgressionState& state,bool ready,const BonfireMenu* bonfire_menu=nullptr,Vec3 feet={},bool bonfire_hint=false,Vec3 bonfire_position={}) {
  Input out;if(!std::isfinite(dt)||dt<=0)return out;
  time_+=dt;phase_time_+=dt;tap_-=dt;
  if(time_>200 || phase_time_>30){failed_=true;reason_="bounded-UI-feedback-timeout";}
  if(failed_){out.exit=true;return out;}
  if(mode==81) {
   if(time_<1 || !bonfire_menu)return out;
   if(!state.restedBonfire()){failed_=true;reason_="source-rested-bonfire-missing";out.exit=true;return out;}
   using Stage=BonfireMenu::Stage;
   if(!base_strength_){base_strength_=state.stats().get(Attribute::Strength);base_dex_=state.stats().get(Attribute::Dexterity);}
   if(state.stats().get(Attribute::Strength)>base_strength_ && state.stats().get(Attribute::Dexterity)>base_dex_) {
    if(bonfire_menu->stage()==Stage::Actions)press(out,ds::ui::hid::kB);
    else if(bonfire_menu->stage()==Stage::Closed && ready){complete_=true;out.exit=true;}return out;
   }
   if(ui.leveling.active) {
    if(ui.level_confirm){press(out,ui.level_yes?ds::ui::hid::kA:ds::ui::hid::kDLeft);return out;}
    const unsigned attribute=ui.leveling.pending[3]==ui.leveling.base[3]?3:4;
    if(ui.leveling.pending[3]>ui.leveling.base[3] && ui.leveling.pending[4]>ui.leveling.base[4])press(out,ds::ui::hid::kA);
    else if(ui.level_cursor!=attribute)press(out,ui.level_cursor<attribute?ds::ui::hid::kDDown:ds::ui::hid::kDUp);
    else press(out,ds::ui::hid::kDRight);
   } else if(bonfire_menu->stage()==Stage::Actions)press(out,ui.dialogue.selected_choice==2?ds::ui::hid::kA:ds::ui::hid::kDDown);
   else if(bonfire_menu->stage()==Stage::Closed && ready) {
    if(bonfire_hint)press(out,ds::ui::hid::kA);
    else {auto direction=bonfire_position-feet;direction.y=0;const float n=length(direction);if(n>.1f)out.direction=direction*(std::fmin(1.f,n*2)/n);}
   }
   return out;
  }
  if(!ready || time_<1)return out;
  if(mode==82 && !state.quantity(ItemKind::Accessory,147)){press(out,ds::ui::hid::kA);return out;}
  if((mode==79 && stage_>=4) || (mode==80 && stage_>=2)){if(ui.screen!=ds::ui::UiScreen::Dashboard){press(out,ds::ui::hid::kB);return out;}
   if(phase_time_>8){complete_=true;out.exit=true;}else if(phase_time_>1&&tap_<=0)press(out,ds::ui::hid::kR);return out;}
  const auto* list=mode==79?kWeapon:mode==80?kBow:mode==82?kRing:kMenu;
  const unsigned count=mode==79?4:mode==80?2:mode==82?1:sizeof(kMenu)/sizeof(kMenu[0]);
  if(stage_>=count){if(ui.screen!=ds::ui::UiScreen::Dashboard)press(out,ds::ui::hid::kB);
   else if(phase_time_>3){complete_=true;out.exit=true;}return out;}
  const auto& step=list[stage_];
  const bool active=state.activeHand(step.slot>=2)==step.slot%2;
  const bool done=step.kind==2?active:state.equipped(EquipmentSlot(step.slot))==step.id;
  if(sent_ && ui.popup==ds::ui::PopupKind::None) {
   if(step.kind==3 || done){++stage_;phase_time_=0;sent_=false;return out;}
   if(phase_time_>3){failed_=true;reason_="ordinary-equipment-transaction-rejected";out.exit=true;}return out;
  }
  if(!sent_ && step.kind!=3 && done){++stage_;phase_time_=0;return out;}
  if(ui.screen==ds::ui::UiScreen::Dashboard){press(out,ds::ui::hid::kTouch);return out;}
  if(ui.screen!=ds::ui::UiScreen::Equipment){press(out,ds::ui::hid::kR);return out;}
  if(ui.popup==ds::ui::PopupKind::None){
   if(ui.equip_cursor!=step.slot)press(out,ui.equip_cursor<step.slot?ds::ui::hid::kDDown:ds::ui::hid::kDUp);
   else press(out,ds::ui::hid::kA);return out;
  }
  if(step.kind==3){if(tap_<=0){press(out,ds::ui::hid::kB);sent_=true;}return out;}
  int wanted=-1;
  for(int i=0;i<ui.popup_count;++i){const auto& c=ui.popup_entries[i];
   const auto kind=step.kind==2?ds::ui::CommandKind::Activate:step.id?ds::ui::CommandKind::Pick:ds::ui::CommandKind::Remove;
   if(c.kind==kind && (!step.id || c.item.id==step.id))wanted=i;
  }
  if(wanted<0){failed_=true;reason_="source-equipment-choice-unavailable";out.exit=true;return out;}
  if(ui.popup_cursor!=wanted)press(out,ui.popup_cursor<wanted?ds::ui::hid::kDDown:ds::ui::hid::kDUp);
  else if(tap_<=0){press(out,ds::ui::hid::kA);sent_=true;}
  return out;
 }
 unsigned stage()const{return stage_;}bool complete()const{return complete_;}bool failed()const{return failed_;}const char* reason()const{return reason_;}
private:
 struct Step {uint8_t slot;uint32_t id;uint8_t kind;}; // 0 equip/remove,2 activate,3 cancel
 inline static constexpr Step kMenu[]={
  {1,201000,0},{1,201000,2},{0,0,0},{0,202000,0},{0,202000,2},
  {3,1456000,0},{3,1456000,2},{2,1452000,2},
  {4,0,3},{4,0,0},{5,0,0},{6,0,0},{7,0,0},
  {8,100,0},{9,111,0},{8,147,0},{9,0,0},
  {4,390000,0},{5,391000,0},{6,392000,0},{7,393000,0},
  {8,100,0},{9,111,0},{1,201000,2},{3,1456000,2}};
 inline static constexpr Step kRing[]={{8,147,0}};
 inline static constexpr Step kBow[]={{1,1200000,0},{1,1200000,2}};
 inline static constexpr Step kWeapon[]={{1,201000,0},{1,201000,2},{0,0,0},{0,202000,0}};
 void press(Input& out,uint32_t key){if(tap_<=0){out.key=key;tap_=.25f;}}
 uint8_t base_strength_=0,base_dex_=0;
 unsigned stage_=0;float time_=0,phase_time_=0,tap_=0;bool sent_=false,complete_=false,failed_=false;
 const char* reason_="ordinary-queued-HID-equipment-flow";
};
}
