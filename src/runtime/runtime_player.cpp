#include "game_runtime.h"
#include "gameplay/character/bomb_source_tables.h"
#include "gameplay/character/source_locomotion.h"
#include "gameplay/progression/player_status.h"
#include "homeward_return.h"
namespace ds::runtime {
using namespace ds::app;
namespace { constexpr float kBurnReach=60; } // m from the player: how far enemies burn on a hot floor
void GameRuntime::refreshPlayerStats(bool equipment_change) {
    const auto& state=persistent_.progression;
    if(persistent_.player_.effects().synchronizeCoating(state.weapon(),state.activeHand(false)))
        logf("weapon coating cleared after right-hand equipment change weapon=%lu slot=%u",
             (unsigned long)state.weapon(),state.activeHand(false));
    player.setResourceMaximums(equippedMaxHealth(state),equippedMaxStamina(state),equipment_change);
    applyResistances(state,persistent_.player_.effects());
    auto combat=player.combatSettings();
    applyKnightGuard(state.shield(),&combat,state.stats(),false,state.wearFactor(ItemKind::Weapon,state.shield()));
    applyKnightResources(state,&combat);
    applyKnightArmor(state,&combat,player.health()/player.maxHealth());player.setCombatSettings(combat);
    applyPlayerBuffSettings();
    const auto inputs=equippedActionInputs(state);
    bindPlayerEvades(&map_.actors,player,inputs,playerRollClass());
    bindPlayerReactionWindows(&map_.actors,player,inputs,state.shield());
    if(map_.actors.player_hands)applyPlayerHandMode();
    configurePlayerItems();
    logf("player stats level=%u HP=%.3f/%.3f stamina=%.0f/%.0f equip_max=%.1f roll=%u STR=%u DEX=%u",
         state.stats().level,player.health(),player.maxHealth(),player.stamina(),player.maxStamina(),
         equippedMaxLoad(state),equippedWeightClass(state),
         state.stats().get(Attribute::Strength),state.stats().get(Attribute::Dexterity));
}

void GameRuntime::applyPlayerBuffSettings() {
    const auto& effects=persistent_.player_.effects();
    const auto* effect=effects.activeEffect();
    player_buff_serial_=effects.buffSerial();
    map_.actors.player_attack_rate=effect?effect->attack:1.f;
    // applyKnightResources writes the recovery the effect adds to.
    auto combat=player.combatSettings();
    applyKnightResources(persistent_.progression,&combat);
    combat.noise=equippedNoise(persistent_.progression);combat.sight=equippedSight(persistent_.progression);
    applyPlayerBuff(effect,&combat);
    player.setCombatSettings(combat);
    map_.actors.player_silence=effects.silence();
    if((effects.ward()!=nullptr)!=player_warded_ && map_.actors.player_hands)applyPlayerHandMode();
    if(effect)logf("player effect active source=%lu effect=%lu attack=%.2f cut=%.2f/%.2f/%.2f/%.2f stamina=%.1f sight=%.2f noise=%.2f",
        (unsigned long)effect->source,(unsigned long)effect->effect,effect->attack,effect->cut[0],effect->cut[1],
        effect->cut[2],effect->cut[3],effect->stamina,combat.sight,combat.noise);
}

// What the blows of this frame have worn. The numbers an item gives change only with its state.
void GameRuntime::applyWear() {
    auto& state=persistent_.progression;auto& changed=map_.actors.wear_changed;
    const auto contacts=player.takeWearContacts();
    const uint32_t guard=persistent_.player_.hands().mode()==HumanoidWeaponMode::RightTwoHand?state.weapon():state.shield();
    for(unsigned i=0;i<unsigned(contacts.guard)+contacts.broken;++i)changed|=uint8_t(state.wearWeapon(guard,i>=contacts.guard));
    for(unsigned i=0;i<contacts.body;++i)changed|=uint8_t(state.wearArmor()<<1);
    if(!changed)return;
    refreshPlayerStats();
    using durability::State;
    State weapon=State::Intact,armor=State::Intact;
    for(const uint32_t id:{state.weapon(),state.shield()})weapon=std::max(weapon,state.wearState(ItemKind::Weapon,id));
    for(unsigned slot=4;slot<8;++slot)armor=std::max(armor,state.wearState(ItemKind::Protector,state.equipped(EquipmentSlot(slot))));
    logf("equipment wear: changed=%u weapon=%u armour=%u RH=%u LH=%u",unsigned(changed),unsigned(weapon),unsigned(armor),
         unsigned(state.wear(ItemKind::Weapon,state.weapon()).points),unsigned(state.wear(ItemKind::Weapon,state.shield()).points));
    // The original's HUD says as much when a state gets worse.
    if(ui_ready)ui.postMessage(changed&1?(weapon==State::Broken?"Weapon broken":"Weapon at risk"):
                               armor==State::Broken?"Armor broken":"Armor at risk",3.f,true);
    changed=0;
}

void GameRuntime::equipmentImproved() {
    requestPlayerWeaponPacks(&map_.actors,persistent_.progression);
    refreshPlayerStats(true);
    logf("equipment improved: RH=%lu LH=%lu souls=%lu",(unsigned long)persistent_.progression.weapon(),
         (unsigned long)persistent_.progression.shield(),(unsigned long)persistent_.progression.souls());
    saveProgression(true);
}
bool GameRuntime::changePlayerEquipment(const ds::ui::UIAction& action) {
    using ds::ui::UIActionType;using ds::ui::ItemSpace;
    const unsigned slot=action.slot;const bool activate=action.type==UIActionType::ActivateHandSlot;
    const uint32_t id=action.type==UIActionType::UnequipItem?0:action.item.id;
    if(slot>=10 || (activate && slot>=4) || !player_equipment_masks || map_.actors.player_model<0 ||
       (player.state()!=CharacterState::Idle && !player.moving()) || player.health()<=0 || !player.grounded() ||
       player.guarding() || map_.actors.critical.active() || map_.actors.attack.parry ||
       persistent_.player_.hands().running() || estus_use.active() || soul_item_use.active() || bomb_use.active() || spell_use.active() || effect_item_use.active() || bow_use.active())return false;
    if(!activate && id && action.item.space!=(slot<4?ItemSpace::Weapon:slot<8?ItemSpace::Armor:ItemSpace::Ring))return false;
    const auto& data=playerView(&map_.actors);
    if(slot<4 && !playerEquipmentPresent(&map_.actors,activate?persistent_.progression.equipped(EquipmentSlot(slot)):id,slot>=2))return false;
    if(slot>=4 && slot<8 && id) {
        const int bit=creation_source::armorBit(protectorBase(id));
        bool present=false;for(unsigned i=0;i<data.material_count;++i)present|=bit>=0 && data.materials[i].reserved==bit+1;
        // Pack armor is not in c0000: its ar_<id>.dsa must be on the card.
        if(bit<0 && player_body_source::packArmor(id))present=playerArmorPackAvailable(&map_.actors,id);
        if(!present)return false;
    }
    if(activate?!persistent_.progression.activateHand(slot>=2,slot%2):!persistent_.progression.equip(EquipmentSlot(slot),id))return false;
    // A new class streams in (update/commit); its attacks are refused until it is in the view.
    requestPlayerWeaponPacks(&map_.actors,persistent_.progression);
    if(slot>=4 && slot<8) {
        uint32_t armor[4];for(unsigned i=0;i<4;++i)armor[i]=persistent_.progression.equipped(EquipmentSlot(i+4));
        syncPlayerArmorPacks(&map_.actors,&renderer,armor);
    }
    // A left attack waiting for Y belongs to the item that was in hand: drop it with the queue.
    combat_input.clear();left_chord.reset();
    // Preserve the authoritative stance for compatible straight swords and for
    // inactive/offhand slot changes. Empty hands and non-sword families have no
    // supported RightTwoHand action family and return to the source 1H owner.
    const auto* next_weapon=supportedEquipment(persistent_.progression.weapon());
    if(slot<4 && !twoHandStance(next_weapon))persistent_.player_.hands().reset();
    refreshPlayerStats(true);
    logf("loadout transaction slot=%u action=%u item=%lu RH=%lu/%lu active=%u LH=%lu/%lu active=%u armor=%lu,%lu,%lu,%lu rings=%lu,%lu weight=%.3f max=%.3f roll=%u HP=%.6f/%.6f SP=%.6f/%.6f poise=%.3f defense=%.3f",
        slot,unsigned(action.type),(unsigned long)id,(unsigned long)persistent_.progression.equipped(EquipmentSlot::RightHand1),(unsigned long)persistent_.progression.equipped(EquipmentSlot::RightHand2),persistent_.progression.activeHand(false),
        (unsigned long)persistent_.progression.equipped(EquipmentSlot::LeftHand1),(unsigned long)persistent_.progression.equipped(EquipmentSlot::LeftHand2),persistent_.progression.activeHand(true),
        (unsigned long)persistent_.progression.equipped(EquipmentSlot::Head),(unsigned long)persistent_.progression.equipped(EquipmentSlot::Chest),(unsigned long)persistent_.progression.equipped(EquipmentSlot::Hands),(unsigned long)persistent_.progression.equipped(EquipmentSlot::Legs),
        (unsigned long)persistent_.progression.equipped(EquipmentSlot::Ring1),(unsigned long)persistent_.progression.equipped(EquipmentSlot::Ring2),
        equippedWeight(persistent_.progression),equippedMaxLoad(persistent_.progression),equippedWeightClass(persistent_.progression),player.health(),player.maxHealth(),player.stamina(),player.maxStamina(),player.combatSettings().poise_max,player.combatSettings().source_defense[0]);
    return true;
}

// The keys lie compact in the file (dsconv.compact_keys), so a step reads and copies little: the largest packs'
// 600-700 KB of keys stream in about 20 updates, under a second at 30 FPS, without a frame that stops the game.
void GameRuntime::streamWeaponPacks() {
    if(!map_.actors.weapon_packs_active)return;
    requestPlayerWeaponPacks(&map_.actors,persistent_.progression);
    map_.actors.weapon_packs.update(kWeaponPackStepBytes);
}

// Spell casts: the cast clips of magic_source::kCastClips (TAE64 cue) and the failed casts. They live
// in the catalyst pack wp_a41, so they are ready only while it is in the player's view: configured at
// every stats refresh and again whenever a commit changes the view (the pack streams in after equip).
void GameRuntime::configurePlayerSpells() {
    if(map_.actors.player_model<0)return;
    const auto& c=playerView(&map_.actors);
    spell_use.clear();unsigned cast_ready=0;
    const auto take=[&](uint32_t id) {
        CharacterController::ActionClip clip;const int index=id && !spell_use.holds(id)?animationIndex(c,id):-1;
        if(index>=0 && actionClip(c,id,&clip) &&
           sourceActionWindows(c,unsigned(index),&clip,equippedActionInputs(persistent_.progression),true) && spell_use.configure(clip))++cast_ready;
    };
    for(uint32_t id:magic_source::kFailedClips)take(id);
    // One pack is in the view, the one of the selected spell's motion.
    const auto* chosen=magic_source::spell(persistent_.progression.selectedSpell());
    for(const auto& cast:magic_source::kCastClips)if(chosen && cast.motion==chosen->motion)for(uint32_t id:{cast.wind,cast.clip,cast.release})take(id);
    logf("spell cast animations ready=%u spell=%lu right=%u left=%u",cast_ready,(unsigned long)(chosen?chosen->id:0),
         unsigned(chosen && spell_use.ready(chosen->id,1)),unsigned(chosen && spell_use.ready(chosen->id,0)));
}

void GameRuntime::commitWeaponPacks() {
    // AnimationState holds clip ids, not view indices: nothing of it re-resolves. A cast in progress
    // keeps its clip: the catalyst pack leaves the view only after the catalyst is unequipped, which
    // changePlayerEquipment refuses while spell_use is active, and the spell's pack is not requested then.
    if(!spell_use.active())requestPlayerCastPack(&map_.actors,persistent_.progression);
    requestPlayerRollPack(&map_.actors,persistent_.progression);
    if(commitPlayerWeaponPacks(&map_.actors,&player))spell_clips_changed_=rolls_changed_=true;
    // The guard's clips come a few frames after the hands close on the weapon, and leave with it.
    const uint32_t both=persistent_.player_.hands().mode()==HumanoidWeaponMode::RightTwoHand?persistent_.progression.weapon():0;
    if(map_.actors.player_hands && requestPlayerGuardPack(&map_.actors,both)!=map_.actors.guard_family)applyPlayerHandMode();
    if(rolls_changed_ && player.state()!=CharacterState::Rolling) {
        rolls_changed_=false;
        const unsigned rolls=playerRollClass();
        if(rolls==kNimbleRollClass)bindPlayerEvades(&map_.actors,player,equippedActionInputs(persistent_.progression),rolls);
    }
    if(spell_clips_changed_ && !spell_use.active()){configurePlayerSpells();spell_clips_changed_=false;}
    // The meshes of the equipped pack items whose packs entered the view (drawn from this frame on);
    // copies no longer drawn (pack left the view, item unequipped) are freed after beginFrame.
    syncPlayerWeaponPackGpu(&map_.actors,&renderer,persistent_.progression.weapon(),persistent_.progression.shield(),true);
    syncPlayerWeaponRigs(&map_.actors,&renderer,persistent_.progression.weapon(),persistent_.progression.shield());
    syncPlayerDisguise(&map_.actors,&renderer,map_.map_dir,persistent_.player_.effects().disguised());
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
    if(!bindPlayerLocomotion())return false;
    map_.actors.player_hands=&hands;applyPlayerHandMode();
    logf("player hands ready mode=%u transitions=91/30/40/86 base=0/10",unsigned(hands.mode()));return true;
}

bool GameRuntime::bindPlayerLocomotion() {
    const auto& state=persistent_.progression;
    const bool two=persistent_.player_.hands().mode()==HumanoidWeaponMode::RightTwoHand;
    player_movement_=persistent_.player_.effects().movement();
    bool dry=player_movement_!=PlayerEffects::Movement::DeepWater;
    for(uint32_t ring:ailment_source::kDryRings)dry|=wearsRing(state,ring);
    const bool iron=player_movement_==PlayerEffects::Movement::Iron;
    const unsigned weight=iron?kOverloadedClass:equippedWeightClass(state)+(player_movement_==PlayerEffects::Movement::Walk?locomotion_source::kWalkOnly:
                                                      dry?0:locomotion_source::kDeepWater);
    if(iron!=iron_feet_){iron_feet_=iron;bindPlayerEvades(&map_.actors,player,equippedActionInputs(state),playerRollClass());}
    uint32_t missing=0;
    const bool bound=bindSourceLocomotion(playerView(&map_.actors),player,weight,two,&missing);
    logf("player locomotion source class=%u hand=%u bound=%u missing=%lu sprint_interval=%.3f",weight,unsigned(two),unsigned(bound),(unsigned long)missing,locomotion_source::kSprintInterval);
    return bound;
}

int GameRuntime::playerFloor() {
    if(!map_.floor_effects || !player.grounded())return -1;
    const Vec3 feet=player.position();CollisionHit hit;
    // The floor of the map itself: on an object or a lift above it the feet are not in the swamp.
    // What the player walks on: the planes that carry only sounds or zones lie over most of Blighttown's swamp.
    CollisionFilter solid;solid.accept=PlayerCollisionLayers::accept;solid.user=&map_.player_collision_layers;
    if(!map_.col_query.raycast(feet+Vec3(0,.5f,0),Vec3(0,-1,0),.8f,solid,&hit))return -1;
    return hit.surface.material;
}

// Lava. An effect of the floor strikes at once and then every interval; it stays its endurance after the last step on it,
// so a short hop off the lava does not start the count again (native 0x4021A0, 0x4081F0).
void GameRuntime::burnOnFloor(int material,float dt) {
    for(unsigned k=0;k<std::size(ailment_source::kBurns);++k) {
        const auto& b=ailment_source::kBurns[k];auto& t=floor_burn_[k];
        if(material>=0 && material%100==b.material)t.left=b.endurance;else t.left-=dt;
        if(t.left<=0){t={};continue;}
        if((t.wait-=dt)>0)continue;
        t.wait+=b.interval;
        if(b.shielded && wearsRing(persistent_.progression,ailment_source::kBurnRing))continue;
        const combat_source::NpcAttack blow{b.attack,0,0,true,0,b.fire,0,b.attribute,0,0,b.undodged};
        const float before=player.health();
        const auto result=player.hit(sourceNpcHit(blow,player.position(),kNpcPhysicalScale,&player.combatSettings()));
        logf("burning floor source=%lu player result=%s HP=%.5f->%.5f frame=%lu",(unsigned long)b.attack,hitResultName(result),before,
             player.health(),(unsigned long)frame);
    }
}

// The same for the enemies near the player: a part of them each step, everybody once in an interval.
void GameRuntime::burnEnemiesOnFloor() {
    if(!map_.floor_burns)return;
    auto& A=map_.actors;
    for(const auto& b:ailment_source::kBurns) {
        if(!b.shielded)continue;              // the other blow is for the player alone
        const int turns=int(b.interval/FixedStep::kStep+.5f);
        burn_turn_=(burn_turn_+1)%turns;
        for(int i=burn_turn_;i<A.actor_count;i+=turns) {
            const auto& a=A.actors[i];
            const auto* source=a.touchable()?sourceNpcVariant(a.progression_key):nullptr;
            if(!source || ailment_source::burnProof(source->npc))continue;
            const Vec3 feet=actorFeet(&A,i),gap=feet-player.position();CollisionHit hit;
            CollisionFilter solid;solid.accept=PlayerCollisionLayers::accept;solid.user=&map_.player_collision_layers;
            if(!(dot(gap,gap)<kBurnReach*kBurnReach) || !map_.col_query.raycast(feet+Vec3(0,.5f,0),Vec3(0,-1,0),.8f,solid,&hit) ||
               hit.surface.material%100!=b.material)continue;
            const float before=a.health;
            receiveNpcBlow(&A,i,damageAfterDefense(b.fire,source->defense[5]),NpcFlinch::None,persistent_.progression,gameplayCollision());
            logf("burning floor source=%lu NPC=%lu HP=%.5f->%.5f frame=%lu",(unsigned long)b.attack,(unsigned long)a.progression_key,
                 before,a.health,(unsigned long)frame);
        }
    }
}

// The clips off an edge are in the reaction pack, which arrives a little after the map.
void GameRuntime::bindFallClips() {
    const auto& c=playerView(&map_.actors);const int start=animationIndex(c,kFallStart);
    const bool ready=start>=0 && animationIndex(c,kFallLoop)>=0;
    player_animation.setFall(ready?kFallStart:0,ready?kFallLoop:0,ready?c.anims[start].duration:0);
}

void GameRuntime::landPlayer(float height) {
    if(map_.actors.player_model<0 || player.health()<=0)return;
    const auto& state=persistent_.progression;const float most=equippedMaxLoad(state);
    const uint32_t id=most>0?landingClip(height,equippedWeight(state)/most*100):0;
    if(!id)return;
    const auto& c=playerView(&map_.actors);const int index=animationIndex(c,id);
    CharacterController::ActionClip clip;
    if(index<0 || !actionClip(c,id,&clip) || !sourceActionWindows(c,unsigned(index),&clip,equippedActionInputs(state)) || !player.land(clip))return;
    logf("player landing height=%.2f clip=%lu frame=%lu",height,(unsigned long)id,(unsigned long)frame);
}

void GameRuntime::applyPlayerHandMode() {
    const bool two=persistent_.player_.hands().mode()==HumanoidWeaponMode::RightTwoHand;
    const auto& state=persistent_.progression;auto settings=player.combatSettings();
    applyKnightGuard(two?state.weapon():state.shield(),&settings,state.stats(),two,
                     state.wearFactor(ItemKind::Weapon,two?state.weapon():state.shield()));
    const auto* ward=two?nullptr:persistent_.player_.effects().ward();
    applyWard(ward,&settings);player_warded_=ward!=nullptr;
    const uint32_t family=requestPlayerGuardPack(&map_.actors,two?state.weapon():0);
    map_.actors.guard_family=settings.source_guard_family=family;
    player.setCombatSettings(settings);
    auto clips=player_animation.clips();
    clips.idle=two?100000:0;clips.walk=two?100200:200;clips.run=two?100500:500;
    clips.walk_back=two?100201:201;clips.walk_left=two?100202:202;clips.walk_right=two?100203:203;
    const auto* equipment=supportedEquipment(two?state.weapon():state.shield());
    const unsigned motion=equipment && !family?equipment->guard_motion:0;
    const bool guards=two?twoHandGuard(equipment):equipment && equipment->can_guard;
    clips.guard_start=guards ? family+100+motion*2:0;
    clips.guard=guards ? family+1+motion*2:0;
    if(map_.actors.player_model>=0){const auto& c=playerView(&map_.actors);
        const int i=animationIndex(c,clips.guard_start);if(i>=0)clips.guard_start_seconds=c.anims[i].duration;
        bindPlayerReactionWindows(&map_.actors,player,equippedActionInputs(state),two?state.weapon():state.shield(),family);}
    if(map_.actors.player_model>=0)bindPlayerLocomotion();
    player_animation.setClips(clips);
    logf("player hand mode=%u effective_STR=%u weapon=%lu shield_owned=%lu guard=%lu equip_weight_unchanged=1",
        unsigned(two),unsigned(two?state.stats().get(Attribute::Strength)*moveset_source::kTwoHandStrength:state.stats().get(Attribute::Strength)),
        (unsigned long)state.weapon(),(unsigned long)state.shield(),(unsigned long)clips.guard);
}

// D-pad up of the original; the bottom-screen spell row does it too.
void GameRuntime::cyclePlayerSpell() {
    if(!persistent_.progression.cycleSpell())return;
    if(ui_ready)ui.postItemNotice(ds::ui::goods(persistent_.progression.selectedSpell()),persistent_.progression.selectedSpellUses(),1.5f);
    logf("spell selected id=%lu uses=%u",(unsigned long)persistent_.progression.selectedSpell(),
         unsigned(persistent_.progression.selectedSpellUses()));
}

// D-pad left / right of the original: the hand's other slot. As on the bottom screen, an empty one is not taken.
void GameRuntime::swapPlayerHand(bool left) {
    const auto& p=persistent_.progression;
    ds::ui::UIAction action;action.type=ds::ui::UIActionType::ActivateHandSlot;
    action.slot=uint8_t((left?2:0)+(p.activeHand(left)?0:1));
    const uint32_t item=p.equipped(EquipmentSlot(action.slot));
    if(!item)return;
    const bool swapped=changePlayerEquipment(action);
    if(!ui_ready)return;
    if(swapped)ui.postItemMessage({ds::ui::ItemSpace::Weapon,item}," in hand",1.5f);
    else ui.postMessage("Cannot switch weapons now",1.5f,true);
}

bool GameRuntime::startPlayerHandSwitch() {
    auto& hands=persistent_.player_.hands();const auto* w=supportedEquipment(persistent_.progression.weapon());
    if(!hands.ready() || hands.running() || !twoHandStance(w) || !player.grounded())return false;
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
    CharacterController::ActionClip keeper_clip;
    const bool keeper_ready=actionClip(c,player_source::kKeeperSoulClip,&keeper_clip) &&
        soul_item_use.configure(keeper_clip,player_source::kKeeperSoulConsumeTime);
    if(!keeper_ready)logf("Fire Keeper Soul animation %lu missing: its goods stay unusable",(unsigned long)player_source::kKeeperSoulClip);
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
    configurePlayerSpells();
}

// The launcher of that hand with its clips, just before it is drawn: they live in its class pack, which streams in
// after the weapon is equipped. Returns null, or why it cannot fire.
const char* GameRuntime::prepareLauncher(bool left) {
    const auto& p=persistent_.progression;
    const uint32_t item=left?p.shield():p.weapon();
    const auto* launcher=rangedWeapon(item);const auto* equipment=supportedEquipment(item);
    if(!launcher || !equipment || map_.actors.player_model<0)return "launcher";
    const bool both=!left && (launcher->bow || persistent_.player_.hands().mode()==HumanoidWeaponMode::RightTwoHand);
    const auto hand=left?BowUse::Hand::Left:both?BowUse::Hand::Both:BowUse::Hand::Right;
    const auto& stance=launcher->stance[unsigned(hand)];
    if(!stance.fire)return "stance";
    if(const char* refusal=playerWeaponRefusal(&map_.actors,item))return refusal;
    const auto& c=playerView(&map_.actors);
    const bool under_stats=!meetsRequirements(*equipment,p.stats(),both);
    uint32_t ids[BowUse::kClips];BowUse::clipIds(stance,under_stats,ids);
    CharacterController::ActionClip clips[BowUse::kClips];
    for(unsigned i=0;i<BowUse::kClips;++i) {
        if(!ids[i])continue;
        const int index=animationIndex(c,ids[i]);
        if(index<0 || !actionClip(c,ids[i],&clips[i]))return "weapon-pack-clips";
        // Shooting and reloading end where their TAE0 windows let the next action in; a crossbow's shot has none.
        if((i==2 || i==3) && !sourceActionWindows(c,unsigned(index),&clips[i],equippedActionInputs(p),true))return "source-windows";
    }
    return bow_use.configure(*launcher,hand,under_stats,clips)?nullptr:"configure";
}

void GameRuntime::drawLauncher(bool left,float yaw) {
    auto& p=persistent_.progression;
    const char* refusal=prepareLauncher(left);
    if(refusal) {
        logf("player launcher refused reason=%s item=%lu left=%u",refusal,(unsigned long)(left?p.shield():p.weapon()),unsigned(left));
        if(ui_ready)ui.postMessage(weaponPackRefusal(refusal)?weaponPackRefusalMessage(refusal):"Weapon animation assets missing",1.5f,true);
        return;
    }
    const auto kind=bow_use.launcher()->ammo;
    if(!bow_use.begin(player,p,yaw)) {
        if(ui_ready)ui.postMessage("Cannot shoot now",1.5f,true);
        return;
    }
    const uint32_t left_over=p.quantity(ItemKind::Weapon,p.ammo(kind));
    logf("player bow draw phase=%u ammo=%lu id=%lu hand=%u under_stats=%u",unsigned(bow_use.phase()),(unsigned long)left_over,
         (unsigned long)p.ammo(kind),unsigned(bow_use.hand()),unsigned(bow_use.underStats()));
    if(ui_ready && !left_over)ui.postMessage(kind==bow_source::AmmoKind::Bolt?"No bolts of the chosen kind":"No arrows of the chosen kind",1.5f,true);
}

visuals::CoatingFrame GameRuntime::playerCoatingFrame() {
    const auto& effect=persistent_.player_.effects().coating();const auto& a=map_.actors;
    if(!effect.goods || coating_source::item(effect.goods)->hidden || player.health()<=0 || a.player_model<0 || !a.scratch_model)return {};
    const auto& cd=playerView(&a);const int blade=playerWeaponBlade(cd,effect.weapon);
    Mat34 bone;const PoseSource pose{nullptr,{},a.scratch_model};
    if(blade<0 || !pose.bone(cd.hit_volumes[blade].bone,&bone))return {};
    CharTransform t;t.position=player.drawnFeet();quatFromYaw(player.yaw()+float(M_PI),t.rotation);
    return visuals::coatingPresentation(effect,mul34(transformMatrix(t),bone));
}

unsigned GameRuntime::playerRollClass()const {
    return persistent_.player_.effects().movement()==PlayerEffects::Movement::Iron?kOverloadedClass:equippedRollClass(persistent_.progression);
}

bool GameRuntime::beginSpellCast(uint8_t hand,bool confirmed) {
    if (estus_use.active() || soul_item_use.active() || bomb_use.active() || spell_use.active() || effect_item_use.active() || bow_use.active() ||
        player.health()<=0 || ui.menuOpen() || ui.dialogueActive()) return false;
    auto& p=persistent_.progression;
    const uint32_t id=p.selectedSpell();const auto* spell=magic_source::spell(id);
    if(!spell){if(ui_ready)ui.postMessage("No spell attuned",1.5f,true);return false;}
    if(!catalystCasts(hand?p.weapon():p.shield(),spell->school)) {
        if(ui_ready)ui.postMessage("This catalyst cannot cast that spell",1.5f,true);return false;
    }
    const auto& effects=persistent_.player_.effects();
    // Vow of Silence binds its caster too: the cast fails (native 0x404310).
    const bool failed=p.selectedSpellUses()==0 || (effects.silence()>0 && spell->school!=magic_source::kMiracle);
    if(spell->kind==magic_source::kReturn && !failed) {
        const uint32_t destination=homewardDestination(p);
        if(!maps_ || !destination || persistent_.crow_return_arrival_ || persistent_.homeward_arrival_) {
            if(ui_ready)ui.postMessage("Cannot return now",2.0f,true);
            return false;
        }
        if(!confirmed && spell_use.ready(id,hand)) {
            if(!confirmConsumable(homeward_source::kGoods,"Return to the last bonfire?"))return false;
            homeward_spell_=int8_t(hand);return true;
        }
    }
    if(!failed && ((spell->kind==magic_source::kSelf && !effects.canApply(id)) ||
                   (spell->kind==magic_source::kWeaponBuff && !effects.canCoat(id,p.weapon(),p.activeHand(false))))) {
        if(ui_ready)ui.postMessage(spell->kind==magic_source::kSelf || effects.coating().goods?"An effect is already active":
                                   "This weapon cannot be enchanted",1.5f,true);
        return false;
    }
    if(!spell_use.begin(player,id,hand,failed,castSkill(p.stats()))) {
        if(ui_ready && !spell_use.ready(id,hand)) {
            const uint8_t pack=map_.actors.cast_pack;
            ui.postMessage(pack && !map_.actors.weapon_packs.ready(pack)?"Spell not ready":"Spell animation assets missing",1.5f,true);
        }
        return false;
    }
    logf("spell cast begin id=%lu hand=%u failed=%u uses=%u",(unsigned long)id,unsigned(hand),unsigned(failed),unsigned(p.selectedSpellUses()));
    return true;
}

bool GameRuntime::confirmConsumable(uint32_t goods,const char* text) {
    if(!ui_ready || ui.dialogueActive() || homeward_confirmation_)return false;
    ds::ui::DialogueSnapshot dialog;dialog.active=true;dialog.choice_count=2;dialog.selected_choice=1;
    const auto* info=ui.model().catalog?ui.model().catalog->find(ds::ui::goods(goods)):nullptr;
    std::snprintf(dialog.speaker,sizeof(dialog.speaker),"%s",info && info->name?info->name:"");
    std::snprintf(dialog.text,sizeof(dialog.text),"%s",text);
    std::snprintf(dialog.choices[0],sizeof(dialog.choices[0]),"Yes");
    std::snprintf(dialog.choices[1],sizeof(dialog.choices[1]),"No");
    homeward_confirmation_=true;homeward_spell_=-1;homeward_confirmation_goods_=goods;ui.closeMenu();ui.setDialogue(dialog);return true;
}

bool GameRuntime::beginConsumable(uint32_t goods,bool confirmed) {
    if (estus_use.active() || soul_item_use.active() || bomb_use.active() || spell_use.active() || effect_item_use.active() || bow_use.active()) return false;
    const auto* resin=coating_source::resin(goods);
    const auto* effect=effect_source::goods(goods);
    // Darksign shares Homeward Bone's use clip, commit and destination (darksign_source.h).
    const bool darksign=goods==darksign_source::kGoods;
    const bool homeward=goods==homeward_source::kGoods || darksign;
    const bool powder=goods==durability::kPowder,stone=goods==guide_items::kPrismStone,glass=goods==guide_items::kBinoculars;
    if(goods==status_source::kMossGoods || resin || homeward || effect || powder || stone || glass) {
        if(map_.actors.player_model<0)return false;
        const uint32_t weapon=homeward?homewardDestination(persistent_.progression):resin || powder?persistent_.progression.weapon():0;
        const unsigned slot=resin?persistent_.progression.activeHand(false):0;
        if(homeward && (!weapon || !persistent_.progression.has(goods) || !maps_ ||
            persistent_.crow_return_arrival_ || persistent_.homeward_arrival_ ||
            !persistent_.player_.canTravel() || !player.grounded() || player.guarding() ||
            (player.state()!=CharacterState::Idle && !player.moving() && !player.canTransition(CharacterController::ActionClip::Item)) ||
            !maps_->returnAvailable(persistent_.mapName(world_maps::checkpointMap(weapon)),weapon)))return false;
        if(resin && (!persistent_.player_.effects().canCoat(goods,weapon,slot) ||
                     persistent_.player_.hands().running()))return false;
        if(effect && !persistent_.player_.effects().canApply(goods))return false;
        const uint32_t clip_id=stone?guide_items::kStoneClip:glass?guide_items::kRaiseClip:powder?durability::kPowderClip:homeward?homeward_source::kClip:resin?coating_source::kClip:effect?effect->clip:status_source::kMossClip;
        const float commit_time=stone?guide_items::kStoneRelease:glass?guide_items::kRaiseRelease:powder?durability::kPowderCommit:homeward?homeward_source::kCommit:resin?coating_source::kCommit:effect?effect->commit:status_source::kMossCommit;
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
        if(homeward && !confirmed)return confirmConsumable(goods,darksign?"Return to the last bonfire? All souls and Humanity will be lost.":
                                                          "Use this bone to return?");
        const bool started=effect_item_use.begin(player,persistent_.progression,goods,clip,at,weapon,slot);
        if(started)logf("effect item started goods=%lu quantity=%lu clip=%lu TAE65=%.9f target=%lu slot=%u",
            (unsigned long)goods,(unsigned long)persistent_.progression.quantity(goods),(unsigned long)clip.clip_id,at,
            (unsigned long)weapon,slot);
        return started;
    }
    const auto* resource=player_source::resourceItem(goods);
    if(resource && resource->confirm && !confirmed) {
        if(!persistent_.progression.canConsumeResourceItem(goods) || !player.grounded() || player.guarding() ||
           (player.state()!=CharacterState::Idle && !player.moving() && !player.canTransition(CharacterController::ActionClip::Item)))return false;
        return confirmConsumable(goods,resource->souls?"This soul can also be kept for its power. Use it for its souls?":
                                 "This soul can also strengthen the Estus Flask. Use it for its Humanity?");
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
    const auto* spell=magic_source::spell(goods);
    const bool miracle=spell && spell->kind==magic_source::kReturn;
    if(!darksign && !miracle && goods!=homeward_source::kGoods)return false;
    if(!maps_ || persistent_.crow_return_arrival_ || persistent_.homeward_arrival_ ||
       !destination || destination!=homewardDestination(persistent_.progression) || player.health()<=0 ||
       (!miracle && (player.state()!=CharacterState::Acting || player.actionClipId()!=homeward_source::kClip)))return false;
    // Prepare the bounded inventory value first. A failed request publishes no
    // debit. After publication the loader owns rollback, with no automatic refund.
    auto next=persistent_.progression;
    // Homeward Bone is consumed; the Darksign is kept (isConsume 0) and clears souls and Humanity.
    if(darksign){if(!next.has(goods))return false;next.clearSoulsAndHumanity();}
    if((miracle?next.selectedSpell()!=goods || !next.selectedSpellUses() || !next.consumeSpellUse():!darksign && !next.consume(homeward_source::kGoods)) ||
       !maps_->requestReturn(persistent_.mapName(world_maps::checkpointMap(destination)),destination,
                             player.position(),player.yaw()))return false;
    persistent_.progression=next;
    player.cancelAction(miracle?player.actionClipId():homeward_source::kClip);effect_item_use.cancel();spell_use.cancel();combat_input.clear();
    saveProgression(true); // seal the debit before suppressing provisional map saves
    persistent_.map_transfer_before_=persistent_.progression;
    persistent_.homeward_arrival_=destination;
    releaseLock(LockLoss::Reset);
    logf("Homeward committed goods=%lu destination=%lu remaining=%lu souls=%lu humanity=%lu; transfer queued",
        (unsigned long)goods,(unsigned long)destination,(unsigned long)next.quantity(goods),
        (unsigned long)next.souls(),(unsigned long)next.humanity());
    return true;
}

bool GameRuntime::commitWarp(uint32_t bonfire) {
    const uint32_t destination=BonfireController::spawnFor(bonfire);
    if(!maps_ || persistent_.crow_return_arrival_ || persistent_.homeward_arrival_ || !destination || player.health()<=0 ||
       !maps_->requestReturn(persistent_.mapName(world_maps::checkpointMap(destination)),destination,player.position(),player.yaw())) {
        logf("warp to bonfire %lu refused",(unsigned long)bonfire);return false;
    }
    player.cancelAction(warp_source::kClip); // whoever still plays a clip cannot be placed on the other map
    combat_input.clear();
    saveProgression(true);
    persistent_.map_transfer_before_=persistent_.progression;
    persistent_.homeward_arrival_=destination;persistent_.warp_arrival_=true;
    releaseLock(LockLoss::Reset);
    logf("warp to bonfire %lu, place %lu; respawn point stays %lu",(unsigned long)bonfire,(unsigned long)destination,
         (unsigned long)active_respawn_entity);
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
