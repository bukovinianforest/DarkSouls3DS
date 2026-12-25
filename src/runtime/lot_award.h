// Treasures of any map: the original's reach, and an item lot handed to the player with its notices.
#pragma once
#include <cmath>
#include "app/app_log.h"
#include "gameplay/character/character_controller.h"
#include "gameplay/progression/progression_state.h"
#include "ui/ui_system.h"
namespace ds::runtime {
// Native 0x3FB730 with 0x3FCD80: the nearest treasure within the root of 1 + 1 metres on the ground plane and less than
// a metre up or down from its object's own place, whatever stands between. `nearest` starts at kTreasureReachSquared.
constexpr float kTreasureReachSquared=2.f,kTreasureHeight=1.f;
inline bool treasureNearer(const Vec3& player,const float (&place)[3],float* nearest) {
    const float x=place[0]-player.x,z=place[2]-player.z,d=x*x+z*z;
    if(!(d<*nearest) || !(std::fabs(place[1]-player.y)<kTreasureHeight))return false;
    *nearest=d;
    return true;
}
inline bool canPillage(const gameplay::CharacterController& player) {
    return player.health()>0 && player.grounded() && (player.state()==gameplay::CharacterState::Idle || player.moving());
}
// False: no room for it, and nothing changed.
inline bool awardLot(gameplay::ProgressionState& progression,ds::ui::DualScreenUI* ui,uint32_t lot) {
    gameplay::ProgressionState::LotItems items;
    if(progression.awardLot(lot,&items)==gameplay::ProgressionState::LotResult::Capacity) {
        if(ui)ui->postMessage("Cannot pick up item",2.f);
        return false;
    }
    for(unsigned i=0;i<items.count;++i) {
        const uint32_t key=items.items[i].key;
        ds::app::logf("item lot=%lu kind=%lu item=%lu count=%lu",(unsigned long)lot,(unsigned long)(key>>28),(unsigned long)(key&0x0fffffffu),
             (unsigned long)items.items[i].count);
        if(ui)ui->queueItemNotice(ds::ui::itemOfKey(key),items.items[i].count);
    }
    return true;
}
} // namespace ds::runtime
