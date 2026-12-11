#include "engine/combat/combat_world.h"
#include "engine/collision/collision_world.h"
#include "gameplay/combat/projectiles.h"
#include "gameplay/character/bow_source_tables.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>
using namespace ds;
using namespace ds::gameplay;

static void receivingRay() {
    CombatWorld c;assert(c.init());
    const int player=c.add({.3f,1.8f,0},{});
    const int far=c.add({.3f,1.8f,1},{0,0,8});
    const int friendly=c.add({.3f,1.8f,0},{0,0,2});
    const int disabled=c.add({.3f,1.8f,1},{0,0,3});c.setEnabled(disabled,false);
    const int near=c.add({.3f,1.8f,1},{0,0,6});
    CombatRayHit h;const Vec3 eye{0,1,0},end{0,1,10};
    assert(c.raycast(player,eye,end,&h)&&h.target==near&&h.part==-1);
    assert(std::fabs(h.point.z-5.7f)<.0001f);
    BodyPart parts[]={{ {0,.5f,7},{0,1.5f,7},.2f },{ {0,.5f,4},{0,1.5f,4},.2f }};
    assert(c.setBodyParts(far,parts,2));
    assert(c.raycast(player,eye,end,&h)&&h.target==far&&h.part==1);
    assert(std::fabs(h.fraction-.38f)<.0001f);
    assert(!c.raycast(player,eye,{0,1,3.7f},&h)); // map-clipped ray stops before body
    assert(!c.raycast(player,eye,{NAN,1,10},&h)&&h.target==-1);
    assert(!c.raycast(player,eye,eye,&h));
    const int swing=c.beginSwing(player);
    assert(c.raycast(player,eye,end,&h));HitEvent events[4];assert(!c.takeHits(events,4));
    const Vec3 contact{0,1,4};
    assert(c.sweepTarget(swing,far,contact,contact,contact,contact,.02f)==1);
    assert(c.raycast(player,eye,end,&h)); // querying does not clear the swing's dedup
    assert(!c.sweepTarget(swing,far,contact,contact,contact,contact,.02f));
    assert(c.takeHits(events,4)==1);
    assert(c.reservePair(c.beginSwing(friendly),far));
    assert(c.raycast(player,eye,end,&h)&&h.target==near);
    c.setEnabled(near,false);assert(!c.raycast(player,eye,end,&h));
    c.setEnabled(near,true);
    assert(c.raycast(player,{0,1,6},end,&h)&&h.target==near&&h.fraction==0);
    c.setEnabled(player,false);assert(!c.raycast(player,eye,end,&h));
    std::puts("HOST receiving ray PASS: nearest capsule/part, team/disabled/pair exclusions, finite input, clipped endpoint, inside origin, unchanged hit queue/dedup");
}

