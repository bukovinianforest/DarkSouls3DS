#include "gameplay/combat/contact_policy.h"
#include "gameplay/combat/npc_guard.h"
#include "gameplay/ai/hollow_ai.h"
#include "gameplay/character/character_controller.h"
#include "engine/combat/combat_world.h"
#include "engine/collision/collision_world.h"
#include "engine/collision/collision_query.h"
#include "engine/assets/scene_file.h"
#include <cstdio>
#include <vector>
#include <limits>

using namespace ds;
using namespace ds::gameplay;
static unsigned checks=0,failures=0;
#define CHECK(x) do{++checks;if(!(x)){++failures;std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);}}while(0)

// Actual engine triangles and both public collision adapters. Part 1 represents
// an ordinary door; it switches through the same API as DoorSystem, not a mock ray.
struct World {
    std::vector<float> vertices;
    std::vector<dsf::CollTriangle> triangles;
    std::vector<uint32_t> indices;
    uint32_t offsets[2]{};
    dsf::CollisionInfo info{};dsf::CollPart parts[2]{};CollisionData data;
    CollisionWorld engine;CollisionQuery query;StaticWorldCollision legacy;EngineWorldCollision api;
    void quad(Vec3 a,Vec3 b,Vec3 c,Vec3 d,uint16_t part) {
        const auto n=uint32_t(vertices.size()/3);
        for(Vec3 v:{a,b,c,d}){vertices.push_back(v.x);vertices.push_back(v.y);vertices.push_back(v.z);}
        triangles.push_back({{n,n+1,n+2},part,0,1});triangles.push_back({{n,n+2,n+3},part,0,1});
    }
    World() {
        quad({-8,0,-8},{-8,0,8},{8,0,8},{8,0,-8},0);
        quad({-2,0,0},{2,0,0},{2,3,0},{-2,3,0},1);
        for(uint32_t i=0;i<triangles.size();++i)indices.push_back(i);
        offsets[1]=uint32_t(indices.size());info.grid_origin[0]=info.grid_origin[1]=-10;
        info.grid_cell=20;info.grid_nx=info.grid_nz=1;
        parts[1].flags=dsf::kCollPartObject|dsf::kCollPartDoor;
        data.info=&info;data.vertices=vertices.data();data.vertex_count=uint32_t(vertices.size()/3);
        data.triangles=triangles.data();data.triangle_count=uint32_t(triangles.size());
        data.grid_indices=indices.data();data.grid_index_count=uint32_t(indices.size());data.grid_offsets=offsets;
        data.parts=parts;data.part_count=2;
        CHECK(engine.init(&data));CHECK(query.init(&engine));CHECK(legacy.bind(&engine));CHECK(api.bind(&query));
    }
    ~World(){query.shutdown();engine.shutdown();}
};

static void worldContacts() {
    World world;SurfaceHit wall;
    const auto original=world.vertices;
    for(const WorldCollision* w:{static_cast<WorldCollision*>(&world.legacy),static_cast<WorldCollision*>(&world.api)}) {
        for(float sign:{-1.f,1.f}) {
            CHECK(meleeContact(*w,{0,1.2f,sign},{0,1,-sign},&wall)==MeleeContactResult::Occluded);
            CHECK(wall.part==1&&std::fabs(wall.point.z)<1e-5f&&std::fabs(wall.normal.z)>.99f);
        }
        CHECK(meleeContact(*w,{3,1.2f,-1},{3,1,1})==MeleeContactResult::Clear); // open passage
        CHECK(meleeContact(*w,{0,1.2f,-2},{0,.3f,-1})==MeleeContactResult::Clear); // slanted blade above floor
        CHECK(meleeContact(*w,{0,4,-1},{0,4,1})==MeleeContactResult::Clear); // genuinely above obstruction
        CHECK(meleeContact(*w,{1,1,-1},{1,1,-1})==MeleeContactResult::Clear);
        // A small boss is stopped by the wall, a giant reaches over it.
        CHECK(bossContact(*w,{0,-3,-1},3,{0,4,1})==MeleeContactResult::Occluded);
        CHECK(bossContact(*w,{0,-3,-1},40,{0,4,1})==MeleeContactResult::Clear);
        CHECK(bossContact(*w,{0,-3,-1},7,{0,1,1})==MeleeContactResult::Occluded);
        CHECK(bossContact(*w,{0,-3,-1},40,{0,1,1})==MeleeContactResult::Clear);  // from its middle, 17 m up
        CHECK(world.engine.setPartEnabled(1,false));
        CHECK(meleeContact(*w,{0,1.2f,-1},{0,1,1})==MeleeContactResult::Clear);
        CHECK(meleeContact(*w,{0,1,0},{0,-1,0})==MeleeContactResult::Occluded); // permanent floor still solid
        CHECK(world.engine.setPartEnabled(1,true));
        CHECK(world.vertices==original);
        CHECK(meleeContact(*w,{0,1.2f,-1},{0,1,1})==MeleeContactResult::Occluded);
    }
    StaticWorldCollision absent;
    CHECK(meleeContact(absent,{},{})==MeleeContactResult::Invalid);
    for(float bad:{NAN,INFINITY,-INFINITY}) {
        CHECK(meleeContact(world.api,{bad,1,0},{0,1,1})==MeleeContactResult::Invalid);
        CHECK(meleeContact(world.api,{0,1,0},{0,bad,1})==MeleeContactResult::Invalid);
    }
    const float huge=std::numeric_limits<float>::max();
    CHECK(meleeContact(world.api,{huge,0,0},{-huge,0,0})==MeleeContactResult::Invalid);
}

