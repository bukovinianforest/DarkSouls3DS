#include "engine/combat/combat_world.h"
#include "engine/collision/collision_world.h"
#include "gameplay/combat/projectiles.h"
#include "gameplay/core/player_collision_layers.h"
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
    const auto& arrow=*bow_source::ammo(bow_source::kAmmo);
    CollisionHit wall;assert(query.sweepSphere(muzzle,arrow.radius,old_aim*(20/length(old_aim)),{},&wall));
    assert(wall.surface.part==97&&std::fabs(wall.fraction-.585724f)<.00001f);
    assert(!query.sweepSphere(muzzle,arrow.radius,h.point-muzzle,{},&wall));
    ProjectileSpec s;s.speed=arrow.speed;s.acceleration=arrow.acceleration;
    s.max_speed=arrow.max_speed;s.gravity=arrow.gravity;s.range=arrow.range;
    s.far_acceleration=arrow.far_acceleration;s.far_gravity=arrow.far_gravity;
    s.lifetime=arrow.lifetime;s.radius=arrow.radius;s.impact_attack=2000;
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
// Enemy bullets without speed (Bullet 23702, 52805) and pools that lie for half a minute (Quelaag's lava 52803).
static void stillAndLying() {
    float vertices[]={-30,0,-30, -30,0,30, 30,0,30, 30,0,-30};
    dsf::CollTriangle triangles[]={{{0,1,2},0,0,1},{{0,2,3},0,0,1}};
    uint32_t indices[]={0,1},offsets[]={0,2};
    dsf::CollisionInfo info{};info.grid_origin[0]=info.grid_origin[1]=-35;info.grid_cell=70;info.grid_nx=info.grid_nz=1;
    CollisionData data;data.info=&info;data.vertices=vertices;data.vertex_count=4;data.triangles=triangles;data.triangle_count=2;
    data.grid_indices=indices;data.grid_index_count=2;data.grid_offsets=offsets;
    CollisionWorld world;CollisionQuery query;assert(world.init(&data));assert(query.init(&world));
    CombatWorld combat;assert(combat.init());
    const int boss=combat.add({1,2,1},{0,0,0}),other=combat.add({1,2,1},{0,0,20}),player=combat.add({.3f,1.8f,0},{3,0,0});
    const float dt=1.f/30;
    HitEvent events[ProjectilePool::kHitBatchCapacity];
    const auto run=[&](ProjectilePool& pool,float seconds) {
        unsigned struck=0;
        for(float t=0;t<seconds;t+=dt) {
            pool.update(combat,query,dt);
            const auto n=pool.filterHits(events,combat.takeHits(events,ProjectilePool::kHitBatchCapacity));
            for(uint32_t i=0;i<n;++i){assert(events[i].target==player);++struck;}
        }
        return struck;
    };
    ProjectilePool pool;
    ProjectileSpec burst;burst.lifetime=1;burst.radius=20;burst.source_bullet=23702;burst.source_attack=4;burst.own_attacks=burst.penetrate=true;
    assert(pool.spawn(combat,boss,{0,1,0},{0,0,1},burst));
    assert(pool.shots()[0].position.z==0);
    assert(run(pool,.9f)==1 && pool.activeCount()==1 && length(pool.shots()[0].position-Vec3(0,1,0))==0); // stays, strikes once
    assert(run(pool,.2f)==0 && !pool.activeCount());
    // The lava: a dropped bullet opens a pool that lies for 30 s and burns whoever stands in it once.
    ProjectileSpec lava;lava.lifetime=5;lava.radius=.2f;lava.speed=1;lava.max_speed=30;lava.gravity=30;
    lava.source_bullet=52800;lava.source_attack=52800;lava.own_attacks=lava.penetrate=true;
    lava.hit_bullet=52803;lava.blast_attack=52802;lava.blast_radius=1.7f;lava.blast_max_radius=3.6f;lava.blast_spread=16.5f;lava.blast_lifetime=30;
    combat.setPosition(player,{0,0,3});
    const auto drop=[&](int attacker,Vec3 at){return pool.spawn(combat,attacker,at,{0,-1,0},lava);};
    assert(drop(boss,{0,1,0}));
    assert(run(pool,3)==0 && pool.shots()[0].pool()); // 1.7 m and growing: the player is 3 m away
    assert(run(pool,20)==1 && run(pool,5)==0 && pool.shots()[0].pool()); // reached once
    assert(run(pool,3)==0 && !pool.activeCount()); // dried up
    // As many pools as may lie at once. A bullet beside them takes none away; one pool more dries up the oldest, whoever left it.
    combat.setPosition(player,{25,0,25});
    assert(drop(other,{0,1,20}));run(pool,1);
    for(unsigned i=1;i<ProjectilePool::kLying;++i){assert(drop(boss,{float(i)*2-16,1,-10}));run(pool,1);}
    const auto pools=[&](int whose){unsigned n=0;for(unsigned i=0;i<ProjectilePool::kCapacity;++i)n+=pool.shots()[i].pool() && pool.shots()[i].attacker==whose;return n;};
    assert(pool.activeCount()==ProjectilePool::kLying && pools(other)==1);
    ProjectileSpec blast;blast.lifetime=.15f;blast.radius=.1f;blast.source_bullet=52805;blast.source_attack=52803;blast.own_attacks=true;
    blast.hit_bullet=52806;blast.blast_attack=52803;blast.blast_radius=4;blast.blast_max_radius=10;blast.blast_spread=.5f;blast.blast_lifetime=1;
    blast.blast_on_expiry=true;
    assert(pool.spawn(combat,boss,{0,1,0},{0,0,1},blast) && pool.activeCount()==ProjectilePool::kLying+1);
    combat.setPosition(player,{8,0,0});
    assert(run(pool,1.5f)==1); // the explosion runs beside the pools and reaches 8 m
    assert(pools(boss)==ProjectilePool::kLying-1 && pools(other)==1);
    assert(drop(boss,{0,1,12}));run(pool,1);
    assert(pools(boss)==ProjectilePool::kLying && !pools(other) && !pool.rejected());
    // Without a pool to give up, one flying bullet too many is refused.
    pool.reset(combat);
    ProjectileSpec dart=lava;dart.hit_bullet=0;dart.gravity=0;
    for(unsigned i=0;i<ProjectilePool::kCapacity;++i)assert(pool.spawn(combat,boss,{0,5,0},{0,0,1},dart));
    assert(!pool.spawn(combat,boss,{0,5,0},{0,0,1},dart) && pool.rejected()==1);
    pool.reset(combat);query.shutdown();world.shutdown();
    std::puts("HOST still and lying bullets PASS: no speed, 20 m sphere, 30 s pool strikes once, the oldest pool makes room");
}
// The lava of a witch whose lair is a slope: it falls through a zone plane, stops at a film of water and lies along the floor.
static void poolOnSlope() {
    constexpr float kRise=.4f;
    float vertices[]={-30,-30*kRise,-30, -30,-30*kRise,30, 30,30*kRise,30, 30,30*kRise,-30, -30,2,-30, -30,2,30, 30,2,30, 30,2,-30};
    dsf::CollTriangle triangles[]={{{0,1,2},0,0,1},{{0,2,3},0,0,1},{{4,5,6},1,0,1},{{4,6,7},1,0,1}};
    uint32_t indices[]={0,1,2,3},offsets[]={0,4};
    dsf::CollisionInfo info{};info.grid_origin[0]=info.grid_origin[1]=-35;info.grid_cell=70;info.grid_nx=info.grid_nz=1;
    dsf::CollPart parts[2]={};
    CollisionData data;data.info=&info;data.vertices=vertices;data.vertex_count=8;data.triangles=triangles;data.triangle_count=4;
    data.grid_indices=indices;data.grid_index_count=4;data.grid_offsets=offsets;data.parts=parts;data.part_count=2;
    uint8_t loaded=1;data.data=&loaded;
    CollisionWorld world;CollisionQuery query;assert(world.init(&data));assert(query.init(&world));
    CombatWorld combat;assert(combat.init());const int boss=combat.add({1,2,1},{0,0,-25});
    ProjectileSpec lava;lava.lifetime=5;lava.radius=.2f;lava.speed=1;lava.max_speed=30;lava.gravity=30;lava.own_attacks=lava.penetrate=true;
    lava.source_bullet=lava.source_attack=52800;lava.range=20;
    lava.hit_bullet=52803;lava.blast_attack=52802;lava.blast_radius=1.7f;lava.blast_max_radius=3.6f;lava.blast_spread=16.5f;lava.blast_lifetime=30;
    const auto lands=[&](unsigned filter,bool layers) {
        parts[1].flags=dsf::kCollPartSourceFilter|filter<<dsf::kCollPartFilterShift;
        PlayerCollisionLayers bound;assert(bound.bindSourceFilters(&data));
        ProjectilePool pool;CollisionFilter bullets;
        if(layers){bullets.accept=PlayerCollisionLayers::acceptBullet;bullets.user=&bound;}
        pool.setMapFilter(bullets);
        assert(pool.spawn(combat,boss,{0,4,0},{0,-1,0},lava));
        for(int i=0;i<60;++i)pool.update(combat,query,1.f/30);
        const auto shot=pool.shots()[0];assert(shot.pool());pool.reset(combat);
        assert(!layers || pool.mapFilter().accept==PlayerCollisionLayers::acceptBullet); // a rest keeps the filter
        return shot;
    };
    const auto slope=lands(13,true);
    const Vec3 up=normalize(Vec3(-kRise,1,0));
    assert(std::fabs(slope.ground.y)<.01f && length(slope.slope-up)<.001f && slope.position.y<.4f);
    assert(lands(13,false).ground.y>1.9f);                       // without the layers the zone plane holds it
    for(unsigned filter:{8u,9u,10u})assert(lands(filter,true).ground.y>1.9f);
    for(unsigned filter:{11u,12u,15u,17u,18u,19u,20u,21u,22u,23u})assert(lands(filter,true).ground.y<.1f);
    query.shutdown();world.shutdown();
    std::puts("HOST pool on a slope PASS: through planes of zones and characters, onto map and water, along the floor's normal");
}
int main(int argc,char** argv) {assert(argc==2);receivingRay();stillAndLying();poolOnSlope();capturedArrow(argv[1]);}
