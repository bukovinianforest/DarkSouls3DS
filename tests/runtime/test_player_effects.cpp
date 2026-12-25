#include "gameplay/progression/player_effects.h"
#include "gameplay/progression/enemy_ailments.h"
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
    for(unsigned k=0;k<ailment_source::kKinds;++k) {
        const auto &x=a.ailments[k],&y=b.ailments[k];
        if(x.capacity!=y.capacity || x.tolerance!=y.tolerance || x.carry!=y.carry || x.remaining!=y.remaining ||
           x.tick_wait!=y.tick_wait || x.effect!=y.effect || x.expiring!=y.expiring)return false;
    }
    return true;
}
using ailment_source::kPoison;using ailment_source::kToxic;using ailment_source::kBleed;using ailment_source::kCurse;
// A contact of the attack row as the runtime makes it.
static PlayerEffects::Contact strike(PlayerEffects& e,uint32_t attack,bool admitted,float scale,float guard) {
    return e.contact(ailment_source::ofAttack(attack),admitted,scale,guard);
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
        PlayerEffects effect;CHECK(effect.setResistance(kPoison,66));
        CHECK(strike(effect,120100,true,1,guarded?85:0)==PlayerEffects::Contact::Accumulated);
        CHECK(effect.buildup(kPoison)==(guarded?6u:45u));
    }
}
static void itemReceipts() {
    Floor floor;constexpr float dt=1.f/60;
    for(unsigned condition=0;condition<3;++condition) {
        ProgressionState inventory;inventory.newGame(1);CHECK(inventory.initializeKnightEquipment());
        CHECK(inventory.add(201,3));
        CHECK(inventory.add(271,1));CHECK(inventory.assignQuickSlot(1,271));CHECK(inventory.selectQuickSlot(1));
        PlayerEffects effects;CHECK(effects.setResistance(kPoison,66));
        if(condition)strike(effects,120100,true,1,0);
        if(condition==2)strike(effects,120100,true,1,0);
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
        CHECK(inventory.revision()==revision+1);CHECK(!effects.active(kPoison) && !effects.buildup(kPoison));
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
    const unsigned resistance=equippedResistance(p,ailment_source::kPoison);CHECK(resistance==66);
    CHECK(equippedStatusGuard(p.shield(),ailment_source::kPoison)==85);
    PlayerEffects effects;CHECK(effects.setResistance(kPoison,resistance));
    strike(effects,120100,true,1,0);strike(effects,120100,true,1,0);
    for(unsigned i=0;i<17;++i)effects.advance(1.f/60);
    AsylumSaveData save;save.progression=p.snapshot();save.player_health=73.25f;save.player_effects=effects.snapshot();
    uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];const auto size=AsylumSaveCodec::encode(save,bytes,sizeof(bytes));
    CHECK(size && bytes[4]==AsylumSaveCodec::kVersion);AsylumSaveData decoded;CHECK(AsylumSaveCodec::decode(bytes,size,&decoded));
    CHECK(decoded.player_health==save.player_health && equal(decoded.player_effects,save.player_effects));
    ds::runtime::PlayerSession session;CHECK(session.stageResume(decoded.player_health,decoded.player_effects));
    Floor floor;CHECK(session.place({},0,floor));session.controller().setResourceMaximums(equippedMaxHealth(p),equippedMaxStamina(p));
    CHECK(session.effects().setResistance(kPoison,resistance));CHECK(session.applyResumeHealth());
    CHECK(session.controller().health()==73.25f && equal(session.effects().snapshot(),effects.snapshot()));
    CHECK(session.canTravel());CHECK(session.place({3,0,2},1,floor));
    CHECK(session.controller().health()==73.25f && equal(session.effects().snapshot(),effects.snapshot()));
    CHECK(session.applyResumeHealth()); // no repeated restoration of earlier health
    session.controller().drainHealth(1);CHECK(session.applyResumeHealth());CHECK(session.controller().health()==72.25f);
    for(unsigned i=0;i<200;++i)CHECK(session.effects().advance(1.f/60).source_hp_loss==effects.advance(1.f/60).source_hp_loss);
    auto corrupt=std::vector<uint8_t>(bytes,bytes+size);
    // Where the HP lies in the envelope: the first byte that another HP changes. The poison's expiry byte is before it.
    auto other=save;uint32_t health_at=12;
    {
        uint8_t second[AsylumSaveCodec::kMaxEncodedBytes];other.player_health=73.5f;
        CHECK(AsylumSaveCodec::encode(other,second,sizeof(second))==size);
        while(second[health_at]==bytes[health_at])++health_at;
        while(true){float at;std::memcpy(&at,bytes+health_at,4);if(at==73.25f)break;--health_at;}
    }
    // Correct CRC cannot make a NaN HP or invalid expiry byte acceptable.
    for(unsigned bad=0;bad<4;++bad) {
        std::memcpy(corrupt.data(),bytes,size);
        if(bad==0){corrupt[health_at+3]=0x7f;corrupt[health_at+2]=0xc0;}
        if(bad==1)corrupt[health_at-1]=2;
        if(bad==2){corrupt[health_at-1]=1;} // active positive duration cannot already be expiring
        if(bad==3){for(unsigned i=0;i<4;++i)corrupt[health_at+i]=0;} // dead receipt cannot retain poison
        const auto crc=ds::crc32(corrupt.data()+12,size-12);
        for(unsigned i=0;i<4;++i)corrupt[8+i]=uint8_t(crc>>(8*i));
        CHECK(!AsylumSaveCodec::decode(corrupt.data(),size,&decoded));
        CHECK(decoded.player_health==save.player_health && equal(decoded.player_effects,save.player_effects));
    }
    CHECK(!AsylumSaveCodec::decode(bytes,size-1,&decoded));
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
        const auto* item=coating_source::item(goods);const float bare[3]={0,0,0};const auto extra=sourceElementalDamage(bare,item,target);
        CHECK(extra.total()>0);CHECK(extra.channel[0]==0 && (goods==310 ? extra.channel[2]==0 : extra.channel[1]==0));
        CHECK(sourceElementalDamage(bare,item,99999999).total()==0);
        CHECK(sourceElementalDamage(bare,nullptr,target).total()==0);
        if(target==1810101)continue;
        const auto* profile=humanoidProfile(target);CHECK(profile);
        for(unsigned mode=0;mode<2;++mode)for(unsigned level:{1u,4u}) {
            NpcGuard guard;guard.resetHumanoid(npc);
            guard.setHumanoidMode(mode?HumanoidWeaponMode::RightTwoHand:HumanoidWeaponMode::OneHand);
            guard.update(true,false,dt);guard.setNativeActive(true);CHECK(guard.active());
            const float physical=sourcePlayerDamage(100,4,target,0);
            const auto* cut=mode?profile->sword_guard:profile->shield_guard;
            const float chip=physical*(1-cut[0]/100)+extra.guarded(cut+1);
            float hp=physical+extra.total();const float before=guard.stamina();bool broken=false;
            CHECK(!guard.hit(-1,false,20,&hp,&broken,level,-1,chip));CHECK(guard.impactSerial()==0 && guard.stamina()==before);
            CHECK(guard.hit(1,false,20,&hp,&broken,level,-1,chip));CHECK(!broken && hp==chip && guard.impactSerial()==1);
            const float stability=mode?profile->sword_stability:profile->shield_stability;
            CHECK(guard.stamina()==before-std::trunc(20*(1-stability/100)));
        }
    }
}
// Toxic, bleed and curse beside poison: each has its own tolerance and clock.
static void otherAilments() {
    constexpr float dt=1.f/60;using Contact=PlayerEffects::Contact;
    const auto* toxic=ailment_source::effect(5260);const auto* bleed=ailment_source::effect(5270);const auto* curse=ailment_source::ofBullet(32700);
    CHECK(toxic && toxic->kind==kToxic && bleed && bleed->kind==kBleed && curse && curse->id==5220 && curse->kind==kCurse && curse->power==20);
    CHECK(ailment_source::ofBullet(32703)->id==5222 && !ailment_source::ofBullet(32702) && !ailment_source::ofAttack(32700));
    CHECK(ailment_source::ofAttack(120000)->id==5250 && ailment_source::ofAttack(120300)->kind==kToxic);
    PlayerEffects e;CHECK(e.contact(toxic,true,1,0)==Contact::Rejected); // no resistance set yet
    for(unsigned k=0;k<ailment_source::kKinds;++k)CHECK(e.setResistance(ailment_source::Kind(k),50));
    CHECK(!e.setResistance(ailment_source::kKinds,50));
    // Poison and toxic run together; each contact fills only its own kind.
    CHECK(e.contact(toxic,true,1,0)==Contact::Accumulated && e.buildup(kToxic)==30 && !e.buildup(kPoison));
    CHECK(e.contact(toxic,true,1,0)==Contact::Activated && e.active(kToxic) && !e.active(kPoison));
    strike(e,120100,true,1,0);strike(e,120100,true,1,0);CHECK(e.active(kPoison) && e.active(kToxic));
    auto step=e.advance(dt);CHECK(step.source_hp_loss==9+5 && step.loss_rate==0);
    // A moss for poison leaves toxic running; a blooming one (goods272) ends both.
    e.cure(effect_source::kCurePoison);CHECK(!e.active(kPoison) && e.active(kToxic));
    CHECK(e.apply(272) && !e.active(kToxic));
    // Bleed: one loss of a share of the maximum HP, blocked for its two seconds, then over.
    CHECK(e.contact(bleed,true,1,0)==Contact::Accumulated && e.contact(bleed,true,1,0)==Contact::Activated);
    unsigned losses=0,ended=0;
    for(unsigned i=0;i<180;++i) {
        step=e.advance(dt);losses+=step.loss_rate>0;
        if(step.loss_rate>0)CHECK(step.loss_rate==bleed->hp_rate && !i);
        if(i<119)CHECK(e.contact(bleed,true,1,0)==Contact::Rejected);
        if(step.expired){CHECK(step.expired==1u<<kBleed);++ended;}
    }
    CHECK(losses==1 && ended==1 && !e.active(kBleed));
    // A guard's cut is per kind; a curse breaks out once and asks for the player's death.
    CHECK(e.contact(curse,true,1,38)==Contact::Accumulated && e.buildup(kCurse)==12);
    CHECK(e.contact(curse,true,1,0)==Contact::Accumulated && !e.petrified());
    CHECK(e.contact(curse,true,1,0)==Contact::Activated && e.petrified() && !e.active(kCurse));
    CHECK(e.contact(curse,true,1,0)==Contact::Rejected);
    e.reset();CHECK(!e.petrified() && PlayerEffects::clean(e.snapshot()));
    // Resistances of the worn set: every kind has its attribute, curse follows humanity.
    ProgressionState p;p.newGame(5);CHECK(p.initializeKnightEquipment());
    const unsigned bare=equippedResistance(p,kCurse);CHECK(bare==30+0);
    {auto s=p.snapshot();s.humanity=10;CHECK(p.restore(s));}CHECK(equippedResistance(p,kCurse)>bare+80);
    CHECK(equippedResistance(p,kToxic)==equippedResistance(p,kPoison)); // knight armor: the same numbers for both
    CHECK(equippedStatusGuard(p.shield(),kCurse)>=0);
    // The curse halves the maximum HP; goods274 lifts it.
    const float whole=equippedMaxHealth(p);const unsigned source=equippedSourceMaxHealth(p);
    CHECK(p.setFlag(bonfire_source::kCurseFlag));CHECK(equippedMaxHealth(p)==whole*.5f && equippedSourceMaxHealth(p)==source/2);
    Floor floor;CharacterController c;c.setStart({},0,&floor);
    CHECK(p.add(274,1));applyResistances(p,e);CHECK(e.contact(curse,true,1,0)==Contact::Accumulated);
    CHECK(consumeEffectGoods(p,e,c,274) && !p.quantity(274) && !e.buildup(kCurse));
    CHECK(!p.flag(bonfire_source::kCurseFlag) && equippedMaxHealth(p)==whole);
    // Saved with the poison: all four, in one envelope.
    for(unsigned k=0;k<ailment_source::kKinds;++k)CHECK(e.setResistance(ailment_source::Kind(k),50));
    e.reset();for(unsigned i=0;i<2;++i)CHECK(e.contact(toxic,true,1,0)!=Contact::Rejected);
    CHECK(e.contact(curse,true,1,0)==Contact::Accumulated);for(unsigned i=0;i<40;++i)e.advance(dt);
    AsylumSaveData save;save.progression=p.snapshot();save.player_health=50;save.player_effects=e.snapshot();
    uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];const auto size=AsylumSaveCodec::encode(save,bytes,sizeof(bytes));CHECK(size);
    AsylumSaveData back;CHECK(AsylumSaveCodec::decode(bytes,size,&back) && equal(back.player_effects,save.player_effects));
    auto bad=e.snapshot();bad.ailments[kToxic].effect=5270;CHECK(!e.restore(bad)); // an effect of another kind
    bad=e.snapshot();bad.ailments[kCurse].effect=5220;CHECK(!e.restore(bad));     // a curse never runs
}
// What the player's weapons and arrows build up on enemies: the rows of the game, its tolerances, and the same rules.
static void enemyStatus() {
    using Contact=PlayerEffects::Contact;
    const auto effect=[](uint32_t weapon){const auto* b=ailment_source::blow(weapon);CHECK(b && b->effect!=ailment_source::kNone);
        return &ailment_source::kEffects[b->effect];};
    constexpr float dt=1.f/60;
    constexpr uint32_t kHollow=250000,kBalder=254000,kCapra=224000;
    CHECK(!ailment_source::blow(201000)); // a plain sword leaves nothing behind
    // Bleed 30 a blow on a hollow that bears 66: the third one breaks out and takes 30 percent once.
    const auto* bleed=effect(403000);
    CHECK(bleed->kind==kBleed && bleed->power==30 && bleed->hp_rate==30);
    EnemyAilments hollow;
    CHECK(!hollow.busy() && hollow.advance(dt,100)==0);
    CHECK(hollow.contact(kHollow,bleed,0)==Contact::Accumulated && hollow.contact(kHollow,bleed,0)==Contact::Accumulated);
    CHECK(hollow.busy() && hollow.ailment(kBleed).tolerance==6);
    CHECK(hollow.contact(kHollow,bleed,0)==Contact::Activated && hollow.contact(kHollow,bleed,0)==Contact::Rejected);
    float taken=0;for(int i=0;i<60*4;++i)taken+=hollow.advance(dt,200);
    CHECK(taken==60 && !hollow.ailment(kBleed).effect && !hollow.busy());
    // A boss (SpEffect 5151) loses 30 percent of that.
    EnemyAilments boss;
    for(int i=0;i<30 && !boss.ailment(kBleed).effect;++i)boss.contact(kCapra,bleed,0);
    CHECK(boss.ailment(kBleed).effect==bleed->id);
    taken=0;for(int i=0;i<60*4;++i)taken+=boss.advance(dt,1000);
    CHECK(std::fabs(taken-90)<.01f);
    // Two poison arrows (60 each) on a hollow; 3 HP about each second for 180 seconds. Left alone, 5 points a second go.
    const auto* poison=effect(2004000);
    CHECK(poison->kind==kPoison && poison->power==60 && poison->hp==3 && poison->duration==180);
    hollow.reset();CHECK(hollow.contact(kHollow,poison,0)==Contact::Accumulated);
    for(int i=0;i<61;++i)CHECK(hollow.advance(dt,100)==0);
    CHECK(hollow.ailment(kPoison).tolerance==11);
    CHECK(hollow.contact(kHollow,poison,0)==Contact::Activated);
    taken=0;for(int i=0;i<60*181;++i)taken+=hollow.advance(dt,100);
    CHECK(taken>=3*165 && taken<=3*181 && !hollow.busy());
    // A guard keeps its share off, all of it at 100 percent; rows without tolerances take nothing.
    EnemyAilments guard;
    CHECK(EnemyAilments::guard(kBalder,kPoison)==65);
    CHECK(guard.contact(kBalder,poison,65)==Contact::Accumulated && guard.ailment(kPoison).tolerance==72-21);
    CHECK(guard.contact(kBalder,poison,100)==Contact::Rejected && guard.contact(7,poison,0)==Contact::Rejected);
    CHECK(guard.contact(kBalder,nullptr,0)==Contact::Rejected);
    // Weapons that act on their wielder.
    CHECK(ailment_source::blow(1151000)->own!=ailment_source::kNone && ailment_source::kEffects[ailment_source::blow(1151000)->own].kind==kBleed);
    CHECK(ailment_source::blow(503000)->own_hp==-20 && ailment_source::blow(856000)->own_hp==10);
    unsigned previous=0;
    for(const auto& b:ailment_source::kBlows) {CHECK(b.id>previous);previous=b.id;
        CHECK(b.effect==ailment_source::kNone || ailment_source::kEffects[b.effect].kind!=kCurse);}
    previous=0;
    for(const auto& t:ailment_source::kTargets){CHECK(t.id>previous || !previous);previous=t.id;CHECK(t.bleed==100 || t.bleed==30);}
}

