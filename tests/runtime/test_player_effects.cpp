#include "gameplay/progression/player_effects.h"
#include "gameplay/progression/status_source_tables.h"
#include "gameplay/character/character_controller.h"
#include "gameplay/character/player_items.h"
#include "gameplay/progression/player_status.h"
#include "gameplay/combat/equipment_combat.h"
#include "gameplay/combat/weapon_coating.h"
#include "gameplay/combat/npc_guard.h"
#include "runtime/player_session.h"
#include "engine/core/crc32.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <limits>
#include <cstring>
#include <vector>
using namespace ds;
using namespace ds::gameplay;
static unsigned checks=0;
#define CHECK(x) do {++checks;if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);std::abort();}}while(0)
static bool equal(const PlayerEffects::Snapshot& a,const PlayerEffects::Snapshot& b) {
    return a.poison_capacity==b.poison_capacity && a.poison_tolerance==b.poison_tolerance &&
        a.poison_recovery_carry==b.poison_recovery_carry && a.poison_remaining==b.poison_remaining &&
        a.poison_tick_wait==b.poison_tick_wait && a.poison_effect==b.poison_effect &&
        a.poison_expiring==b.poison_expiring;
}
struct Floor final:WorldCollision {
    bool valid()const override{return true;}
    bool raycast(const Vec3& origin,const Vec3& direction,float maximum,SurfaceHit* out)const override {
        if(direction.y>=0 || origin.y<0 || origin.y>maximum)return false;
        if(out){out->point={origin.x,0,origin.z};out->normal={0,1,0};out->distance=origin.y;}
        return true;
    }
    int resolveCapsule(Vec3*,float,float)const override{return 0;}
};
static void guardStatus() {
    Floor floor;
    // A normal block and a retained-guard break have the same poison cut;
    // source damage level4 removes guard on a low-SP break.
    for(unsigned scenario=0;scenario<5;++scenario) {
        CharacterController p;p.setStart({},0,&floor);
        auto settings=p.combatSettings();settings.native_stamina=true;
        settings.source_guard_weapon_motion=47;settings.source_guard_requirements_met=scenario!=4;
        settings.block_stamina_per_damage=1;settings.physical_guard_fraction=1;
        p.setCombatSettings(settings);
        PlayerInput guard;guard.guard=true;for(unsigned i=0;i<20;++i)p.update(guard,0,1.f/60,&floor);
        CHECK(p.guardUp());HitInfo hit;hit.from=forwardFromAngles(p.yaw(),0);hit.damage=0;
        hit.stamina_damage=scenario==0?1:200;hit.source_damage_level=scenario==2?4:1;
        if(scenario==3)hit.from=hit.from*-1.f;
        const bool guarded=p.guardedStatusContact(hit);
        CHECK(guarded==(scenario<2));const float hp=p.health();
        const auto physical=p.hit(hit);CHECK(p.health()==hp);
        if(scenario==0)CHECK(physical==HitResult::Blocked);
        if(scenario==1 || scenario==2 || scenario==4)CHECK(physical==HitResult::GuardBroken);
        if(scenario==3)CHECK(physical==HitResult::Ignored);
        PlayerEffects effect;CHECK(effect.setPoisonResistance(66));
        CHECK(effect.poisonContact(120100,true,1,guarded?85:0)==PlayerEffects::Contact::Accumulated);
        CHECK(effect.poisonBuildup()==(guarded?6u:45u));
    }
}
static void itemReceipts() {
    Floor floor;constexpr float dt=1.f/60;
    for(unsigned condition=0;condition<3;++condition) {
        ProgressionState inventory;inventory.newGame(1);CHECK(inventory.initializeKnightEquipment());
        CHECK(inventory.add(201,3));
        CHECK(inventory.add(271,1));CHECK(inventory.assignQuickSlot(1,271));CHECK(inventory.selectQuickSlot(1));
        PlayerEffects effects;CHECK(effects.setPoisonResistance(66));
        if(condition)effects.poisonContact(120100,true,1,0);
        if(condition==2)effects.poisonContact(120100,true,1,0);
        CharacterController p;p.setStart({},0,&floor);EffectItemUse action;
        CharacterController::ActionClip clip;clip.clip_id=7500;clip.duration=2.1f;
        auto missing=clip;missing.clip_id=0;
        CHECK(!action.begin(p,inventory,271,missing,status_source::kMossCommit));
        CHECK(action.begin(p,inventory,271,clip,status_source::kMossCommit));
        CHECK(!action.begin(p,inventory,271,clip,status_source::kMossCommit));
        CHECK(inventory.selectQuickSlot(0)); // latched item survives quick-slot movement
        const auto revision=inventory.revision();unsigned commits=0;
        for(unsigned i=0;i<180;++i) {
            p.update({},0,dt,&floor);action.update(dt,p);const auto receipt=action.takeCommit();
            if(receipt.goods) {
                CHECK(i==62); // float32 step reaches source1.0333333 on update63
                CHECK(receipt.goods==271 && receipt.target==0);
                CHECK(consumePurpleMoss(inventory,effects,receipt.goods));++commits;
                CHECK(!action.takeCommit().goods);
            }
        }
        CHECK(commits==1 && !action.active() && !inventory.quantity(271));
        CHECK(inventory.revision()==revision+1);CHECK(!effects.poisoned() && !effects.poisonBuildup());
        CHECK(!consumePurpleMoss(inventory,effects,271));
        CHECK(!action.begin(p,inventory,271,clip,status_source::kMossCommit));
    }
    for(unsigned interruption=0;interruption<3;++interruption) {
        ProgressionState inv;inv.newGame(2);CHECK(inv.add(271,1));CharacterController p;p.setStart({},0,&floor);
        EffectItemUse action;CharacterController::ActionClip clip;clip.clip_id=7500;clip.duration=2.1f;
        CHECK(action.begin(p,inv,271,clip,status_source::kMossCommit));
        for(unsigned i=0;i<30;++i){p.update({},0,dt,&floor);action.update(dt,p);CHECK(!action.takeCommit().goods);}
        if(interruption==0)CHECK(p.damage(1));
        else if(interruption==1)CHECK(p.kill());
        else action.cancel();
        action.update(dt,p);CHECK(!action.active() && !action.takeCommit().goods && inv.quantity(271)==1);
    }
}
static void saveAndTravel() {
    ProgressionState p;p.newGame(42);CHECK(p.initializeKnightEquipment());CHECK(p.add(271,3));
    CHECK(p.assignQuickSlot(1,271));CHECK(p.selectQuickSlot(1));
    const unsigned resistance=equippedPoisonResistance(p);CHECK(resistance==66);
    CHECK(equippedPoisonGuard(p.shield())==85);
    PlayerEffects effects;CHECK(effects.setPoisonResistance(resistance));
    effects.poisonContact(120100,true,1,0);effects.poisonContact(120100,true,1,0);
    for(unsigned i=0;i<17;++i)effects.advance(1.f/60);
    AsylumSaveData save;save.progression=p.snapshot();save.player_health=73.25f;save.player_effects=effects.snapshot();
    uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];const auto size=AsylumSaveCodec::encode(save,bytes,sizeof(bytes));
    CHECK(size && bytes[4]==13);AsylumSaveData decoded;CHECK(AsylumSaveCodec::decode(bytes,size,&decoded));
    CHECK(decoded.player_health==save.player_health && equal(decoded.player_effects,save.player_effects));
    ds::runtime::PlayerSession session;CHECK(session.stageResume(decoded.player_health,decoded.player_effects));
    Floor floor;CHECK(session.place({},0,floor));session.controller().setResourceMaximums(equippedMaxHealth(p),equippedMaxStamina(p));
    CHECK(session.effects().setPoisonResistance(resistance));CHECK(session.applyResumeHealth());
    CHECK(session.controller().health()==73.25f && equal(session.effects().snapshot(),effects.snapshot()));
    CHECK(session.canTravel());CHECK(session.place({3,0,2},1,floor));
    CHECK(session.controller().health()==73.25f && equal(session.effects().snapshot(),effects.snapshot()));
    CHECK(session.applyResumeHealth()); // no repeated restoration of earlier health
    session.controller().drainHealth(1);CHECK(session.applyResumeHealth());CHECK(session.controller().health()==72.25f);
    for(unsigned i=0;i<200;++i)CHECK(session.effects().advance(1.f/60).source_hp_loss==effects.advance(1.f/60).source_hp_loss);
    auto corrupt=std::vector<uint8_t>(bytes,bytes+size);
    // Correct CRC cannot make a NaN HP or invalid expiry byte acceptable.
    for(unsigned bad=0;bad<4;++bad) {
        std::memcpy(corrupt.data(),bytes,size);
        if(bad==0){corrupt[size-1]=0x7f;corrupt[size-2]=0xc0;}
        if(bad==1)corrupt[size-5]=2;
        if(bad==2){corrupt[size-5]=1;} // active positive duration cannot already be expiring
        if(bad==3){for(unsigned i=0;i<4;++i)corrupt[size-4+i]=0;} // dead receipt cannot retain poison
        const auto crc=ds::crc32(corrupt.data()+12,size-12);
        for(unsigned i=0;i<4;++i)corrupt[8+i]=uint8_t(crc>>(8*i));
        CHECK(!AsylumSaveCodec::decode(corrupt.data(),size,&decoded));
        CHECK(decoded.player_health==save.player_health && equal(decoded.player_effects,save.player_effects));
    }
    CHECK(!AsylumSaveCodec::decode(bytes,size-1,&decoded));
    // Legacy envelope12/snapshot14 has exactly the same progression payload.
    corrupt.assign(bytes,bytes+size-25);corrupt[4]=12;const unsigned payload=unsigned(corrupt.size()-12);
    corrupt[6]=uint8_t(payload);corrupt[7]=uint8_t(payload>>8);
    const auto crc=ds::crc32(corrupt.data()+12,payload);for(unsigned i=0;i<4;++i)corrupt[8+i]=uint8_t(crc>>(8*i));
    CHECK(AsylumSaveCodec::decode(corrupt.data(),corrupt.size(),&decoded));CHECK(decoded.player_health==-1 && !decoded.player_effects.poison_effect);
    ProgressionState legacy;CHECK(legacy.restore(decoded.progression));CHECK(legacy.quantity(271)==3 && legacy.quickItem(1)==271 && legacy.activeQuickSlot()==1);
}
static void coatings() {
    constexpr float dt=1.f/60;Floor floor;
    for(uint32_t goods:{310u,311u}) {
        ProgressionState inv;inv.newGame(7);CHECK(inv.initializeKnightEquipment());CHECK(inv.add(goods,2));CHECK(inv.add(201,3));
        const uint32_t weapon=inv.weapon();CHECK(weapon==202000);
        PlayerEffects effects;CHECK(!effects.canCoat(goods,0,0));CHECK(!effects.canCoat(goods,1452000,0));
        CHECK(!effects.canCoat(goods,weapon,2));CHECK(!effects.canCoat(313,weapon,0));
        CharacterController p;p.setStart({},0,&floor);EffectItemUse use;
        CharacterController::ActionClip clip;clip.clip_id=7530;clip.duration=2.3f;
        CHECK(use.begin(p,inv,goods,clip,coating_source::kCommit,weapon,0));
        CHECK(inv.assignQuickSlot(1,goods));CHECK(inv.selectQuickSlot(1));CHECK(inv.selectQuickSlot(0));
        const auto revision=inv.revision();unsigned receipts=0;
        for(unsigned i=0;i<180;++i) {
            p.update({},0,dt,&floor);use.update(dt,p);const auto commit=use.takeCommit();
            if(!commit.goods)continue;
            CHECK(i==41);CHECK(commit.goods==goods && commit.target==weapon && commit.target_slot==0);
            CHECK(consumeWeaponResin(inv,effects,commit.goods,commit.target,commit.target_slot));++receipts;
            CHECK(!use.takeCommit().goods);
        }
        CHECK(receipts==1 && inv.quantity(goods)==1 && inv.revision()==revision+1);
        CHECK(effects.coatingFor(weapon,0) && !effects.coatingFor(weapon,1));
        CHECK(!effects.canCoat(310,weapon,0) && !effects.canCoat(311,weapon,0));
        CHECK(!consumeWeaponResin(inv,effects,goods,weapon,0) && inv.quantity(goods)==1);
        CHECK(!effects.synchronizeCoating(weapon,0)); // mode changes keep this same identity
        const float duration=effects.coating().remaining;
        for(float invalid:{0.f,-dt,1.f,std::numeric_limits<float>::quiet_NaN()}) {
            CHECK(!effects.advance(invalid).coating_expired);CHECK(effects.coating().remaining==duration);
        }
        for(unsigned i=0;i<3599;++i)CHECK(!effects.advance(dt).coating_expired);
        CHECK(effects.coatingFor(weapon,0));unsigned expires=0;
        for(unsigned i=0;i<6;++i)expires+=effects.advance(dt).coating_expired;
        CHECK(expires==1 && !effects.coatingFor(weapon,0));
        CHECK(consumeWeaponResin(inv,effects,goods,weapon,0));CHECK(inv.quantity(goods)==0);
        CHECK(effects.synchronizeCoating(weapon,1) && !effects.coating().goods);
        CHECK(!consumeWeaponResin(inv,effects,goods,weapon,0) && !effects.coating().goods);
        CHECK(effects.coat(goods,weapon,0));CHECK(effects.synchronizeCoating(201000,0));
        CHECK(effects.coat(goods,weapon,0));CHECK(effects.synchronizeCoating(0,0));
        CHECK(effects.coat(goods,weapon,0));const auto saved=effects.snapshot();
        CHECK(effects.restore(saved) && !effects.coating().goods); // source saveCategory=-1
        CHECK(effects.coat(goods,weapon,0));effects.reset();CHECK(!effects.coating().goods);
    }
    // A receipt cannot move to another equipped weapon or slot, and a different
    // action serial with the same animation cannot commit the interrupted use.
    for(unsigned scenario=0;scenario<5;++scenario) {
        ProgressionState inv;inv.newGame(8);CHECK(inv.initializeKnightEquipment());CHECK(inv.add(310,1));
        CHECK(inv.add(inventoryKey(ItemKind::Weapon,201000),1));CharacterController p;p.setStart({},0,&floor);
        PlayerEffects effects;EffectItemUse use;CharacterController::ActionClip clip;
        clip.clip_id=7530;clip.duration=2.3f;CHECK(use.begin(p,inv,310,clip,coating_source::kCommit,202000,0));
        for(unsigned i=0;i<20;++i){p.update({},0,dt,&floor);use.update(dt,p);CHECK(!use.takeCommit().goods);}
        if(scenario==0)CHECK(inv.equip(EquipmentSlot::RightHand1,201000));
        if(scenario==1){CHECK(inv.equip(EquipmentSlot::RightHand2,201000));CHECK(inv.activateHand(false,1));}
        if(scenario==2)CHECK(p.damage(1));
        if(scenario==3)CHECK(p.kill());
        if(scenario==4){p.setStart({},0,&floor);CHECK(p.startAction(clip,{},0,CharacterController::ActionClip::Item));}
        for(unsigned i=0;i<160;++i){p.update({},0,dt,&floor);use.update(dt,p);const auto c=use.takeCommit();
            if(c.goods)CHECK(!consumeWeaponResin(inv,effects,c.goods,c.target,c.target_slot));}
        CHECK(inv.quantity(310)==1 && !effects.coating().goods && !use.active());
    }
    // Split defenses and cuts: a shield's physical cut must not absorb the
    // elemental contribution. The same admitted hit charges stamina once.
    for(uint32_t goods:{310u,311u})for(uint32_t target:{1810101u,6024u,6001u}) {
        const auto* npc=sourceNpcVariant(target);CHECK(npc);
        const auto* item=coating_source::item(goods);const auto extra=sourceCoatingDamage(item,target);
        CHECK(extra.total()>0);CHECK(goods==310 ? extra.lightning==0 : extra.fire==0);
        CHECK(sourceCoatingDamage(item,99999999).total()==0);
        CHECK(sourceCoatingDamage(nullptr,target).total()==0);
        if(target==1810101)continue;
        const auto* profile=humanoidProfile(target);CHECK(profile);
        for(unsigned mode=0;mode<2;++mode)for(unsigned level:{1u,4u}) {
            NpcGuard guard;guard.resetHumanoid(npc);
            guard.setHumanoidMode(mode?HumanoidWeaponMode::RightTwoHand:HumanoidWeaponMode::OneHand);
            guard.update(true,false,dt);guard.setNativeActive(true);CHECK(guard.active());
            const float physical=sourcePlayerDamage(100,4,target,0);
            const auto* cut=mode?profile->sword_guard:profile->shield_guard;
            const float chip=physical*(1-cut[0]/100)+extra.guarded(cut[2],cut[3]);
            float hp=physical+extra.total();const float before=guard.stamina();bool broken=false;
            CHECK(!guard.hit(-1,false,20,&hp,&broken,level,-1,chip));CHECK(guard.impactSerial()==0 && guard.stamina()==before);
            CHECK(guard.hit(1,false,20,&hp,&broken,level,-1,chip));CHECK(!broken && hp==chip && guard.impactSerial()==1);
            const float stability=mode?profile->sword_stability:profile->shield_stability;
            CHECK(guard.stamina()==before-std::trunc(20*(1-stability/100)));
        }
    }
}
int main() {
    using Contact=PlayerEffects::Contact;
    constexpr float dt=1.f/60;
    const float nan=std::numeric_limits<float>::quiet_NaN();
    PlayerEffects effect;
    CHECK(!effect.setPoisonResistance(0));CHECK(!effect.setPoisonResistance(65536));
    CHECK(effect.poisonContact(120100,true,1,0)==Contact::Rejected);
    CHECK(effect.setPoisonResistance(90));
    const auto clean=effect.snapshot();
    for(auto attack:{0u,120104u,279000u})CHECK(effect.poisonContact(attack,true,1,0)==Contact::Rejected);
    CHECK(effect.poisonContact(120100,false,1,0)==Contact::Rejected);
    CHECK(effect.poisonContact(120100,true,nan,0)==Contact::Rejected);
    CHECK(effect.poisonContact(120100,true,1,nan)==Contact::Rejected);
    CHECK(equal(clean,effect.snapshot()));
    // Independent status admission, shield cut and exact threshold boundaries.
    CHECK(effect.poisonContact(120100,true,1,85)==Contact::Accumulated);
    CHECK(effect.poisonBuildup()==6); // trunc(45*(1-.85)), not physical chip
    effect.reset();CHECK(effect.poisonContact(120101,true,.19f,40)==Contact::Accumulated);
    CHECK(effect.poisonBuildup()==4); // trunc(trunc(8.55)*.6), not trunc(5.13)
    effect.reset();CHECK(effect.poisonContact(120102,true,1,0)==Contact::Accumulated);
    CHECK(effect.poisonBuildup()==45 && !effect.poisoned());
    CHECK(effect.poisonContact(120103,true,1,0)==Contact::Activated);
    CHECK(effect.poisoned() && effect.poisonBuildup()==0);
    const auto activated=effect.snapshot();
    CHECK(effect.poisonContact(120100,true,1,0)==Contact::Rejected);
    CHECK(equal(activated,effect.snapshot()));
    // Native interval countdown emits initially, then at frame56, with no
    // refresh from repeat contacts. Snapshot restore preserves the exact phase.
    CHECK(effect.advance(dt).source_hp_loss==9);
    for(unsigned i=1;i<56;++i)CHECK(effect.advance(dt).source_hp_loss==0);
    CHECK(effect.advance(dt).source_hp_loss==9);
    PlayerEffects continued;CHECK(continued.restore(effect.snapshot()));
    unsigned ticks=0,expiry_mark=0,expired_at=0;
    for(unsigned i=0;i<12000;++i) {
        const auto a=effect.advance(dt),b=continued.advance(dt);
        CHECK(a.source_hp_loss==b.source_hp_loss && a.expired==b.expired);
        CHECK(equal(effect.snapshot(),continued.snapshot()));
        ticks+=unsigned(a.source_hp_loss>0);
        if(effect.snapshot().poison_expiring)expiry_mark=i+58;
        if(a.expired)expired_at=i+58;
    }
    CHECK(ticks==191 && expiry_mark==10801 && expired_at==10802);CHECK(!effect.poisoned());
    CHECK(effect.advance(dt).source_hp_loss==0);
    // Absolute tolerance is retained on increased resistance, not multiplied or
    // accumulated on every refresh. Lowering the threshold alone never poisons.
    effect.reset();CHECK(effect.poisonContact(120100,true,1,0)==Contact::Accumulated);
    CHECK(effect.setPoisonResistance(120));CHECK(effect.poisonBuildup()==75);
    for(unsigned i=0;i<50;++i)CHECK(effect.setPoisonResistance(120));
    CHECK(effect.poisonBuildup()==75);
    CHECK(effect.setPoisonResistance(30));CHECK(effect.poisonBuildup()==0 && !effect.poisoned());
    CHECK(effect.setPoisonResistance(90));effect.reset();
    CHECK(effect.poisonContact(120100,true,1,0)==Contact::Accumulated);
    for(unsigned i=0;i<120;++i)effect.advance(dt);
    // Float32 5*(1/60) plus the retained carry is still just below ten
    // after 120 steps. Do not round the native truncation up at this boundary.
    CHECK(effect.poisonBuildup()==36);
    CHECK(effect.snapshot().poison_recovery_carry>.999f);
    effect.advance(dt);CHECK(effect.poisonBuildup()==35);
    const float carry=effect.snapshot().poison_recovery_carry;
    effect.curePoison();CHECK(effect.poisonBuildup()==0 && !effect.poisoned());
    CHECK(effect.snapshot().poison_recovery_carry==carry);
    effect.poisonContact(120100,true,1,0);effect.poisonContact(120100,true,1,0);
    CHECK(effect.poisoned());effect.advance(dt);effect.curePoison();
    CHECK(!effect.poisoned() && effect.advance(dt).source_hp_loss==0);
    // Atomic malformed-state refusal, including NaN and unrelated status types.
    auto before=effect.snapshot();
    for(unsigned i=0;i<7;++i) {
        auto bad=before;
        if(i==0)bad.poison_tolerance=bad.poison_capacity+1;
        if(i==1)bad.poison_recovery_carry=nan;
        if(i==2)bad.poison_remaining=nan;
        if(i==3)bad.poison_tick_wait=nan;
        if(i==4)bad.poison_effect=5252;
        if(i==5)bad.poison_remaining=181;
        if(i==6)bad.poison_tick_wait=1;
        CHECK(!effect.restore(bad));CHECK(equal(before,effect.snapshot()));
    }
    for(float invalid:{nan,-1.f,0.f,1.f}) {
        CHECK(effect.advance(invalid).source_hp_loss==0);CHECK(equal(before,effect.snapshot()));
    }
    // Periodic damage shares health/death but preserves a live action and SP.
    Floor floor;CharacterController player;player.setStart({},0,&floor);
    CharacterController::ActionClip action;action.clip_id=7500;action.duration=2.1f;
    CHECK(player.startAction(action,{},0));player.update({},0,dt,&floor);
    const auto state=player.state();const float clock=player.stateTime(),sp=player.stamina();
    CHECK(player.drainHealth(9.f*100.f/659.f)>0);
    CHECK(player.state()==state && player.stateTime()==clock && player.stamina()==sp);
    CHECK(player.drainHealth(nan)==0 && player.drainHealth(-1)==0);
    CHECK(player.drainHealth(1000)>0 && player.health()==0 && player.state()==CharacterState::Dead);
    CHECK(player.drainHealth(1)==0 && !player.kill());
    guardStatus();itemReceipts();saveAndTravel();coatings();
    std::printf("player effect boundaries, source clock, item receipts, guard, codec and persistent session: %u checks, 0 failures; value=%zu bytes\n",checks,sizeof(PlayerEffects));
}
