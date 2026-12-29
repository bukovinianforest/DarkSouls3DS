// Prism Stone and Binoculars (guide_items.h): both are used through EffectItemUse, like the Repair Powder, and their clips
// live in the pack of seldom actions.
#include "game_runtime.h"
#include "app/app_log.h"
namespace ds::runtime {
using namespace ds::app;
using namespace gameplay;
namespace {
constexpr float kDropAhead=.45f,kDropReach=3.f,kStoneLift=.06f;    // metres
constexpr float kFetchSeconds=4;    // for a pack to come from the card
uint32_t packedClip(uint32_t goods) {
    return goods==durability::kPowder?durability::kPowderClip:goods==guide_items::kPrismStone?guide_items::kStoneClip:
           goods==guide_items::kBinoculars?guide_items::kRaiseClip:0;
}
}

bool GameRuntime::useListedItem(uint32_t goods) {
    const uint32_t clip=packedClip(goods);
    const bool busy=asked_goods_ && asked_started_;
    const bool started=beginConsumable(goods);
    if(!clip || busy)return started;
    if(!started && (map_.actors.player_model<0 || !map_.actors.weapon_packs_active || !persistent_.progression.has(goods) ||
                    animationIndex(playerView(&map_.actors),clip)>=0))return false;
    asked_goods_=goods;asked_started_=started;asked_wait_=kFetchSeconds;
    return true;
}

void GameRuntime::updateListedItem(float dt) {
    if(!asked_goods_)return;
    if(asked_started_) {
        // Its last clip (the Binoculars go down after the use) still needs the pack.
        if(!effect_item_use.active() && !looking_ && player.state()!=CharacterState::Acting)asked_goods_=0,asked_started_=false;
        return;
    }
    if(beginConsumable(asked_goods_)){asked_started_=true;return;}
    asked_wait_-=dt;
    if(asked_wait_>0 && player.health()>0 && persistent_.progression.has(asked_goods_))return;
    logf("listed item goods=%lu not used: its clip did not come",(unsigned long)asked_goods_);
    asked_goods_=0;
    if(ui_ready)ui.postMessage("Cannot use item now",1.5f,true);
}

void GameRuntime::useGuideItem(uint32_t goods) {
    if(goods==guide_items::kBinoculars) {
        if(!persistent_.progression.has(goods))return;
        looking_=true;
        if(lock.locked())releaseLock(LockLoss::Manual);
        logf("binoculars up frame=%lu",(unsigned long)frame);
        return;
    }
    // Its bullet falls from the hand with no speed worth naming: the stone lies where the ground is under it.
    const Vec3 ahead(-std::sin(player.yaw()),0,-std::cos(player.yaw())),chest=player.position()+Vec3(0,1.f,0);
    CollisionHit hit;
    Vec3 from=chest+ahead*kDropAhead;
    if(map_.col_query.raycast(chest,ahead,kDropAhead,{},&hit))from=chest;
    const Vec3 at=map_.col_query.raycast(from,Vec3(0,-1,0),kDropReach,{},&hit)?hit.point:player.position();
    if(!persistent_.progression.consume(goods))return;
    map_.path_stones.add(at+Vec3(0,kStoneLift,0));
    logf("prism stone at=(%.2f %.2f %.2f) shown=%u left=%lu frame=%lu",at.x,at.y,at.z,map_.path_stones.count(),
         (unsigned long)persistent_.progression.quantity(goods),(unsigned long)frame);
}

BowAim::Settings GameRuntime::lensView() {
    BowAim::Settings s;
    s.fov=guide_items::kLensFov;
    s.yaw_speed=.7f;s.pitch_speed=.5f;s.pitch_limit=.9f;
    s.height=1.55f;s.back=-.5f;s.side=0;        // in front of the hands
    return s;
}

bool GameRuntime::updateBinoculars(Frame& frame_state) {
    if(!looking_)return false;
    constexpr uint32_t kLower=KEY_A|KEY_B|KEY_X|KEY_Y|KEY_L|KEY_R|KEY_ZL|KEY_ZR|KEY_DDOWN;
    const bool pressed=(frame_state.down&kLower)!=0;
    frame_state.down&=~kLower;
    const uint32_t clip=player.state()==CharacterState::Acting?player.actionClipId():0;
    const bool holding=player.health()>0 && (player.state()==CharacterState::Idle || player.moving() ||
        clip==guide_items::kRaiseClip || clip==guide_items::kHoldClip);
    const bool free=map_.bow_camera && map_.col_query.valid() && (!map_.cameras.active() || map_.cameras.active()==map_.bow_camera);
    const auto play=[&](uint32_t id) {
        CharacterController::ActionClip next;
        return map_.actors.player_model>=0 && actionClip(playerView(&map_.actors),id,&next) &&
               player.startAction(next,player.position(),player.yaw());
    };
    if(!pressed && holding && free && !ui.menuOpen() && !ui.dialogueActive() && !opening_handoff && (clip || play(guide_items::kHoldClip)))return true;
    looking_=false;
    combat_input.clear();
    if(holding) {
        if(clip)player.cancelAction(clip);
        effect_item_use.cancel();
        play(guide_items::kLowerClip);
    }
    logf("binoculars down pressed=%u held=%u frame=%lu",unsigned(pressed),unsigned(holding),(unsigned long)frame);
    return false;
}
} // namespace ds::runtime
