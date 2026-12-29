#include "engine/anim/composite_character.h"
#include "gameplay/character/player_items.h"
#include "gameplay/character/action_windows.h"
#include "gameplay/character/combat_input.h"
#include "gameplay/character/animation_state.h"
#include "gameplay/core/fixed_step.h"
#include "gameplay/combat/player_melee.h"
#include "gameplay/progression/bonfire_menu.h"
#include "gameplay/camera/bow_aim.h"
#include "gameplay/character/bow_source_tables.h"
#include "gameplay/combat/equipment_combat.h"
#include "gameplay/combat/projectiles.h"
#include "gameplay/combat/player_bombs.h"
#include "engine/anim/character.h"
#include "engine/collision/collision_world.h"
#include "engine/combat/character_volumes.h"
#include "gameplay/progression/player_source_tables.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

using namespace ds;
using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do {++checks;if(!(x)){++failures;std::fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#x);}}while(0)

// Synthetic geometry, real CharacterController/CollisionQuery. Inventory grants
// below are test fixtures and are never a normal Knight ammo acquisition path.
struct World {
    std::vector<float> vertices;
    std::vector<dsf::CollTriangle> triangles;
    std::vector<uint32_t> indices;
    uint32_t offsets[2]{};
    dsf::CollisionInfo info{};
    CollisionData data;
    CollisionWorld engine;
    StaticWorldCollision collision;
    CollisionQuery query;
    ~World(){query.shutdown();engine.shutdown();}
    void quad(Vec3 a,Vec3 b,Vec3 c,Vec3 d) {
        const auto n=uint32_t(vertices.size()/3);
        for(Vec3 p:{a,b,c,d}){vertices.push_back(p.x);vertices.push_back(p.y);vertices.push_back(p.z);}
        triangles.push_back({{n,n+1,n+2},0,0,1});triangles.push_back({{n,n+2,n+3},0,0,1});
    }
    explicit World(bool wall=false) {
        quad({-20,0,-20},{-20,0,20},{20,0,20},{20,0,-20});
        if(wall)quad({-20,0,-3},{20,0,-3},{20,5,-3},{-20,5,-3});
        for(uint32_t i=0;i<triangles.size();++i)indices.push_back(i);
        offsets[1]=uint32_t(indices.size());info.grid_origin[0]=info.grid_origin[1]=-25;
        info.grid_cell=50;info.grid_nx=info.grid_nz=1;
        data.info=&info;data.vertices=vertices.data();data.vertex_count=uint32_t(vertices.size()/3);
        data.triangles=triangles.data();data.triangle_count=uint32_t(triangles.size());
        data.grid_indices=indices.data();data.grid_index_count=uint32_t(indices.size());data.grid_offsets=offsets;
        CHECK(engine.init(&data));CHECK(collision.bind(&engine));CHECK(query.init(&engine));
    }
};
static int clipIndex(const CharacterData& c,uint32_t id) {
    for(uint32_t i=0;i<c.anim_count;++i)if(c.anims[i].id==id)return int(i);
    return -1;
}
// The clips of one launcher as GameRuntime::prepareLauncher reads them: from its class pack, the empty clip of a
// bow from c0000.
static const bow_source::Launcher& kShortBow=*bow_source::launcher(bow_source::kWeapon);
static const bow_source::Stance& kBowStance=kShortBow.stance[0];
static CharacterData base_player,bow_pack;static CharacterData sword_pack;
constexpr uint32_t kRigBones=32;  // runtime/actor_state.h kWeaponRigBones
static bool arm(BowUse& bow,const bow_source::Launcher& launcher,const CharacterData& pack,BowUse::Hand hand,bool weak) {
    uint32_t ids[BowUse::kClips];BowUse::clipIds(launcher.stance[unsigned(hand)],weak,ids);
    CharacterController::ActionClip clips[BowUse::kClips];
    for(unsigned i=0;i<BowUse::kClips;++i) {
        if(!ids[i])continue;
        const CharacterData& c=clipIndex(pack,ids[i])>=0?pack:base_player;
        const int index=clipIndex(c,ids[i]);
        if(index<0){std::fprintf(stderr,"launcher %u: clip %u is missing\n",launcher.id,ids[i]);return false;}
        auto& clip=clips[i];clip.clip_id=ids[i];clip.duration=c.anims[index].duration;
        if((i==2 || i==3) && !sourceActionWindows(c,unsigned(index),&clip,{},true))return false;
        Vec3 motion;
        if(rootMotionDelta(c,index,0,clip.duration,&motion) && std::fabs(motion.z)>0.05f) {
            clip.count=CharacterController::ActionClip::kMaxSamples;
            for(int k=0;k<clip.count;++k) {
                rootMotionDelta(c,index,0,clip.duration*k/(clip.count-1),&motion);clip.distance[k]=motion.z;
            }
        }
    }
    return bow.configure(launcher,hand,weak,clips);
}
static bool arm(BowUse& bow,bool weak) {return arm(bow,kShortBow,bow_pack,BowUse::Hand::Both,weak);}
static ProgressionState inventory(unsigned ammo=3) {
    ProgressionState s;s.newGame();CHECK(s.initializeKnightEquipment());
    CHECK(s.add(inventoryKey(ItemKind::Weapon,bow_source::kWeapon),1));
    if(ammo)CHECK(s.add(inventoryKey(ItemKind::Weapon,bow_source::kAmmo),ammo));
    CHECK(s.equipHand(false,bow_source::kWeapon));return s;
}
static void tick(BowUse& bow,CharacterController& p,ProgressionState& s,World& w,bool held,
                 PlayerInput input={}) {
    constexpr float dt=1.0f/60;
    p.update(input,0,dt,&w.collision);bow.update(dt,held,p,s);
}
static void enterHold(BowUse& bow,CharacterController& p,ProgressionState& s,World& w) {
    CHECK(bow.begin(p,s,0));
    for(unsigned i=0;i<600 && bow.phase()==BowUse::Phase::Draw;++i)tick(bow,p,s,w,true);
    CHECK(bow.phase()==BowUse::Phase::Hold);
}
static void facing() {
    World w;auto s=inventory();CharacterController p;p.setStart({},0,&w.collision);
    BowUse bow;CHECK(arm(bow,true));enterHold(bow,p,s,w);
    PlayerInput input;input.lock_on=true;input.lock_target={-4,0,0};
    const float before=p.stateTime();const float hp=p.health(),stamina=p.stamina();
    for(unsigned i=0;i<15;++i) {
        const float yaw=p.yaw();tick(bow,p,s,w,true,input);
        CHECK(std::fabs(std::remainder(p.yaw()-yaw,6.2831853f))<=10.0f/60+0.0001f);
        CHECK(bow.phase()==BowUse::Phase::Hold && !bow.takeShot(p,s));
    }
    CHECK(p.stateTime()>before);CHECK(p.yaw()>1.5f);CHECK(length(p.position())<0.001f);
    CHECK(p.health()==hp && p.stamina()==stamina);
    const float tracked=p.yaw();input.lock_on=false;input.lock_target={4,0,0};
    tick(bow,p,s,w,true,input);CHECK(std::fabs(p.yaw()-tracked)<0.0001f);
    input.lock_on=true;input.lock_target={NAN,0,NAN};tick(bow,p,s,w,true,input);
    CHECK(std::isfinite(p.yaw()));
    // Ordinary actions still retain their original facing even with lock-on input.
    p.setStart({},0,&w.collision);CharacterController::ActionClip door;door.clip_id=7110;door.duration=2;
    CHECK(p.startAction(door,{},0));input.lock_target={-4,0,0};
    for(unsigned i=0;i<30;++i)p.update(input,0,1.0f/60,&w.collision);
    CHECK(std::fabs(p.yaw())<0.0001f && p.actionClipId()==7110);
}
static void phases(bool weak) {
    World w;auto s=inventory();CharacterController p;p.setStart({},0,&w.collision);
    BowUse bow;CHECK(arm(bow,weak));enterHold(bow,p,s,w);
    const float stamina=p.stamina();tick(bow,p,s,w,false);
    CHECK(bow.phase()==BowUse::Phase::Fire);
    CHECK(p.actionClipId()==(weak?kBowStance.weak_fire:kBowStance.fire));
    CHECK(std::fabs(p.stamina()-(stamina-kBowStance.stamina))<0.0001f);
    CHECK(bow.takeShot(p,s));CHECK(!bow.takeShot(p,s));
    CHECK(s.consume(inventoryKey(ItemKind::Weapon,bow_source::kAmmo)));
    CHECK(s.quantity(ItemKind::Weapon,bow_source::kAmmo)==2);
    CHECK(!bow.begin(p,s,0));
    for(unsigned i=0;i<600 && bow.active();++i){tick(bow,p,s,w,false);CHECK(!bow.takeShot(p,s));}
    CHECK(!bow.active() && p.state()==CharacterState::Idle);
    const auto snapshot=s.snapshot();ProgressionState restored;CHECK(restored.restore(snapshot));
    CHECK(restored.quantity(ItemKind::Weapon,bow_source::kAmmo)==2 && restored.weapon()==bow_source::kWeapon);
    enterHold(bow,p,s,w);HitInfo hit;hit.damage=10;hit.unblockable=true;
    CHECK(p.hit(hit)==HitResult::Staggered);bow.update(1.0f/60,false,p,s);
    CHECK(!bow.active() && !bow.takeShot(p,s));CHECK(s.quantity(ItemKind::Weapon,bow_source::kAmmo)==2);
    // Empty ammunition uses its original clip; cannot release a phantom projectile.
    p.setStart({},0,&w.collision);s=inventory(0);
    CHECK(bow.begin(p,s,0));CHECK(bow.phase()==BowUse::Phase::Empty && p.actionClipId()==kBowStance.empty);
    for(unsigned i=0;i<600 && bow.active();++i){tick(bow,p,s,w,false);CHECK(!bow.takeShot(p,s));}
    CHECK(!bow.active());
    // Loss of the selected weapon, death, and non-finite deltas cannot emit a shot.
    p.setStart({},0,&w.collision);s=inventory();enterHold(bow,p,s,w);
    CHECK(s.equipHand(false,player_source::kKnightWeapon));tick(bow,p,s,w,false);
    CHECK(!bow.active() && !bow.takeShot(p,s));
    p.setStart({},0,&w.collision);s=inventory();enterHold(bow,p,s,w);
    const auto phase=bow.phase();bow.update(NAN,false,p,s);CHECK(bow.phase()==phase);
    CHECK(p.damage(1000));bow.update(1.0f/60,false,p,s);CHECK(!bow.active() && !bow.takeShot(p,s));
}
static void frameBatches() {
    // Production advances up to four controller ticks, then emits once per rendered
    // frame. A short press during draw must neither vanish nor fire more than once.
    for(unsigned batch:{1u,2u,4u})for(bool weak:{false,true}) {
        World w;auto s=inventory(1);CharacterController p;p.setStart({},0,&w.collision);
        BowUse bow;CHECK(arm(bow,weak));CHECK(bow.begin(p,s,0));
        unsigned shots=0;
        for(unsigned frame=0;frame<600 && bow.active();++frame) {
            for(unsigned step=0;step<batch;++step)tick(bow,p,s,w,frame==0);
            if(bow.takeShot(p,s)) {
                ++shots;CHECK(s.consume(inventoryKey(ItemKind::Weapon,bow_source::kAmmo)));
            }
        }
        CHECK(shots==1 && !bow.active() && s.quantity(ItemKind::Weapon,bow_source::kAmmo)==0);
        CHECK(bow.begin(p,s,0) && bow.phase()==BowUse::Phase::Empty);bow.cancel();
        CHECK(!bow.takeShot(p,s));
    }
}
static ProjectileSpec arrowSpec() {
    const auto a=equippedKnightArrow(bow_source::kWeapon,bow_source::kAmmo);CHECK(a.supported);
    const auto& arrow=*bow_source::ammo(bow_source::kAmmo);
    ProjectileSpec s;s.speed=arrow.speed;s.acceleration=arrow.acceleration;s.max_speed=arrow.max_speed;
    s.gravity=arrow.gravity;s.range=arrow.range;s.far_acceleration=arrow.far_acceleration;
    s.far_gravity=arrow.far_gravity;s.lifetime=arrow.lifetime;s.radius=arrow.radius;
    s.damage=s.source_physical=a.source_physical;s.legacy_damage=a.source_physical*kPlayerPhysicalScale;
    s.stamina_damage=a.stamina_damage;s.attribute=a.attribute;s.unblockable=a.unblockable;s.source_bullet=arrow.bullet;
    return s;
}
static void projectiles() {
    World w(true);CombatWorld combat;CHECK(combat.init());
    const int shooter=combat.add({0.35f,1.7f,0},{}),target=combat.add({0.35f,1.7f,1},{0,0,-2});
    ProjectilePool pool;const auto spec=arrowSpec();CHECK(std::fabs(spec.source_physical-35.78836f)<0.001f);
    CHECK(pool.spawn(combat,shooter,{0,1,0},{0,0,-1},spec));HitEvent hit[8];unsigned hits=0;
    for(unsigned i=0;i<120;++i){pool.update(combat,w.query,1.0f/60);hits+=pool.filterHits(hit,combat.takeHits(hit,8));}
    CHECK(hits==1 && pool.bodyHits()==1 && pool.activeCount()==0);
    const auto* shot=pool.shotForSwing(hit[0].swing);CHECK(shot && shot->spec.source_bullet==500);
    if(shot)CHECK(shot->spec.source_physical==spec.source_physical && shot->spec.attribute==3);
    combat.setPosition(target,{0,0,-4});CHECK(pool.spawn(combat,shooter,{0,1,0},{0,0,-1},spec));
    for(unsigned i=0;i<120;++i)pool.update(combat,w.query,1.0f/60);
    CHECK(combat.takeHits(hit,8)==0 && pool.worldHits()==1);
    for(unsigned i=0;i<ProjectilePool::kCapacity;++i)CHECK(pool.spawn(combat,shooter,{0,1,0},{1,0,0},spec));
    CHECK(!pool.spawn(combat,shooter,{0,1,0},{1,0,0},spec));
    pool.reset(combat);CHECK(pool.activeCount()==0);
    CHECK(!pool.spawn(combat,shooter,{NAN,1,0},{0,0,-1},spec));
    CHECK(!pool.spawn(combat,shooter,{0,1,0},{0,0,0},spec));
    auto bad=spec;bad.lifetime=std::numeric_limits<float>::infinity();
    CHECK(!pool.spawn(combat,shooter,{0,1,0},{0,0,-1},bad));
}
// Bullets of enemies: a stream of growing puffs on one hit list, and a shot with separate attacks for its flight, its
// blast and the cloud that stays.
static void enemyBullets() {
    constexpr float kStep=1.0f/30;
    World w(true);
    {   // Dung Pie (Bullet 150/151): no attack row; the flight stops at the body, only the blast reaches targets, every contact carries the status
        CombatWorld combat;CHECK(combat.init());ProjectilePool pool;HitEvent hit[8];
        const auto* item=bomb_source::item(bomb_source::kDungPie);CHECK(item && item->attack==0 && item->child==151);
        ProjectileSpec s=playerBombSpec(*item);
        CHECK(s.status==3120 && s.source_attack==0 && !s.effect && s.source_fire==0);
        CHECK(ailment_source::effect(bomb_source::kDungPieShooter) && ailment_source::effect(bomb_source::kDungPieShooter)->kind==ailment_source::kToxic);
        // No other thrown item but the talisman (its own check) carries a status.
        for(const auto& b:bomb_source::kItems)if(b.goods!=bomb_source::kDungPie && b.goods!=bomb_source::kTalisman)CHECK(playerBombSpec(b).status==0);
        const int thrower=combat.add({0.35f,1.7f,1},{0,0,0}),struck=combat.add({0.35f,1.7f,0},{0,0,-3}),beside=combat.add({0.35f,1.7f,0},{1.0f,0,-3});
        CHECK(pool.spawn(combat,thrower,{0,1,0},{0,0,-1},s));
        unsigned flight=0,blast[2]={};
        for(int f=0;f<120;++f) {
            pool.update(combat,w.query,kStep);
            const unsigned n=pool.filterHits(hit,combat.takeHits(hit,8));
            for(unsigned i=0;i<n;++i) {
                const auto* shot=pool.shotOf(hit[i]);CHECK(shot && shot->spec.status==3120);
                if(ProjectilePool::phaseOf(hit[i])==ProjectilePool::kFlight)++flight;else ++blast[hit[i].target==beside];
            }
        }
        CHECK(flight==0 && blast[0]==1 && blast[1]==1); // the flight has no attack row: no hit of its own; the blast sphere (0.6 -> 1.4 m) reaches the neighbour once
        CHECK(pool.activeCount()==0);
    }
    {
        CombatWorld combat;CHECK(combat.init());ProjectilePool pool;HitEvent hit[8];
        const int breather=combat.add({0.35f,1.7f,1},{0,0,0}),target=combat.add({0.35f,1.7f,0},{0,0,-2});
        ProjectileSpec s{4,0,4,0,20,0,0,.6f,.3f,0,32700};
        s.source_attack=32700;s.radius_max=.7f;s.radius_spread=.6f;s.interval=.2f;s.hit_record=.3f;s.penetrate=s.shared=true;
        CHECK(pool.spawn(combat,breather,{0,1,0},{0,0,-1},s));
        CHECK(!pool.feed(breather,32701,{0,1,0},{0,0,-1}) && !pool.feed(target,32700,{0,1,0},{0,0,-1}));
        unsigned hits=0,most=0;float first=-1,last=-10;
        for(int f=0;f<60;++f) {
            if(f<45)CHECK(pool.feed(breather,32700,{0,1,0},{0,0,-1}));
            pool.update(combat,w.query,kStep);
            most=std::max(most,pool.activeCount());
            const unsigned n=pool.filterHits(hit,combat.takeHits(hit,8));
            for(unsigned i=0;i<n;++i) {
                const float at=float(f)*kStep;
                const auto* shot=pool.shotOf(hit[i]);CHECK(hit[i].target==target && shot && shot->spec.source_bullet==32700);
                if(first<0)first=at;else CHECK(at-last>=.3f-1.5f*kStep); // one hit list: many puffs, one contact per record time
                last=at;++hits;
            }
        }
        CHECK(first>=.2f && first<.6f);
        CHECK(hits>=3 && hits<=6);
        CHECK(most>=3 && most<=ProjectilePool::kStreamShots);
        CHECK(pool.activeCount()==0); // nobody feeds it: the last puffs fly out and it ends
        CHECK(std::fabs(ProjectilePool::Shot{}.flightRadius(1))<1e-6f);
        // A wall stops the puffs of a bullet that does not pass the map.
        combat.setPosition(target,{0,0,-4.2f});hits=0;
        CHECK(pool.spawn(combat,breather,{0,1,-2},{0,0,-1},s));
        for(int f=0;f<60;++f){pool.feed(breather,32700,{0,1,-2},{0,0,-1});pool.update(combat,w.query,kStep);hits+=pool.filterHits(hit,combat.takeHits(hit,8));}
        CHECK(hits==0);
    }
    for(const bool shares:{false,true}) {
        CombatWorld combat;CHECK(combat.init());ProjectilePool pool;HitEvent hit[8];
        const int thrower=combat.add({0.35f,1.7f,1},{0,0,0}),struck=combat.add({0.35f,1.7f,0},{0,0,-2}),beside=combat.add({0.35f,1.7f,0},{1.6f,0,-2});
        ProjectileSpec s{10,0,10,0,20,0,0,2,.2f,0,32701};
        s.source_attack=32701;s.hit_bullet=32702;s.blast_radius=1;s.blast_max_radius=2.8f;s.blast_spread=.5f;s.blast_lifetime=1;
        s.own_attacks=true;s.shared=s.blast_shares=shares;s.linger_attack=77;
        s.linger_bullet=32703;s.linger_radius=2.8f;s.linger_life=4;s.linger_record=1;
        CHECK(pool.spawn(combat,thrower,{0,1,0},{0,0,-1},s));
        unsigned flight=0,blast[2]={},cloud[2]={};
        for(int f=0;f<240;++f) {
            pool.update(combat,w.query,kStep);
            const unsigned n=pool.filterHits(hit,combat.takeHits(hit,8));
            for(unsigned i=0;i<n;++i) {
                const auto* shot=pool.shotOf(hit[i]);CHECK(shot && (hit[i].target==struck || hit[i].target==beside));if(!shot)continue;
                const auto by=ProjectilePool::phaseOf(hit[i]);
                const unsigned who=hit[i].target==beside;const uint32_t bullet=shot->bullet(by);
                if(bullet==32701){++flight;CHECK(!who && shot->attack(by)==32701);}
                else if(bullet==32702){++blast[who];CHECK(shot->attack(by)==0);}
                else {CHECK(bullet==32703 && shot->attack(by)==77);++cloud[who];}
            }
        }
        CHECK(flight==1 && blast[0]==(shares?0u:1u) && blast[1]==1);
        CHECK(cloud[0]>=3 && cloud[0]<=5 && cloud[1]>=3 && cloud[1]<=5); // four seconds, a second apart
        CHECK(pool.activeCount()==0);
    }
}
// Every muzzle dummy of every launcher is on c0000 and near the body in the poses it fires from.
static void sourcePose(const CharacterData& c,const CharacterData& pack,const bow_source::Launcher& launcher) {
    std::vector<Mat34> model(pack.bone_count),skin(pack.bone_count);
    for(const auto& stance:launcher.stance)for(bool weak:{false,true}) {
        const auto* shots=weak?stance.weak_shot:stance.shot;
        for(unsigned n=0;n<(weak?stance.weak_shots:stance.shots);++n) {
            int dummy=-1;for(uint32_t i=0;i<c.dummy_count;++i)if(c.dummies[i].ref_id==shots[n].dummy)dummy=int(i);
            const int index=clipIndex(pack,weak?stance.weak_fire:stance.fire);
            CHECK(dummy>=0 && index>=0);if(dummy<0 || index<0)continue;
            evaluatePose(pack,index,shots[n].time,model.data(),skin.data());
            Vec3 p;const PoseSource pose{nullptr,{},model.data()};
            const Mat34 identity{{{1,0,0,0},{0,1,0,0},{0,0,1,0}}};
            CHECK(dummyWorldPosition(c,dummy,pose,identity,&p));
            // At the height of the arms and not behind the body (clips face +z): a light crossbow shoots from the hip.
            if(!(p.z>-.1f && p.z<2.f && p.y>.6f && p.y<2.f && std::fabs(p.x)<1.f))std::fprintf(stderr,"launcher %u dummy %u at %.2f %.2f %.2f\n",launcher.id,shots[n].dummy,p.x,p.y,p.z);
            CHECK(p.z>-.1f && p.z<2.f && p.y>.6f && p.y<2.f && std::fabs(p.x)<1.f);
        }
    }
}
static CharacterData loadSibling(const std::string& dir,const char* name) {
    CharacterData c;const auto error=loadCharacter((dir+name).c_str(),&c);
    if(error!=LoadError::None)std::fprintf(stderr,"%s%s: %s\n",dir.c_str(),name,loadErrorString(error));
    CHECK(error==LoadError::None);return c;
}
// Every bow and crossbow: its clips exist in its pack, it shoots as often as its clip says and with its own kind of
// ammunition, a crossbow then reloads, and the attack rating follows the ammunition and the hands.
static void launchers(const std::string& dir) {
    for(const auto& l:bow_source::kLaunchers) {
        const auto* e=supportedEquipment(l.id);CHECK(e && e->pack_group);if(!e)continue;
        char name[24];std::snprintf(name,sizeof(name),"wp_a%02u.dsa",unsigned(e->pack_group));
        CharacterData pack=loadSibling(dir,name);if(!pack.anim_count)continue;
        sourcePose(base_player,pack,l);
        std::snprintf(name,sizeof(name),"we_%04u.dsa",unsigned(weaponRigModel(l.id)));
        CharacterData rig=loadSibling(dir,name);
        CHECK(l.bow==!l.stance[1].fire && l.bow==!l.stance[2].fire && l.stance[0].fire);
        const uint32_t round=bow_source::kFirstAmmo[unsigned(l.ammo)];
        for(unsigned hand=0;hand<3;++hand)for(bool weak:{false,true}) {
            const auto& stance=l.stance[hand];if(!stance.fire)continue;
            // The limbs move with the shot. A bow has no clip of its own for a shot below its requirements.
            CHECK((l.bow && weak) || clipIndex(rig,weak?stance.weak_fire:stance.fire)>=0);
            World w;ProgressionState s;s.newGame();CHECK(s.initializeKnightEquipment());
            CHECK(s.add(inventoryKey(ItemKind::Weapon,l.id),1));CHECK(s.add(inventoryKey(ItemKind::Weapon,round),5));
            const bool left=hand==unsigned(BowUse::Hand::Left);
            CHECK(s.equipHand(left,l.id));CHECK(s.ammo(l.ammo)==round);
            CharacterController p;p.setStart({},0,&w.collision);
            BowUse bow;CHECK(arm(bow,l,pack,BowUse::Hand(hand),weak));
            CHECK(bow.begin(p,s,0));unsigned shots=0;bool reloaded=false,held=false;
            for(unsigned i=0;i<900 && bow.active();++i) {
                tick(bow,p,s,w,false);reloaded|=bow.phase()==BowUse::Phase::Reload;held|=bow.phase()==BowUse::Phase::Hold;
                while(bow.takeShot(p,s)){++shots;CHECK(s.consume(inventoryKey(ItemKind::Weapon,round)));}
            }
            CHECK(!bow.active() && !held && shots==(weak?stance.weak_shots:stance.shots));
            CHECK(reloaded==!l.bow && s.quantity(ItemKind::Weapon,round)==5-shots);
            CHECK(p.state()==CharacterState::Idle);
        }
        {   // Behind a raised shield a crossbow fires (ESD chr/c0000 1:75 23.3 and 1:76 21.3 -> 69); a bow needs both hands.
            World w;ProgressionState s;s.newGame();CHECK(s.initializeKnightEquipment());
            CHECK(s.add(inventoryKey(ItemKind::Weapon,l.id),1) && s.add(inventoryKey(ItemKind::Weapon,round),5) && s.equipHand(false,l.id));
            CharacterController p;p.setStart({},0,&w.collision);PlayerInput guard;guard.guard=true;
            for(unsigned i=0;i<20;++i)p.update(guard,0,1.0f/60,&w.collision);
            CHECK(p.guarding());
            BowUse bow;CHECK(arm(bow,l,pack,l.bow?BowUse::Hand::Both:BowUse::Hand::Right,false));CHECK(bow.begin(p,s,0)==!l.bow);
        }
        for(const auto& ammo:bow_source::kAmmoTypes) {
            const auto both=equippedKnightArrow(l.id,ammo.id,{},{},true),one=equippedKnightArrow(l.id,ammo.id,{},{},false);
            CHECK(both.supported==(ammo.kind==l.ammo));if(!both.supported)continue;
            CHECK(both.total()>=one.total() && both.attack==ammo.attack && both.stamina_damage>=ammo.stamina);
            CHECK((both.element[1]>0)==(ammo.element[1]>0 || e->element[1]>0));
            CHECK(both.poise_damage>=ammo.poise && both.damage_level==ammo.damage_level);
        }
        freeCharacter(&pack);freeCharacter(&rig);
    }
    // A bow never goes to the left hand; a crossbow does and takes the chosen bolt.
    ProgressionState s;s.newGame();CHECK(s.initializeKnightEquipment());
    CHECK(s.add(inventoryKey(ItemKind::Weapon,1201000),1) && s.add(inventoryKey(ItemKind::Weapon,1250000),1));
    CHECK(!s.equipHand(true,1201000));CHECK(s.equipHand(true,1250000));
    CHECK(heldLauncher(s).left && heldLauncher(s).item==1250000 && !leftHandRules(1250000).weapon);
    CHECK(s.equipHand(false,1201000));CHECK(!heldLauncher(s).left && heldLauncher(s).item==1201000 && heldBow(1201000) && !heldBow(1250000));
    // Ammunition of each kind is chosen apart, and a save keeps all three choices.
    CHECK(s.add(inventoryKey(ItemKind::Weapon,2001000),4) && s.add(inventoryKey(ItemKind::Weapon,2101000),4));
    CHECK(s.ammo()==2001000 && s.ammo(bow_source::AmmoKind::Bolt)==2101000);  // the first find is chosen at once
    CHECK(s.add(inventoryKey(ItemKind::Weapon,2000000),4) && s.ammo()==2001000 && s.selectAmmo(2000000) && s.selectAmmo(2001000));
    CHECK(s.ammo()==2001000 && s.ammo(bow_source::AmmoKind::Bolt)==2101000);
    ProgressionState restored;CHECK(restored.restore(s.snapshot()));
    CHECK(restored.ammo(bow_source::AmmoKind::Bolt)==2101000 && restored.ammo(bow_source::AmmoKind::Arrow)==2001000);
}
// A whip reaches farther than a sword, only while its strike interval runs, and from either hand.
static void whips(const std::string& dir) {
    CharacterData pack=loadSibling(dir,"wp_a43.dsa");if(!pack.anim_count)return;
    std::vector<Mat34> model(pack.bone_count),skin(pack.bone_count),rig_model(kRigBones),rig_skin(kRigBones);
    int hand[2]={-1,-1};
    for(uint32_t i=0;i<pack.bone_count;++i) {
        if(!std::strcmp(pack.bones[i].name,"R_Weapon"))hand[0]=int(i);
        if(!std::strcmp(pack.bones[i].name,"L_Weapon"))hand[1]=int(i);
    }
    CHECK(hand[0]>=0 && hand[1]>=0);
    unsigned found=0;
    for(const auto& row:combat_source::kEquipment) {
        const auto* e=&row;const uint32_t weapon=row.id;
        if(e->motion!=combat_source::kWhipMotion)continue;
        ++found;
        CHECK(leftHandWeapon(e) && leftHandRules(weapon).parry);
        char name[24];std::snprintf(name,sizeof(name),"we_%04u.dsa",unsigned(weaponRigModel(weapon)));
        CharacterData rig=loadSibling(dir,name);if(!rig.anim_count)continue;
        CHECK(rig.bone_count<=kRigBones);
        for(const auto& m:combat_source::playerMotions(e)) {
            const auto* strike=combat_source::whipStrike(m.attack);
            if(moveset_source::kick(m.clip)){CHECK(!strike);continue;}
            CHECK(strike);const int clip=clipIndex(pack,m.clip);CHECK(clip>=0);
            int bend=clipIndex(rig,m.clip);
            // The whips bring no clip for a fall in both hands: they hang then, as posePlayerWeaponRigs leaves them.
            if(bend<0){CHECK(m.logical_clip%1000/100==8);bend=clipIndex(rig,0);}
            if(!strike || clip<0 || bend<0)continue;
            const bool left=m.logical_clip>=5000;float w0=0,w1=0;
            CHECK(left?leftAttackWindow(pack,clip,&w0,&w1):playerAttackWindow(pack,clip,&w0,&w1));
            WhipPose whip;whip.rig=&rig;whip.animation=bend;whip.hand_bone=hand[left];whip.model=rig_model.data();whip.skin=rig_skin.data();
            CombatWorld combat;CHECK(combat.init());
            const int player=combat.add({.35f,1.8f,0},{});
            // How far its middle or its tip gets without the root motion: a falling strike has its sphere on the middle.
            const unsigned kind=m.logical_clip%1000/100;
            const float reach=kind==8?1.2f:kind==6?1.7f:kind==3?2.f:2.4f;
            combat.add({.35f,1.8f,1},{0,0,-reach});  // the player faces -z at yaw 0
            const int swing=combat.beginSwing(player);HitEvent hit[8];unsigned hits=0;float last=0;
            for(float t=0;t<pack.anims[clip].duration;t+=1/30.f) {
                const PlayerMeleeFrame from{t,{0,0,0},0},to{t+1/30.f,{0,0,0},0};
                const auto sample=sweepPlayerWhipFrame(combat,swing,pack,clip,whip,*strike,left,from,to,model.data(),skin.data());
                CHECK(!sample.poses || (to.time>=w0 && from.time<=w1));
                const unsigned n=combat.takeHits(hit,8);hits+=n;
                if(sample.poses)last=std::fmax(last,std::fmax(-sample.last_a.z,-sample.last_b.z));
            }
            if(hits!=1)std::fprintf(stderr,"whip %u clip %u: %u hits at %.1f m, end at %.2f m\n",weapon,m.clip,hits,reach,last);
            CHECK(hits==1);
        }
        freeCharacter(&rig);
    }
    CHECK(found==3);freeCharacter(&pack);
}
static void adjacentTargets() {
    World w;CombatWorld combat;CHECK(combat.init());
    const int shooter=combat.add({0.35f,1.7f,0},{});
    // Non-overlapping upright capsules: centre spacing ~0.712 m > 0.7 m.
    // Register the farther target first to expose actor-order-dependent delivery.
    const int far=combat.add({0.35f,1.7f,1},{-0.31f,0,-0.70f});
    const int near=combat.add({0.35f,1.7f,1},{0.31f,0,-0.35f});
    ProjectilePool pool;CHECK(pool.spawn(combat,shooter,{0,1,0},{0,0,-1},arrowSpec()));
    pool.update(combat,w.query,1.0f/60);HitEvent hits[ProjectilePool::kHitBatchCapacity];
    const auto raw=combat.takeHits(hits,ProjectilePool::kHitBatchCapacity);
    CHECK(raw==2);const auto count=pool.filterHits(hits,raw);
    std::printf("adjacent source Bullet500: raw_contacts=%u delivered=%u far=%d near=%d\n",raw,count,far,near);
    CHECK(count==1);if(count==1)CHECK(hits[0].target==near);
    CHECK(pool.suppressedContacts()==1 && pool.bodyHits()==2 && combat.dropped()==0);
    // Re-reading the same event cannot deliver the same projectile a second time.
    CHECK(pool.filterHits(hits,count)==0);
    // A second independent arrow is not suppressed by the first one's ledger.
    CHECK(pool.spawn(combat,shooter,{0,1,0},{0,0,-1},arrowSpec()));
    CHECK(pool.spawn(combat,shooter,{0,1,0},{0,0,-1},arrowSpec()));
    const int melee=combat.beginSwing(shooter);CHECK(melee>=0);
    CHECK(combat.sweep(melee,{0,1,0},{0,1,-1},{0,1,0},{0,1,-1},0.02f,1)==2);
    pool.update(combat,w.query,1.0f/60);
    const auto mixed=combat.takeHits(hits,ProjectilePool::kHitBatchCapacity);CHECK(mixed==6);
    const HitEvent melee0=hits[0],melee1=hits[1];
    CHECK(pool.filterHits(hits,mixed)==4);
    CHECK(hits[0].swing==melee0.swing && hits[0].target==melee0.target);
    CHECK(hits[1].swing==melee1.swing && hits[1].target==melee1.target);
    CHECK(hits[2].target==near && hits[3].target==near && hits[2].swing!=hits[3].swing);
    CHECK(pool.filterHits(nullptr,0)==0);
    CHECK(pool.filterHits(nullptr,1)==0 && pool.invalidHitBatches()==1);
    CHECK(pool.filterHits(hits,ProjectilePool::kHitBatchCapacity+1)==0 && pool.invalidHitBatches()==2);
    pool.reset(combat);
    // Unknown/non-projectile swings retain every event, in order.
    HitEvent ordinary[2];ordinary[0].swing=melee;ordinary[0].target=far;
    ordinary[1].swing=melee;ordinary[1].target=near;
    CHECK(pool.filterHits(ordinary,2)==2 && ordinary[0].target==far && ordinary[1].target==near);
}
static void projectileContactBoundaries() {
    World w;
    for(unsigned capacity:{1u,ProjectilePool::kHitBatchCapacity}) {
        CombatWorld combat;CHECK(combat.init(CombatWorld::kMaxCombatants,capacity));
        const int shooter=combat.add({0.35f,1.7f,0},{});
        const int first=combat.add({0.35f,1.7f,1},{-0.35f,0,-0.35f});
        const int second=combat.add({0.35f,1.7f,1},{0.35f,0,-0.35f});
        CHECK(first>=0 && second>=0);ProjectilePool pool;
        CHECK(pool.spawn(combat,shooter,{0,1,0},{0,0,-1},arrowSpec()));
        pool.update(combat,w.query,1.0f/60);CHECK(pool.activeCount()==0);
        HitEvent hits[ProjectilePool::kHitBatchCapacity];
        const auto raw=combat.takeHits(hits,ProjectilePool::kHitBatchCapacity);
        const auto delivered=pool.filterHits(hits,raw);
        if(capacity==1) {
            CHECK(combat.dropped()==1 && delivered==0); // no fabricated winner from incomplete contacts
        } else {
            CHECK(combat.dropped()==0 && delivered==1);
            CHECK(hits[0].target==first); // deterministic exact-projection tie, native priority unknown
        }
        // Reset clears a delivered-shot ledger as well as active physics.
        pool.reset(combat);CHECK(pool.spawn(combat,shooter,{0,1,0},{0,0,-1},arrowSpec()));
        pool.update(combat,w.query,1.0f/60);
        const auto next=combat.takeHits(hits,ProjectilePool::kHitBatchCapacity);
        CHECK(pool.filterHits(hits,next)==(capacity==1?0u:1u));
    }
}
static void contactBatchAcrossChunks() {
    World w;CombatWorld combat;CHECK(combat.init(CombatWorld::kMaxCombatants,ProjectilePool::kHitBatchCapacity));
    const int shooter=combat.add({0.35f,1.7f,0},{});
    const int far=combat.add({0.35f,1.7f,1},{-0.31f,0,-0.70f});
    const int near=combat.add({0.35f,1.7f,1},{0.31f,0,-0.35f});
    // Retain the original per-body-part event as well as its target/swing identity.
    const BodyPart parts[]={{{0.31f,0.35f,-0.35f},{0.31f,1.35f,-0.35f},0.35f},
                            {{3,0.35f,-3},{3,1.35f,-3},0.35f}};
    CHECK(combat.setBodyParts(near,parts,2));ProjectilePool pool;
    CHECK(pool.spawn(combat,shooter,{0,1,0},{0,0,-1},arrowSpec()));
    for(unsigned i=0;i<7;++i) {
        const int melee=combat.beginSwing(shooter);const Vec3 point(0.31f,1,-0.35f);
        CHECK(combat.sweep(melee,point,point,point,point,0.02f,1)==1);
    }
    pool.update(combat,w.query,1.0f/60);HitEvent hits[ProjectilePool::kHitBatchCapacity];
    const auto raw=combat.takeHits(hits,ProjectilePool::kHitBatchCapacity);CHECK(raw==9);
    CHECK(hits[7].target==far && hits[8].target==near);
    HitEvent ordinary[7];for(unsigned i=0;i<7;++i)ordinary[i]=hits[i];
    CHECK(pool.filterHits(hits,raw)==8);
    for(unsigned i=0;i<7;++i) {
        CHECK(hits[i].swing==ordinary[i].swing && hits[i].target==ordinary[i].target && hits[i].part==ordinary[i].part);
        CHECK(length(hits[i].point-ordinary[i].point)==0);
    }
    CHECK(hits[7].target==near && hits[7].part==0 && pool.suppressedContacts()==1 && combat.dropped()==0);
}
static void shieldAndEvade() {
    World w;auto s=inventory();CharacterController p;
    CombatSettings settings=p.combatSettings();applyKnightGuard(s.shield(),&settings);applyKnightArmor(s,&settings);
    p.setCombatSettings(settings);p.setStart({},0,&w.collision);
    CombatWorld combat;CHECK(combat.init());
    const int victim=combat.add({0.35f,1.7f,0},{}),shooter=combat.add({0.35f,1.7f,1},{0,0,-2});
    using namespace player_source;
    ProjectilePool pool;
    const ProjectileSpec spec{kArrowSpeed,kArrowAcceleration,kArrowMaxSpeed,kArrowGravity,kArrowRange,
        kArrowFarAcceleration,kArrowFarGravity,kArrowLifetime,kArrowRadius,float(kArrowAttackPhysical)*kNpcPhysicalScale,25000};
    auto incoming=[&](Vec3 origin,Vec3 direction,PlayerInput input) {
        CHECK(pool.spawn(combat,shooter,origin,direction,spec));HitEvent event;
        for(unsigned i=0;i<60;++i) {
            p.update(input,0,1.0f/60,&w.collision);combat.setPosition(victim,p.position());
            pool.update(combat,w.query,1.0f/60);
            if(pool.filterHits(&event,combat.takeHits(&event,1))) {
                CHECK(event.target==victim);
                const auto* shot=pool.shotForSwing(event.swing);CHECK(shot);
                if(shot)return p.hit(sourceNpcHit(combat_source::kArrowAttack,shot->previous,kNpcPhysicalScale,&p.combatSettings()));
            }
        }
        CHECK(false);return HitResult::Ignored;
    };
    PlayerInput guard;guard.guard=true;
    for(unsigned i=0;i<30;++i)p.update(guard,0,1.0f/60,&w.collision);
    CHECK(p.guarding());const float hp=p.health(),stamina=p.stamina();
    CHECK(incoming({0,1,-2},{0,0,1},guard)==HitResult::Blocked);
    CHECK(p.health()==hp && p.stamina()<stamina);
    HitResult blocked=HitResult::Blocked;
    for(unsigned i=0;i<20 && blocked==HitResult::Blocked;++i)blocked=incoming({0,1,-2},{0,0,1},guard);
    CHECK(blocked==HitResult::GuardBroken && p.stamina()==0);
    p.setStart({},0,&w.collision);
    for(unsigned i=0;i<30;++i)p.update(guard,0,1.0f/60,&w.collision);
    CHECK(incoming({0,1,2},{0,0,-1},guard)==HitResult::Staggered);CHECK(p.health()<hp);
    p.setStart({},0,&w.collision);PlayerInput evade;evade.roll=true;
    p.update(evade,0,1.0f/60,&w.collision);
    for(unsigned i=0;i<7;++i)p.update({},0,1.0f/60,&w.collision);
    CHECK(p.invulnerable());combat.setPosition(victim,p.position());
    CHECK(incoming(p.position()+Vec3(0,1,-0.6f),{0,0,1},{})==HitResult::Ignored);CHECK(p.health()==hp);
}
#include "test_firebomb.inc"
#include "test_source_actions.inc"
#include "test_visit_combat.inc"
#include "test_combat_commitment.inc"
#include "test_combat_stability.inc"
#include "test_native_resources.inc"
#include "test_guard_native.inc"

int main(int argc,char** argv) {
    if(argc!=2 && argc!=3){std::fprintf(stderr,"usage: ranged_gameplay_tests c0000.dsa\n");return 2;}
    CharacterData c;const auto error=loadCharacter(argv[1],&c);
    CHECK(error==LoadError::None);
    if(error!=LoadError::None){std::fprintf(stderr,"%s: %s\n",argv[1],loadErrorString(error));return 1;}
    // As playerView: c0000 with the straight sword's class pack.
    const CharacterData base=c;const std::string file=argv[1];
    CharacterData sword=loadSibling(file.substr(0,file.find_last_of('/')+1),"wp_a23.dsa");const CharacterData* parts[]={&sword};
    sword_pack=sword;CompositeCharacter view;CHECK(view.build(base,parts,1)==LoadError::None);c=view.view();
    if(argc==3 && !std::strcmp(argv[2],"--critical-defense")) {
        nativeGuardAdmission(c);nativeGuardBreakingDamage(c);nativeGuardBoundaries(c);
        sourceGuardBreak(c);guardImpactFeedback(c);sourceGuardFairness();nativeResourceTests(c);nativeDefensivePressure(c);
        view.reset();freeCharacter(&sword);c=base;freeCharacter(&c);std::printf("critical defense: %u checks, %u failures\n",checks,failures);return failures?1:0;
    }
    const std::string path=argv[1],dir=path.substr(0,path.find_last_of('/')+1);
    base_player=c;bow_pack=loadSibling(dir,"wp_a81.dsa");
    if(!failures){nativeGuardAdmission(c);nativeGuardBreakingDamage(c);nativeGuardBoundaries(c);nativeResourceTests(c);nativeResourceSchedules(c);nativeDefensivePressure(c);commitmentRepro();sourceRollStamina();sourceDebtSchedules();combatSchedules(c);guardImpactFeedback(c);sourceGuardFairness();sourceRolls(c);sourceGuardBreak(c);bufferedCommitment();rollKeepsAttackPress(c);estusCommitment(c);meleeIntervals(c);sourceActions(c);facing();phases(false);phases(true);frameBatches();projectiles();enemyBullets();firebombs();launchers(dir);whips(dir);shieldAndEvade();adjacentTargets();projectileContactBoundaries();contactBatchAcrossChunks();visitCombatPresence();}
    freeCharacter(&bow_pack);view.reset();freeCharacter(&sword);c=base;freeCharacter(&c);std::printf("ranged gameplay: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