// The floor under the feet (HitMtrlParam): a swamp wades and gives its own effect again and again, one at a time.
static void floors() {
    const auto* swamp=ailment_source::floor(23);const auto* deep=ailment_source::floor(21);
    CHECK(swamp && swamp->effect==4021 && deep && !deep->effect && deep->wade>0);
    CHECK(!ailment_source::floor(0) && !ailment_source::floor(2) && ailment_source::floor(123)==swamp);
    const float dt=1.f/60;
    PlayerEffects effect;effect.reset();
    effect.stand(nullptr);CHECK(!effect.wading() && !effect.advance(dt).floor_effect);
    effect.stand(deep);CHECK(effect.wading() && !effect.advance(dt).floor_effect);
    // Off the water the mark lasts a tenth of a second.
    int frames=1;while(effect.wading() && frames<20){effect.advance(dt);++frames;}
    CHECK(frames>=6 && frames<=7);
    int given=0;
    for(int i=0;i<60;++i){effect.stand(swamp);given+=effect.advance(dt).floor_effect==4021;}
    CHECK(given>=8 && given<=16);
    // The last one still ends after the feet have left.
    effect.stand(swamp);effect.advance(dt);given=0;
    for(int i=0;i<30;++i)given+=effect.advance(dt).floor_effect==4021;
    CHECK(given<=1 && !effect.wading());
    effect.stand(swamp);effect.reset();CHECK(!effect.wading() && !effect.advance(dt).floor_effect);
    // Standing in it poisons in the end.
    CHECK(effect.setResistance(ailment_source::kPoison,90));
    int stood=0;
    for(;stood<60*60 && !effect.active(ailment_source::kPoison);++stood) {
        effect.stand(swamp);
        const auto step=effect.advance(dt);
        if(step.floor_effect)effect.contact(ailment_source::effect(step.floor_effect),true,1,0);
    }
    CHECK(effect.active(ailment_source::kPoison) && stood>60 && stood<60*10);
    std::printf("swamp poisons in %.2f s at resistance 90\n",stood*dt);
}

