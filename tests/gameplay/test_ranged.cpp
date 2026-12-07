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
#include "engine/anim/character.h"
#include "engine/collision/collision_world.h"
#include "engine/combat/character_volumes.h"
#include "gameplay/progression/player_source_tables.h"
#include <cmath>
#include <cstdio>
#include <limits>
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
static bool makeClips(const CharacterData& c,CharacterController::ActionClip* clips) {
    const uint32_t ids[]={bow_source::kDraw,bow_source::kHold,bow_source::kFire,bow_source::kWeakFire,bow_source::kEmpty};
    for(unsigned i=0;i<5;++i) {
        const int index=clipIndex(c,ids[i]);if(index<0)return false;
        auto& clip=clips[i];clip.clip_id=ids[i];clip.duration=c.anims[index].duration;
        if((i==2 || i==3) && !sourceActionWindows(c,unsigned(index),&clip))return false;
        Vec3 motion;
        if(rootMotionDelta(c,index,0,clip.duration,&motion) && std::fabs(motion.z)>0.05f) {
            clip.count=CharacterController::ActionClip::kMaxSamples;
            for(int k=0;k<clip.count;++k) {
                rootMotionDelta(c,index,0,clip.duration*k/(clip.count-1),&motion);clip.distance[k]=motion.z;
            }
        }
    }
    return true;
}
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
static void facing(const CharacterController::ActionClip* clips) {
    World w;auto s=inventory();CharacterController p;p.setStart({},0,&w.collision);
    BowUse bow;CHECK(bow.configure(clips,true));enterHold(bow,p,s,w);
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
static void phases(const CharacterController::ActionClip* clips,bool weak) {
    World w;auto s=inventory();CharacterController p;p.setStart({},0,&w.collision);
    BowUse bow;CHECK(bow.configure(clips,weak));enterHold(bow,p,s,w);
    const float stamina=p.stamina();tick(bow,p,s,w,false);
    CHECK(bow.phase()==BowUse::Phase::Fire);
    CHECK(p.actionClipId()==(weak?bow_source::kWeakFire:bow_source::kFire));
    CHECK(std::fabs(p.stamina()-(stamina-bow_source::kStamina))<0.0001f);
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
    CHECK(bow.begin(p,s,0));CHECK(bow.phase()==BowUse::Phase::Empty && p.actionClipId()==bow_source::kEmpty);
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
static void frameBatches(const CharacterController::ActionClip* clips) {
    // Production advances up to four controller ticks, then emits once per rendered
    // frame. A short press during draw must neither vanish nor fire more than once.
    for(unsigned batch:{1u,2u,4u})for(bool weak:{false,true}) {
        World w;auto s=inventory(1);CharacterController p;p.setStart({},0,&w.collision);
        BowUse bow;CHECK(bow.configure(clips,weak));CHECK(bow.begin(p,s,0));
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
    ProjectileSpec s;s.speed=bow_source::kSpeed;s.acceleration=bow_source::kAcceleration;s.max_speed=bow_source::kMaxSpeed;
    s.gravity=bow_source::kGravity;s.range=bow_source::kRange;s.far_acceleration=bow_source::kFarAcceleration;
    s.far_gravity=bow_source::kFarGravity;s.lifetime=bow_source::kLifetime;s.radius=bow_source::kRadius;
    s.damage=s.source_physical=a.source_physical;s.legacy_damage=a.source_physical*kPlayerPhysicalScale;
    s.stamina_damage=a.stamina_damage;s.attribute=a.attribute;s.unblockable=a.unblockable;s.source_bullet=bow_source::kBullet;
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
    for(unsigned i=0;i<3;++i)CHECK(pool.spawn(combat,shooter,{0,1,0},{1,0,0},spec));
    CHECK(!pool.spawn(combat,shooter,{0,1,0},{1,0,0},spec));
    pool.reset(combat);CHECK(pool.activeCount()==0);
    CHECK(!pool.spawn(combat,shooter,{NAN,1,0},{0,0,-1},spec));
    CHECK(!pool.spawn(combat,shooter,{0,1,0},{0,0,0},spec));
    auto bad=spec;bad.lifetime=std::numeric_limits<float>::infinity();
    CHECK(!pool.spawn(combat,shooter,{0,1,0},{0,0,-1},bad));
}
static void sourcePose(const CharacterData& c) {
    int dummy=-1;for(uint32_t i=0;i<c.dummy_count;++i)if(c.dummies[i].ref_id==bow_source::kMuzzle)dummy=int(i);
    CHECK(dummy>=0);if(dummy<0)return;
    std::vector<Mat34> model(c.bone_count),skin(c.bone_count);
    for(uint32_t id:{bow_source::kDraw,bow_source::kHold,bow_source::kFire,bow_source::kWeakFire}) {
        const int index=clipIndex(c,id);CHECK(index>=0);if(index<0)continue;
        for(float fraction:{0.0f,0.5f,1.0f}) {
            evaluatePose(c,index,c.anims[index].duration*fraction,model.data(),skin.data());
            Vec3 p;const PoseSource pose{nullptr,{},model.data()};
            const Mat34 identity{{{1,0,0,0},{0,1,0,0},{0,0,1,0}}};
            CHECK(dummyWorldPosition(c,dummy,pose,identity,&p));
            CHECK(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z));
            CHECK(length(p)<3);
        }
    }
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
    if(argc==3 && !std::strcmp(argv[2],"--critical-defense")) {
        nativeGuardAdmission(c);nativeGuardBreakingDamage(c);nativeGuardBoundaries(c);
        sourceGuardBreak(c);guardImpactFeedback(c);sourceGuardFairness();nativeResourceTests(c);nativeDefensivePressure(c);
        freeCharacter(&c);std::printf("critical defense: %u checks, %u failures\n",checks,failures);return failures?1:0;
    }
    CharacterController::ActionClip clips[5];CHECK(makeClips(c,clips));
    if(!failures){nativeGuardAdmission(c);nativeGuardBreakingDamage(c);nativeGuardBoundaries(c);nativeResourceTests(c);nativeResourceSchedules(c);nativeDefensivePressure(c);commitmentRepro();sourceRollStamina();sourceDebtSchedules();combatSchedules(c);guardImpactFeedback(c);sourceGuardFairness();sourceRolls(c);sourceGuardBreak(c);bufferedCommitment();estusCommitment(c);meleeIntervals(c);sourceActions(c);facing(clips);phases(clips,false);phases(clips,true);frameBatches(clips);projectiles();firebombs();sourcePose(c);shieldAndEvade();adjacentTargets();projectileContactBoundaries();contactBatchAcrossChunks();visitCombatPresence();}
    freeCharacter(&c);std::printf("ranged gameplay: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