static void realSweeps() {
    World world;CombatWorld combat;CHECK(combat.init(4));
    const Vec3 a(0,0,-.75f),b(0,0,.75f);
    CombatantDesc desc;desc.team=0;const int player=combat.add(desc,a);
    desc.team=1;const int npc=combat.add(desc,b);CHECK(player>=0&&npc>=0);
    CharacterController actor;actor.setStart(a,0,&world.api);
    unsigned raw=0,denied=0,applied=0;
    for(bool closed:{true,false,true}) {
        CHECK(world.engine.setPartEnabled(1,closed));
        const int swing=combat.beginSwing(npc);const Vec3 low=a+Vec3(0,.5f,0),high=a+Vec3(0,1.4f,0);
        CHECK(combat.sweep(swing,low,high,low,high,.1f)==1);
        HitEvent hit[4];CHECK(combat.takeHits(hit,4)==1);++raw;
        CHECK(hit[0].target==player&&hit[0].attacker==npc);
        const auto result=meleeContact(world.api,b+Vec3(0,1.2f,0),hit[0].point);
        CHECK(result==(closed?MeleeContactResult::Occluded:MeleeContactResult::Clear));
        const float before=actor.health();
        if(result==MeleeContactResult::Clear) {
            HitInfo info;info.damage=10;info.from=b;
            CHECK(actor.hit(info)==HitResult::Staggered);++applied;
        } else ++denied;
        CHECK(actor.health()==before-(closed?0:10));
        CHECK(combat.sweep(swing,low,high,low,high,.1f)==0); // no duplicate delivery
        combat.endSwing(swing);
        // Reverse direction: the player's real blade also reports a raw capsule contact.
        const int reverse=combat.beginSwing(player);
        const Vec3 l=b+Vec3(0,.5f,0),h=b+Vec3(0,1.4f,0);
        CHECK(combat.sweep(reverse,l,h,l,h,.1f)==1&&combat.takeHits(hit,4)==1);
        CHECK(meleeContact(world.api,a+Vec3(0,1.2f,0),hit[0].point)==result);
        combat.endSwing(reverse);
    }
    CHECK(raw==3&&denied==2&&applied==1&&actor.health()==90);
    std::printf("Real sweeps: raw=%u, world-blocked=%u, applied=%u; HP=%.0f\n",raw,denied,applied,actor.health());
}

static void interruptedBatch() {
    CombatWorld combat;CHECK(combat.init(3));
    const int player=combat.add({.35f,1.7f,0},{}),npc=combat.add({.35f,1.7f,1},{});
    const int swing=combat.beginSwing(npc);
    CHECK(combat.sweep(swing,{0,.3f,0},{0,1.2f,0},{0,.3f,0},{0,1.2f,0},.1f)==1);
    combat.endSwing(swing); // same-frame stagger/death does NOT erase queued hits
    HitEvent event;CHECK(combat.takeHits(&event,1)==1 && event.target==player);
    CHECK(liveMeleeOwner(true,69,false)); // natural TAE end remains eligible
    CHECK(!liveMeleeOwner(true,69,true)); // stagger rejects the queued contact
    CHECK(!liveMeleeOwner(true,0,false));CHECK(!liveMeleeOwner(false,69,false));
    CHECK(!liveMeleeOwner(true,NAN,false));
}