int main() {
    using Contact=PlayerEffects::Contact;
    constexpr float dt=1.f/60;
    const float nan=std::numeric_limits<float>::quiet_NaN();
    PlayerEffects effect;
    CHECK(!effect.setResistance(kPoison,0));CHECK(!effect.setResistance(kPoison,65536));
    CHECK(strike(effect,120100,true,1,0)==Contact::Rejected);
    CHECK(effect.setResistance(kPoison,90));
    const auto clean=effect.snapshot();
    for(auto attack:{0u,120104u,279000u})CHECK(strike(effect,attack,true,1,0)==Contact::Rejected);
    CHECK(strike(effect,120100,false,1,0)==Contact::Rejected);
    CHECK(strike(effect,120100,true,nan,0)==Contact::Rejected);
    CHECK(strike(effect,120100,true,1,nan)==Contact::Rejected);
    CHECK(equal(clean,effect.snapshot()));
    // Independent status admission, shield cut and exact threshold boundaries.
    CHECK(strike(effect,120100,true,1,85)==Contact::Accumulated);
    CHECK(effect.buildup(kPoison)==6); // trunc(45*(1-.85)), not physical chip
    effect.reset();CHECK(strike(effect,120101,true,.19f,40)==Contact::Accumulated);
    CHECK(effect.buildup(kPoison)==4); // trunc(trunc(8.55)*.6), not trunc(5.13)
    effect.reset();CHECK(strike(effect,120102,true,1,0)==Contact::Accumulated);
    CHECK(effect.buildup(kPoison)==45 && !effect.active(kPoison));
    CHECK(strike(effect,120103,true,1,0)==Contact::Activated);
    CHECK(effect.active(kPoison) && effect.buildup(kPoison)==0);
    const auto activated=effect.snapshot();
    CHECK(strike(effect,120100,true,1,0)==Contact::Rejected);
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
        if(effect.snapshot().ailments[0].expiring)expiry_mark=i+58;
        if(a.expired)expired_at=i+58;
    }
    CHECK(ticks==191 && expiry_mark==10801 && expired_at==10802);CHECK(!effect.active(kPoison));
    CHECK(effect.advance(dt).source_hp_loss==0);
    // Absolute tolerance is retained on increased resistance, not multiplied or
    // accumulated on every refresh. Lowering the threshold alone never poisons.
    effect.reset();CHECK(strike(effect,120100,true,1,0)==Contact::Accumulated);
    CHECK(effect.setResistance(kPoison,120));CHECK(effect.buildup(kPoison)==75);
    for(unsigned i=0;i<50;++i)CHECK(effect.setResistance(kPoison,120));
    CHECK(effect.buildup(kPoison)==75);
    CHECK(effect.setResistance(kPoison,30));CHECK(effect.buildup(kPoison)==0 && !effect.active(kPoison));
    CHECK(effect.setResistance(kPoison,90));effect.reset();
    CHECK(strike(effect,120100,true,1,0)==Contact::Accumulated);
    for(unsigned i=0;i<120;++i)effect.advance(dt);
    // Float32 5*(1/60) plus the retained carry is still just below ten
    // after 120 steps. Do not round the native truncation up at this boundary.
    CHECK(effect.buildup(kPoison)==36);
    CHECK(effect.snapshot().ailments[0].carry>.999f);
    effect.advance(dt);CHECK(effect.buildup(kPoison)==35);
    const float carry=effect.snapshot().ailments[0].carry;
    effect.cure(1);CHECK(effect.buildup(kPoison)==0 && !effect.active(kPoison));
    CHECK(effect.snapshot().ailments[0].carry==carry);
    strike(effect,120100,true,1,0);strike(effect,120100,true,1,0);
    CHECK(effect.active(kPoison));effect.advance(dt);effect.cure(1);
    CHECK(!effect.active(kPoison) && effect.advance(dt).source_hp_loss==0);
    // Atomic malformed-state refusal, including NaN and unrelated status types.
    auto before=effect.snapshot();
    for(unsigned i=0;i<7;++i) {
        auto bad=before;
        if(i==0)bad.ailments[0].tolerance=bad.ailments[0].capacity+1;
        if(i==1)bad.ailments[0].carry=nan;
        if(i==2)bad.ailments[0].remaining=nan;
        if(i==3)bad.ailments[0].tick_wait=nan;
        if(i==4)bad.ailments[0].effect=5260;
        if(i==5)bad.ailments[0].remaining=181;
        if(i==6)bad.ailments[0].tick_wait=1;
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
    enemyStatus();guardStatus();itemReceipts();saveAndTravel();coatings();otherAilments();floors();
    std::printf("player effect boundaries, source clock, item receipts, guard, codec and persistent session: %u checks, 0 failures; value=%zu bytes\n",checks,sizeof(PlayerEffects));
}