static void capturedArrow(const char* root) {
    // Real coordinates from ordinary HID, tail-contact-3, third arrow. The
    // source body is frozen only in this HOST regression, not in native play.
    const Vec3 eye{21.409075f,-4.409769f,34.981842f};
    const Vec3 muzzle{23.67796f,-4.51127f,34.49779f};
    const Vec3 old_aim{41.150612f,67.287804f,-.380726f};
    BodyPart tail{{31.31162f,12.70169f,34.31419f},{30.83514f,9.53203f,35.26440f},.36669f};
    CollisionData data;CollisionBvh bvh;CollisionWorld world;CollisionQuery query;
    const std::string dir=std::string(root)+"/maps/m10_01_00_00/";
    assert(loadCollision((dir+"collision.dsc").c_str(),&data)==LoadError::None);
    assert(loadCollisionBvh((dir+"collision.bvh").c_str(),data,&bvh)==LoadError::None);
    assert(world.init(&data));CollisionQueryConfig config;config.bvh=&bvh;assert(query.init(&world,config));
    CombatWorld combat;assert(combat.init());
    const int player=combat.add({.3f,1.8f,0},muzzle),dragon=combat.add({.3f,1.8f,1},tail.a);
    assert(combat.setBodyParts(dragon,&tail,1));
    CombatRayHit h;assert(combat.raycast(player,eye,muzzle+old_aim,&h)&&h.target==dragon);
    CollisionHit wall;assert(query.sweepSphere(muzzle,bow_source::kRadius,old_aim*(20/length(old_aim)),{},&wall));
    assert(wall.surface.part==97&&std::fabs(wall.fraction-.585724f)<.00001f);
    assert(!query.sweepSphere(muzzle,bow_source::kRadius,h.point-muzzle,{},&wall));
    ProjectileSpec s;s.speed=bow_source::kSpeed;s.acceleration=bow_source::kAcceleration;
    s.max_speed=bow_source::kMaxSpeed;s.gravity=bow_source::kGravity;s.range=bow_source::kRange;
    s.far_acceleration=bow_source::kFarAcceleration;s.far_gravity=bow_source::kFarGravity;
    s.lifetime=bow_source::kLifetime;s.radius=bow_source::kRadius;s.impact_attack=2000;
    for(bool converge:{false,true}) {
        ProjectilePool pool;assert(pool.spawn(combat,player,muzzle,converge?h.point-muzzle:old_aim,s));
        unsigned delivered=0;HitEvent events[32];
        for(unsigned frame=0;frame<180;++frame) {
            pool.update(combat,query,1.f/60);
            const auto n=pool.filterHits(events,combat.takeHits(events,32));delivered+=n;
            for(unsigned i=0;i<n;++i)assert(events[i].target==dragon&&events[i].part==0);
        }
        assert(delivered==(converge?1u:0u));assert(pool.worldHits()==(converge?0u:1u));
        // The world stop is a break source for props: part, row, point and heading of the shot.
        WorldImpact impacts[ProjectilePool::kImpactCapacity];
        const uint32_t taken=pool.takeWorldImpacts(impacts,ProjectilePool::kImpactCapacity);
        assert(taken==(converge?0u:1u));
        if(!converge) {
            assert(impacts[0].part==97 && impacts[0].atk_param==2000 && impacts[0].attacker==player);
            assert(impacts[0].blast_radius==0 && length(impacts[0].point-wall.point)<.01f);
            assert(dot(impacts[0].direction,old_aim)>0 && std::fabs(length(impacts[0].direction)-1)<.001f);
        }
        assert(pool.takeWorldImpacts(impacts,ProjectilePool::kImpactCapacity)==0); // drained
        pool.reset(combat);
    }
    // Fixed ring: capacity 16, overflow drops the oldest and counts it, no allocation; the row falls back
    // to source_attack, and an NPC owner is marked as such.
    {
        ProjectilePool pool;ProjectileSpec npc=s;npc.source_attack=25000;npc.impact_attack=0;
        combat.setEnabled(player,false); // the muzzle stands inside the player body: no contact for this ring test
        const int other=dragon;
        WorldImpact impacts[ProjectilePool::kImpactCapacity+4];
        for(unsigned i=0;i<ProjectilePool::kImpactCapacity+3;++i) {
            npc.source_attack=25000+i; // tags the shot so the order of the survivors is checkable
            assert(pool.spawn(combat,other,muzzle,old_aim,npc));
            for(unsigned f=0;f<180 && pool.activeCount();++f)pool.update(combat,query,1.f/60);
        }
        assert(pool.worldHits()==ProjectilePool::kImpactCapacity+3);
        assert(pool.droppedImpacts()==3);
        assert(pool.takeWorldImpacts(impacts,2)==2 && impacts[0].atk_param==25003 && impacts[1].atk_param==25004 && impacts[0].attacker==other);
        assert(pool.takeWorldImpacts(impacts,ProjectilePool::kImpactCapacity+4)==ProjectilePool::kImpactCapacity-2);
        assert(impacts[0].atk_param==25005 && impacts[ProjectilePool::kImpactCapacity-3].atk_param==25000+ProjectilePool::kImpactCapacity+2);
        assert(pool.takeWorldImpacts(impacts,4)==0 && !pool.takeWorldImpacts(nullptr,4));
        pool.reset(combat);
    }
    query.shutdown();world.shutdown();freeCollisionBvh(&bvh);freeCollision(&data);
    std::puts("HOST recorded arrow PASS: world-only aim hits h1112B1; visible body convergence reaches one actual projectile contact, existing map collision retained");
}
int main(int argc,char** argv) {assert(argc==2);receivingRay();capturedArrow(argv[1]);}
