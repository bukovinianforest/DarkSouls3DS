#include "game_runtime.h"
#include "gameplay/character/bomb_source_tables.h"
#include "gameplay/character/source_locomotion.h"
#include "gameplay/progression/player_status.h"
#include "homeward_return.h"
namespace ds::runtime {
using namespace ds::app;
void GameRuntime::refreshPlayerStats(bool equipment_change) {
    const auto& state=persistent_.progression;
    if(persistent_.player_.effects().synchronizeCoating(state.weapon(),state.activeHand(false)))
        logf("weapon coating cleared after right-hand equipment change weapon=%lu slot=%u",
             (unsigned long)state.weapon(),state.activeHand(false));
    player.setResourceMaximums(equippedMaxHealth(state),equippedMaxStamina(state),equipment_change);
    persistent_.player_.effects().setPoisonResistance(equippedPoisonResistance(state));
    auto combat=player.combatSettings();
    applyKnightGuard(state.shield(),&combat,state.stats());
    applyKnightResources(state,&combat);
    applyKnightArmor(state,&combat,player.health()/player.maxHealth());player.setCombatSettings(combat);
    const auto inputs=equippedActionInputs(state);
    bindPlayerEvades(&map_.actors,player,inputs,equippedWeightClass(state));
    bindPlayerReactionWindows(&map_.actors,player,inputs,state.shield());
    if(map_.actors.player_hands)applyPlayerHandMode();
    configurePlayerItems();
    logf("player stats level=%u HP=%.3f/%.3f stamina=%.0f/%.0f equip_max=%.1f roll=%u STR=%u DEX=%u",
         state.stats().level,player.health(),player.maxHealth(),player.stamina(),player.maxStamina(),
         equippedMaxLoad(state),equippedWeightClass(state),
         state.stats().get(Attribute::Strength),state.stats().get(Attribute::Dexterity));
}

bool GameRuntime::changePlayerEquipment(const ds::ui::UIAction& action) {
    using ds::ui::UIActionType;using ds::ui::ItemSpace;
    const unsigned slot=action.slot;const bool activate=action.type==UIActionType::ActivateHandSlot;
    const uint32_t id=action.type==UIActionType::UnequipItem?0:action.item.id;
    if(slot>=10 || (activate && slot>=4) || !player_equipment_masks || map_.actors.player_model<0 ||
       (player.state()!=CharacterState::Idle && !player.moving()) || player.health()<=0 || !player.grounded() ||
       player.guarding() || map_.actors.critical.active() || map_.actors.attack.parry ||
       persistent_.player_.hands().running() || estus_use.active() || soul_item_use.active() || bomb_use.active() || effect_item_use.active() || bow_use.active())return false;
    if(!activate && id && action.item.space!=(slot<4?ItemSpace::Weapon:slot<8?ItemSpace::Armor:ItemSpace::Ring))return false;
    const auto& data=playerView(&map_.actors);
    if(slot<4 && !playerEquipmentPresent(&map_.actors,activate?persistent_.progression.equipped(EquipmentSlot(slot)):id,slot>=2))return false;
    if(slot>=4 && slot<8 && id) {
        const int bit=creation_source::armorBit(id);
        bool present=false;for(unsigned i=0;i<data.material_count;++i)present|=bit>=0 && data.materials[i].reserved==bit+1;
        if(!present)return false;
    }
    if(activate?!persistent_.progression.activateHand(slot>=2,slot%2):!persistent_.progression.equip(EquipmentSlot(slot),id))return false;
    // A new class streams in (update/commit); its attacks are refused until it is in the view.
    requestPlayerWeaponPacks(&map_.actors,persistent_.progression);
    // A left attack waiting for Y belongs to the item that was in hand: drop it with the queue.
    combat_input.clear();left_chord.reset();
    // Preserve the authoritative stance for compatible straight swords and for
    // inactive/offhand slot changes. Empty hands and non-sword families have no
    // supported RightTwoHand action family and return to the source 1H owner.
    const auto* next_weapon=supportedEquipment(persistent_.progression.weapon());
    if(slot<4 && !supportedMelee(next_weapon))persistent_.player_.hands().reset();
    refreshPlayerStats(true);
    logf("loadout transaction slot=%u action=%u item=%lu RH=%lu/%lu active=%u LH=%lu/%lu active=%u armor=%lu,%lu,%lu,%lu rings=%lu,%lu weight=%.3f max=%.3f roll=%u HP=%.6f/%.6f SP=%.6f/%.6f poise=%.3f defense=%.3f",
        slot,unsigned(action.type),(unsigned long)id,(unsigned long)persistent_.progression.equipped(EquipmentSlot::RightHand1),(unsigned long)persistent_.progression.equipped(EquipmentSlot::RightHand2),persistent_.progression.activeHand(false),
        (unsigned long)persistent_.progression.equipped(EquipmentSlot::LeftHand1),(unsigned long)persistent_.progression.equipped(EquipmentSlot::LeftHand2),persistent_.progression.activeHand(true),
        (unsigned long)persistent_.progression.equipped(EquipmentSlot::Head),(unsigned long)persistent_.progression.equipped(EquipmentSlot::Chest),(unsigned long)persistent_.progression.equipped(EquipmentSlot::Hands),(unsigned long)persistent_.progression.equipped(EquipmentSlot::Legs),
        (unsigned long)persistent_.progression.equipped(EquipmentSlot::Ring1),(unsigned long)persistent_.progression.equipped(EquipmentSlot::Ring2),
        equippedWeight(persistent_.progression),equippedMaxLoad(persistent_.progression),equippedWeightClass(persistent_.progression),player.health(),player.maxHealth(),player.stamina(),player.maxStamina(),player.combatSettings().poise_max,player.combatSettings().source_defense[0]);
    return true;
}

// The budget is the one a residency wake reads per update during play (96 KiB of keys): the a23
// pack's 2.2 MB of keys stream in about 23 updates plus the core block's, under a second at 30 FPS,
// inside the owner's 1-2 s for a class change.
void GameRuntime::streamWeaponPacks() {
    if(!map_.actors.weapon_packs_active)return;
    requestPlayerWeaponPacks(&map_.actors,persistent_.progression);
    map_.actors.weapon_packs.update(kWeaponPackStepBytes);
}

void GameRuntime::commitWeaponPacks() {
    // AnimationState holds clip ids, not view indices: nothing of it re-resolves.
    commitPlayerWeaponPacks(&map_.actors,&player);
    // The meshes of the equipped pack items whose packs entered the view (drawn from this frame on);
    // copies no longer drawn (pack left the view, item unequipped) are freed after beginFrame.
    syncPlayerWeaponPackGpu(&map_.actors,&renderer,persistent_.progression.weapon(),persistent_.progression.shield());
}

bool GameRuntime::configurePlayerHands() {
    if(map_.actors.player_model<0)return false;
    const auto& c=playerView(&map_.actors);
    if(std::strcmp(map_.actors.models[map_.actors.player_model].name,"c0000"))return true;
    const uint32_t ids[]={40,86,91,30};float duration[4]{};
    for(unsigned i=0;i<4;++i){const int a=animationIndex(c,ids[i]);if(a<0)return false;duration[i]=c.anims[a].duration;}
    // Only the clips c0000 holds are required here. A class's clips are checked once its pack is in
    // the view (checkPlayerWeaponClasses); a missing pack refuses that weapon, never the startup.
    for(uint32_t id:{100000u,100200u,100201u,100202u,100203u,100500u,5u,104u,150u,151u,152u})
        if(animationIndex(c,id)<0){logf("player moveset required animation missing clip=%lu",(unsigned long)id);return false;}
    checkPlayerWeaponClasses(&map_.actors);
    for(uint32_t id:locomotion_source::kRequiredClips)
        if(animationIndex(c,id)<0){logf("player locomotion required animation missing clip=%lu",(unsigned long)id);return false;}
    auto& hands=persistent_.player_.hands();
    if(!hands.ready() && !hands.configure(duration[0],duration[1],duration[2],duration[3]))return false;
    uint32_t missing=0;
    if(!bindSourceLocomotion(c,player,equippedWeightClass(persistent_.progression),hands.mode()==HumanoidWeaponMode::RightTwoHand,&missing)) {
        logf("player locomotion source binding failed clip=%lu",(unsigned long)missing);return false;
    }
    map_.actors.player_hands=&hands;applyPlayerHandMode();
    logf("player hands ready mode=%u transitions=91/30/40/86 base=0/10",unsigned(hands.mode()));return true;
}

void GameRuntime::applyPlayerHandMode() {
    const bool two=persistent_.player_.hands().mode()==HumanoidWeaponMode::RightTwoHand;
    const auto& state=persistent_.progression;auto settings=player.combatSettings();
    applyKnightGuard(two?state.weapon():state.shield(),&settings,state.stats(),two);player.setCombatSettings(settings);
    auto clips=player_animation.clips();
    clips.idle=two?100000:0;clips.walk=two?100200:200;clips.run=two?100500:500;
    clips.walk_back=two?100201:201;clips.walk_left=two?100202:202;clips.walk_right=two?100203:203;
    const auto* equipment=supportedEquipment(two?state.weapon():state.shield());
    const unsigned motion=equipment?equipment->guard_motion:0;
    clips.guard_start=equipment && equipment->can_guard ? 100+motion*2:0;
    clips.guard=equipment && equipment->can_guard ? 1+motion*2:0;
    if(map_.actors.player_model>=0){const auto& c=playerView(&map_.actors);
        const int i=animationIndex(c,clips.guard_start);if(i>=0)clips.guard_start_seconds=c.anims[i].duration;
        bindPlayerReactionWindows(&map_.actors,player,equippedActionInputs(state),two?state.weapon():state.shield());}
    if(map_.actors.player_model>=0) {
        uint32_t missing=0;
        const bool bound=bindSourceLocomotion(playerView(&map_.actors),player,equippedWeightClass(state),two,&missing);
        logf("player locomotion source class=%u hand=%u bound=%u missing=%lu sprint_interval=%.3f",equippedWeightClass(state),unsigned(two),unsigned(bound),(unsigned long)missing,locomotion_source::kSprintInterval);
    }
    player_animation.setClips(clips);
    logf("player hand mode=%u effective_STR=%u weapon=%lu shield_owned=%lu guard_motion=%u equip_weight_unchanged=1",
        unsigned(two),unsigned(two?state.stats().get(Attribute::Strength)*moveset_source::kTwoHandStrength:state.stats().get(Attribute::Strength)),
        (unsigned long)state.weapon(),(unsigned long)state.shield(),motion);
}

bool GameRuntime::startPlayerHandSwitch() {
    auto& hands=persistent_.player_.hands();const auto* w=supportedEquipment(persistent_.progression.weapon());
    if(!hands.ready() || hands.running() || !supportedMelee(w) || !player.grounded())return false;
    const uint32_t id=hands.mode()==HumanoidWeaponMode::OneHand?91u:40u;
    const auto& c=playerView(&map_.actors);const int i=animationIndex(c,id);
    CharacterController::ActionClip clip;
    if(i<0 || !actionClip(c,id,&clip) || !sourceActionWindows(c,unsigned(i),&clip,
        equippedActionInputs(persistent_.progression),true))return false;
    if(!player.startAction(clip,player.position(),player.yaw(),CharacterController::ActionClip::WeaponSwitch))return false;
    if(hands.start(8,-1)!=id){player.cancelAction(id);return false;}
    map_.actors.combat.endSwing(map_.actors.attack.swing);map_.actors.attack=PlayerAttack{};
    logf("player stance admitted clip=%lu mode=%u SP=%.6f source_ESD=%u",(unsigned long)id,unsigned(hands.mode()),player.stamina(),id==91?199u:185u);return true;
}

void GameRuntime::advancePlayerHands(float dt,uint32_t previous_clip,float previous_time,bool source_cancel) {
    auto& hands=persistent_.player_.hands();if(!hands.running())return;
    const uint32_t expected=hands.activeClip();const auto mode=hands.mode();
    const auto& c=playerView(&map_.actors);const int i=animationIndex(c,expected);
    const bool active=player.state()==CharacterState::Acting && player.actionClipId()==expected;
    const bool mobile=player.state()==CharacterState::Idle || player.moving();
    const bool finished=i>=0 && previous_clip==expected && mobile &&
        previous_time+dt/c.anims[i].duration>=1.f-0.00001f;
    if(!active && !finished && previous_clip==expected && source_cancel &&
       (mobile || player.state()==CharacterState::Rolling || player.state()==CharacterState::Jumping) &&
       hands.exitAfterSourceCancel(expected)){
        if(mode!=hands.mode())applyPlayerHandMode();
        logf("player stance source-cancel clip=%lu t=%.6f mode=%u",(unsigned long)expected,previous_time,unsigned(hands.mode()));return;
    }
    if(i<0 || (!active && !finished) || player.health()<=0){hands.cancel();logf("player stance interrupted clip=%lu mode=%u state=%u",(unsigned long)expected,unsigned(hands.mode()),unsigned(player.state()));return;}
    const float time=finished?c.anims[i].duration:player.actionClipTime()*c.anims[i].duration;
    const uint32_t next=hands.sample(expected,time,finished,dt);
    if(mode!=hands.mode()){applyPlayerHandMode();logf("player stance commit clip=%lu mode=%u source_animation_completed=1",(unsigned long)expected,unsigned(hands.mode()));}
    if(next){CharacterController::ActionClip clip;const int a=animationIndex(c,next);
        if(a<0 || !actionClip(c,next,&clip) || !sourceActionWindows(c,unsigned(a),&clip,
            equippedActionInputs(persistent_.progression),true) ||
           !player.startAction(clip,player.position(),player.yaw())){hands.cancel();logf("player stance failed next=%lu reason=source-action-admission",(unsigned long)next);return;}
        logf("player stance phase clip=%lu mode=%u",(unsigned long)next,unsigned(hands.mode()));}
    if(hands.result()==HumanoidEquipment::Result::Completed)logf("player stance complete mode=%u SP=%.6f",unsigned(hands.mode()),player.stamina());
}

void GameRuntime::configurePlayerItems() {
    if(map_.actors.player_model<0)return;
    const CharacterData& c = playerView(&map_.actors);
    bool right_mask=false,left_mask=false;
    for(uint32_t i=0;i<c.material_count;++i) {
        right_mask |= c.materials[i].reserved==25;
        left_mask |= c.materials[i].reserved==26;
    }
    player_equipment_masks=right_mask && left_mask;
    CharacterController::ActionClip phases[3];
    bool found = true;
    float consume_time = -1;
    for (int i = 0; i < 3; ++i) {
        const int ai=animationIndex(c,7585+i);
        const bool bound=ai>=0 && actionClip(c,7585+i,&phases[i]) &&
            sourceActionWindows(c,unsigned(ai),&phases[i],equippedActionInputs(persistent_.progression),true);
        found=found && bound;
    }
    const int drink = animationIndex(c, 7586);
    if (drink >= 0) {
        const auto& a = c.anims[drink];
        const dsf::TaeEvent* events = characterClipEvents(c, uint32_t(drink));
        for (uint32_t i = 0; events && i < a.event_count; ++i) {
            const auto& e = events[i];
            if (e.type == 65) { consume_time = e.start; break; }
        }
    }
    logf("Estus source animation ready=%u; clips 7585/7586/7587 TAE65=%.6f",
         unsigned(found && estus_use.configure(phases, consume_time,player_source::kEstusSourceHeal*kNpcPhysicalScale)), consume_time);
    CharacterController::ActionClip soul_clip;
    consume_time = -1;
    const int soul_anim = animationIndex(c,player_source::kSoulClip);
    if (soul_anim >= 0) {
        const auto& a = c.anims[soul_anim];
        const dsf::TaeEvent* events = characterClipEvents(c, uint32_t(soul_anim));
        for (uint32_t i = 0; events && i < a.event_count; ++i) {
            const auto& e = events[i];
            if (e.type == 65) { consume_time = e.start; break; }
        }
    }
    const bool soul_ready = actionClip(c,player_source::kSoulClip,&soul_clip) &&
        std::fabs(consume_time-player_source::kSoulConsumeTime)<1e-5f &&
        soul_item_use.configure(soul_clip,consume_time);
    logf("soul item source animation ready=%u; goods=%lu clip=%lu TAE65=%.6f reward=%lu",
         unsigned(soul_ready),(unsigned long)player_source::kSoulGoods,(unsigned long)player_source::kSoulClip,
         consume_time,(unsigned long)player_source::kSoulReward);
    logf("Humanity source item action ready=%u; goods 500/501 share clip 7501 TAE65; effects 3290/3291",
         unsigned(soul_ready));
    bomb_use=BombUse{};
    for(unsigned style=0;style<BombUse::kStyles;++style) {
        const auto& source=bomb_source::kStyles[style];
        CharacterController::ActionClip bomb_clip;
        const int bomb=animationIndex(c,source.clip);
        unsigned cue_count=0;float cue=-1;bool dummy=false;
        for(uint32_t i=0;i<c.dummy_count;++i)dummy|=c.dummies[i].ref_id==int(source.dummy);
        const dsf::TaeEvent* bomb_events=bomb>=0?characterClipEvents(c,uint32_t(bomb)):nullptr;
        if(bomb_events)for(uint32_t i=0;i<c.anims[bomb].event_count;++i) {
            const auto& e=bomb_events[i];int32_t ref=-1;
            if(e.type==65 && e.param_size>=4){std::memcpy(&ref,e.params,4);if(ref==int(source.dummy)){++cue_count;cue=e.start;}}
        }
        const bool bomb_ready=dummy && cue_count==1 && actionClip(c,source.clip,&bomb_clip) &&
            sourceActionWindows(c,unsigned(bomb),&bomb_clip,equippedActionInputs(persistent_.progression),true) &&
            bomb_use.configure(bomb_clip,cue,style);
        if(style==0)logf("Firebomb source action ready=%u clip=7550 TAE65=%.6f dummy17=%u",unsigned(bomb_ready),cue,unsigned(dummy));
        else logf("Thrown goods source action ready=%u clip=%lu TAE65=%.6f dummy%lu=%u",unsigned(bomb_ready),
                  (unsigned long)source.clip,cue,(unsigned long)source.dummy,unsigned(dummy));
    }
    CharacterController::ActionClip bow_clips[5];
    const uint32_t bow_ids[]={bow_source::kDraw,bow_source::kHold,bow_source::kFire,bow_source::kWeakFire,bow_source::kEmpty};
    bool bow_ready=true;
    for(unsigned i=0;i<5;++i)bow_ready=actionClip(c,bow_ids[i],&bow_clips[i]) && bow_ready;
    for(unsigned i:{2u,3u}) {
        const int index=animationIndex(c,bow_ids[i]);
        bow_ready=index>=0 && sourceActionWindows(c,unsigned(index),&bow_clips[i],equippedActionInputs(persistent_.progression)) && bow_ready;
    }
    for(uint32_t id:{bow_source::kFire,bow_source::kWeakFire}) {
        const int ai=animationIndex(c,id);unsigned found=0;
        const dsf::TaeEvent* fire_events=ai>=0?characterClipEvents(c,uint32_t(ai)):nullptr;
        if(fire_events)for(uint32_t i=0;i<c.anims[ai].event_count;++i) {
            const auto& e=fire_events[i];
            int32_t words[4];memcpy(words,e.params,sizeof(words));
            if(e.type==2 && e.start==0 && words[0]==2 && words[1]==30 && words[2]==300 && words[3]==0)++found;
        }
        bow_ready=bow_ready && found==1;
    }
    const auto* bow=supportedEquipment(bow_source::kWeapon);
    const bool under_stats=!bow || unsigned(persistent_.progression.stats().get(Attribute::Strength))*3/2<bow->required_strength || persistent_.progression.stats().get(Attribute::Dexterity)<bow->required_dexterity;
    bow_ready=bow_ready && bow_use.configure(bow_clips,under_stats);
    bool muzzle_ready=false;
    for(uint32_t i=0;i<c.dummy_count;++i)muzzle_ready|=c.dummies[i].ref_id==bow_source::kMuzzle;
    if(!muzzle_ready)bow_use=BowUse{};
    logf("player bow source phases ready=%u under_stats=%u muzzle_dummy2=%u; ammo behavior 101000300 -> Bullet500, native current stat curve",
         unsigned(bow_ready && muzzle_ready),unsigned(under_stats),unsigned(muzzle_ready));

}

visuals::CoatingFrame GameRuntime::playerCoatingFrame() {
    const auto& effect=persistent_.player_.effects().coating();const auto& a=map_.actors;
    if(!effect.goods || player.health()<=0 || a.player_model<0 || !a.scratch_model)return {};
    const auto& cd=playerView(&a);const int blade=playerWeaponBlade(cd,effect.weapon);
    Mat34 bone;const PoseSource pose{nullptr,{},a.scratch_model};
    if(blade<0 || !pose.bone(cd.hit_volumes[blade].bone,&bone))return {};
    CharTransform t;t.position=player.position();quatFromYaw(player.yaw()+float(M_PI),t.rotation);
    return visuals::coatingPresentation(effect,mul34(transformMatrix(t),bone));
}

bool GameRuntime::beginConsumable(uint32_t goods,bool confirmed) {
    if (estus_use.active() || soul_item_use.active() || bomb_use.active() || effect_item_use.active() || bow_use.active()) return false;
    const auto* resin=coating_source::item(goods);
    // Darksign shares Homeward Bone's use clip, commit and destination (darksign_source.h).
    const bool darksign=goods==darksign_source::kGoods;
    const bool homeward=goods==homeward_source::kGoods || darksign;
    if(goods==status_source::kMossGoods || resin || homeward) {
        if(map_.actors.player_model<0)return false;
        const uint32_t weapon=homeward?homewardDestination(persistent_.progression):resin?persistent_.progression.weapon():0;
        const unsigned slot=resin?persistent_.progression.activeHand(false):0;
        if(homeward && (!weapon || !persistent_.progression.has(goods) || !maps_ ||
            persistent_.crow_return_arrival_ || persistent_.homeward_arrival_ ||
            !persistent_.player_.canTravel() || !player.grounded() || player.guarding() ||
            (player.state()!=CharacterState::Idle && !player.moving() && !player.canTransition(CharacterController::ActionClip::Item)) ||
            !maps_->returnAvailable(world_maps::name(world_maps::checkpointMap(weapon)),weapon)))return false;
        if(resin && (!persistent_.player_.effects().canCoat(goods,weapon,slot) ||
                     persistent_.player_.hands().running()))return false;
        const uint32_t clip_id=homeward?homeward_source::kClip:resin?coating_source::kClip:status_source::kMossClip;
        const float commit_time=homeward?homeward_source::kCommit:resin?coating_source::kCommit:status_source::kMossCommit;
        const auto& data=playerView(&map_.actors);
        const int anim=animationIndex(data,clip_id);
        CharacterController::ActionClip clip;unsigned commits=0;float at=-1;
        if(anim<0 || !actionClip(data,clip_id,&clip) ||
           !sourceActionWindows(data,unsigned(anim),&clip,equippedActionInputs(persistent_.progression),true))return false;
        const dsf::TaeEvent* events=characterClipEvents(data,uint32_t(anim));
        for(unsigned i=0;events && i<data.anims[anim].event_count;++i) {
            const auto& event=events[i];int32_t dummy=-1;
            if(event.type==65 && event.param_size>=4){std::memcpy(&dummy,event.params,4);if(dummy==1){++commits;at=event.start;}}
        }
        if(commits!=1 || std::fabs(at-commit_time)>1e-5f)return false;
        if(homeward && !confirmed) {
            if(!ui_ready || ui.dialogueActive() || homeward_confirmation_)return false;
            ds::ui::DialogueSnapshot dialog;dialog.active=true;dialog.choice_count=2;dialog.selected_choice=1;
            std::snprintf(dialog.speaker,sizeof(dialog.speaker),darksign?"Darksign":"Homeward Bone");
            std::snprintf(dialog.text,sizeof(dialog.text),darksign?"Return to the last bonfire? All souls and Humanity will be lost.":
                          "Use this bone to return?");
            std::snprintf(dialog.choices[0],sizeof(dialog.choices[0]),"Yes");
            std::snprintf(dialog.choices[1],sizeof(dialog.choices[1]),"No");
            homeward_confirmation_=true;homeward_confirmation_goods_=goods;ui.closeMenu();ui.setDialogue(dialog);return true;
        }
        const bool started=effect_item_use.begin(player,persistent_.progression,goods,clip,at,weapon,slot);
        if(started)logf("effect item started goods=%lu quantity=%lu clip=%lu TAE65=%.9f target=%lu slot=%u",
            (unsigned long)goods,(unsigned long)persistent_.progression.quantity(goods),(unsigned long)clip.clip_id,at,
            (unsigned long)weapon,slot);
        return started;
    }
    const bool started = goods == 201 ? estus_use.begin(player,persistent_.progression) :
        bomb_source::item(goods) ? bomb_use.begin(player,persistent_.progression,goods) :
        soul_item_use.begin(player,persistent_.progression,goods);
    if (started) {
        logf("consumable started goods=%lu quantity=%lu clip=%lu; awaiting source TAE65",
             (unsigned long)goods,(unsigned long)persistent_.progression.quantity(goods),
             (unsigned long)player.actionClipId());
    }
    return started;

}

bool GameRuntime::commitHomeward(uint32_t destination,uint32_t goods) {
    const bool darksign=goods==darksign_source::kGoods;
    if(!darksign && goods!=homeward_source::kGoods)return false;
    if(!maps_ || persistent_.crow_return_arrival_ || persistent_.homeward_arrival_ ||
       !destination || destination!=homewardDestination(persistent_.progression) || player.health()<=0 ||
       player.state()!=CharacterState::Acting || player.actionClipId()!=homeward_source::kClip)return false;
    // Prepare the bounded inventory value first. A failed request publishes no
    // debit. After publication the loader owns rollback, with no automatic refund.
    auto next=persistent_.progression;
    // Homeward Bone is consumed; the Darksign is kept (isConsume 0) and clears souls and Humanity.
    if(darksign){if(!next.has(goods))return false;next.clearSoulsAndHumanity();}
    if((!darksign && !next.consume(homeward_source::kGoods)) ||
       !maps_->requestReturn(world_maps::name(world_maps::checkpointMap(destination)),destination,
                             player.position(),player.yaw()))return false;
    persistent_.progression=next;
    player.cancelAction(homeward_source::kClip);effect_item_use.cancel();combat_input.clear();
    saveProgression(true); // seal the debit before suppressing provisional map saves
    persistent_.map_transfer_before_=persistent_.progression;
    persistent_.homeward_arrival_=destination;
    releaseLock(LockLoss::Reset);
    logf("Homeward committed goods=%lu destination=%lu remaining=%lu souls=%lu humanity=%lu; transfer queued",
        (unsigned long)goods,(unsigned long)destination,(unsigned long)next.quantity(goods),
        (unsigned long)next.souls(),(unsigned long)next.humanity());
    return true;
}

void GameRuntime::releaseLock(LockLoss reason) {
    lock_switch_input.reset();
    if (!lock.locked()) return;
    const int t = lock.target();
    lock.release(reason);
    follow.clearLockTarget();
    lock_log.add("lock-on: released %s (%s, frame %lu)", targetName(&map_.actors, t),
                 lockLossName(reason), (unsigned long)frame);

}
}