static void damageEvents() {
    NpcGuard guard;guard.reset(combat_source::npcVariant(1810113));guard.update(true,false,1);
    CHECK(guard.active());float chip=20;bool broken=false;
    CHECK(guard.hit(1,false,1,&chip,&broken)&&!broken&&chip>0&&chip<20);
    CHECK(hollowHitEvents(100,100-chip,true)==(HollowDamaged|HollowSuccessGuard));
    CHECK(hollowHitEvents(100,100,true)==HollowSuccessGuard);
    CHECK(hollowHitEvents(100,100)==0&&hollowHitEvents(100,95)==HollowDamaged);
    CHECK(hollowHitEvents(0,0)==0&&hollowHitEvents(90,100,true)==0);
    CHECK(hollowHitEvents(NAN,90,true)==0&&hollowHitEvents(100,INFINITY)==0&&hollowHitEvents(100,-1)==0);
    struct Probe {uint32_t mask=0,damage=0;bool replace=false;} probe;
    HollowAiSettings s;s.reaction_delay=0;s.melee=HollowMeleePolicy::Sword;s.source_context=&probe;
    s.source_interrupt=[](void* p,const HollowAiInput&,uint32_t mask,HollowMeleePlan& out,bool& handled) {
        auto& q=*static_cast<Probe*>(p);q.mask=mask;q.damage+=bool(mask&HollowDamaged);handled=q.replace&&(mask&HollowDamaged);
        if(handled){out={};out.tactic=HollowTactic::Leave;out.duration=1;out.reach=3;}
        return true;
    };
    HollowAiController ai;CHECK(ai.init(s));
    HollowAiInput in;in.dt=1.f/30;in.player=Vec3(0,0,1);in.line_of_sight=true;in.damage_events_valid=true;
    for(int i=0;i<6;++i)ai.update(in);
    in.combat_events=hollowHitEvents(100,100-chip,true);auto out=ai.update(in);
    CHECK(probe.mask==(HollowDamaged|HollowSuccessGuard)&&probe.damage==1);
    CHECK(out.state!=HollowAiState::Stagger); // HP loss does not fabricate a reaction clip
    in.combat_events=0;ai.update(in);CHECK(probe.mask==0&&probe.damage==1);
    // A separate actual hit during a reaction is latched until the action can respond.
    in.staggered=true;in.combat_events=HollowDamaged;ai.update(in);
    in.combat_events=0;for(int i=0;i<10;++i)ai.update(in);CHECK(probe.damage==1);
    in.staggered=false;ai.update(in);CHECK(probe.damage==2&&probe.mask==HollowDamaged);
    ai.update(in);CHECK(probe.mask==0&&probe.damage==2);
    // A zero-HP-loss reaction (e.g. guard break) does not manufacture Damaged in the
    // authoritative gameplay path. Legacy callers keep the old stagger inference.
    in.staggered=true;ai.update(in);in.staggered=false;ai.update(in);CHECK(probe.damage==2);
    in.damage_events_valid=false;in.staggered=true;ai.update(in);in.staggered=false;ai.update(in);
    CHECK(probe.damage==3);
    // A handled source response replaces the action through the existing owner.
    in.damage_events_valid=true;in.combat_events=HollowDamaged;probe.replace=true;out=ai.update(in);
    CHECK(out.cancel_attack&&out.state==HollowAiState::Tactic&&out.move&&!out.may_attack);
    in.combat_events=0;probe.replace=false;in.staggered=true;in.combat_events=HollowDamaged;ai.update(in);
    const unsigned before=probe.damage;ai.reset({});in.staggered=false;in.combat_events=0;
    for(int i=0;i<6;++i)ai.update(in);
    CHECK(probe.damage==before);
    in.dead=true;in.combat_events=HollowDamaged;out=ai.update(in);CHECK(out.state==HollowAiState::Dead&&probe.damage==before);
}

int main() {
    worldContacts();realSweeps();interruptedBatch();damageEvents();
    std::printf("Combat contact / AI damage: %u checks, %u failures\n",checks,failures);
    return failures?1:0;
}
