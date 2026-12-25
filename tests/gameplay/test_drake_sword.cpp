// Drake Sword (EquipParamWeapon 211000): source tables, two-handed heavy selection, resident
// SpEffect 6810, c0000 dummy 1 in the a58_4300 slam pose, and the Bullet 1000..1015 chain
// on real Hellkite-bridge collision. Argument: a bundle with the Drake Sword player model.
#include "gameplay/combat/equipment_combat.h"
#include "gameplay/combat/player_melee.h"
#include "gameplay/combat/projectiles.h"
#include "engine/anim/character.h"
#include "engine/collision/collision_world.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
using namespace ds;
using namespace ds::gameplay;

static constexpr uint32_t kDrake=211000,kBroadsword=202000;

static void sourceTables() {
    const auto* w=supportedEquipment(kDrake);
    assert(w && !w->left && w->model==291 && w->display_bit==53 && w->motion==23 && w->special==58);
    assert(w->physical==200 && w->strength_scaling==0 && w->dexterity_scaling==0 && w->required_strength==16);
    for(unsigned i=0;i<7;++i)assert(w->resident_defense[i]==(i==4 || i==5 ? 15.f : 0.f));
    for(float d:supportedEquipment(kBroadsword)->resident_defense)assert(d==0);
    // Two-handed heavy: a58_4300; its continuations 4301/4310 fully import it.
    assert(equippedKnightAttackClip(kDrake,true,0,false,true)==584300);
    assert(equippedKnightAttackClip(kDrake,true,584300,true,true)==584300);
    assert(equippedKnightAttackClip(kDrake,false,584300,true,true)==234001);
    assert(equippedKnightAttackClip(kDrake,true,0,false,false)==533300);
    assert(equippedKnightAttackClip(kDrake,false,0,false,false)==233000);
    // The existing a23 chain is unchanged.
    assert(equippedKnightAttackClip(kBroadsword,true,234300,true,true)==234310);
    assert(equippedKnightAttackClip(kBroadsword,false,234300,true,true)==234001);
    assert(equippedKnightAttackClip(kBroadsword,true,234000,true,true)==234301);
    assert(equippedKnightAttackClip(kBroadsword,false,234310,true,true)==234002);
    for(uint32_t clip:{4300u,4301u,4310u}) {
        unsigned rows=0;
        for(const auto& b:combat_source::kPlayerBullets)if(b.weapon==kDrake && b.logical_clip==clip) {
            ++rows;assert(b.clip==584300 && b.dummy==1 && b.judge==800 && b.bullet==1000 && b.attack==2305800);
            assert(std::fabs(b.time-1.2333333f)<1e-5f && b.link_count==16 && b.physical_correction==135);
        }
        assert(rows==1);
    }
    assert(!playerBullet(kBroadsword,234300) && !playerBullet(kDrake,533300));
    const auto* first=&combat_source::kBulletLinks[playerBullet(kDrake,584300)->link_first];
    assert(first[0].id==1000 && first[0].speed==30 && first[0].elevation==-30 && !first[0].penetrate);
    for(unsigned i=1;i<16;++i)assert(first[i].id==1000+i && first[i].speed==33 && first[i].elevation==-40 && first[i].penetrate);
    const CharacterStats knight;
    const auto slam=equippedKnightAttack(kDrake,584300,knight,true),beam=equippedKnightBullet(kDrake,584300,knight,true);
    const auto one=equippedKnightAttack(kDrake,533300,knight,false);
    assert(slam.supported && beam.supported && one.supported && !equippedKnightBullet(kDrake,584300,knight,false).supported);
    // Knight STR 11: 16 two-handed meets the requirement; one-handed is under it.
    assert(std::fabs(slam.source_physical-180)<1e-3f && std::fabs(beam.source_physical-270)<1e-3f);
    assert(beam.attack==2305800 && beam.damage_level==7 && std::fabs(beam.poise_damage-30)<1e-4f);
    assert(one.source_physical<200*1.15f);
    ProgressionState p;assert(p.initializeKnightEquipment());
    CombatSettings broad,drake;
    assert(p.add(inventoryKey(ItemKind::Weapon,kDrake),1));
    applyKnightArmor(p,&broad);
    assert(p.equip(EquipmentSlot::RightHand1,kDrake) && p.weapon()==kDrake);
    applyKnightArmor(p,&drake);
    for(unsigned i=0;i<7;++i)assert(drake.source_defense[i]==broad.source_defense[i]+(i==4 || i==5 ? 15.f : 0.f));
    std::printf("HOST Drake tables PASS: bit53 model291 a58_4300 chain, beam AR=%.2f slam AR=%.2f one-hand R2 AR=%.2f, "
                "defense magic %.2f->%.2f fire %.2f->%.2f\n",beam.source_physical,slam.source_physical,one.source_physical,
                broad.source_defense[4],drake.source_defense[4],broad.source_defense[5],drake.source_defense[5]);
}

static void playerModel(const std::string& bundle,Vec3* out_origin) {
    CharacterData c;
    assert(loadCharacter((bundle+"/maps/m10_01_00_00/chars/c0000/c0000.dsa").c_str(),&c)==LoadError::None);
    int dummy=-1,anim=-1,blade=-1;
    for(uint32_t i=0;i<c.dummy_count;++i)if(c.dummies[i].ref_id==1)dummy=int(i);
    // Since the weapon classes the clip is in the pack of the class (motion group 23); the runtime reads both through one view.
    CharacterData pack;assert(loadCharacter((bundle+"/maps/m10_01_00_00/chars/c0000/wp_a23.dsa").c_str(),&pack)==LoadError::None);
    assert(pack.bone_count==c.bone_count);for(uint32_t i=0;i<c.bone_count;++i)assert(!std::strcmp(pack.bones[i].name,c.bones[i].name));
    CharacterData view=pack;view.dummies=c.dummies;view.dummy_count=c.dummy_count;
    for(uint32_t i=0;i<pack.anim_count;++i)if(pack.anims[i].id==584300)anim=int(i);
    for(uint32_t i=0;i<c.hit_volume_count;++i)if(!std::strcmp(c.hit_volumes[i].name,"WP_A_0291"))blade=int(i);
    // Player blades are selected by part name (playerWeaponBlade), not by HITV flags.
    assert(dummy>=0 && anim>=0 && blade>=0 && !std::strcmp(c.bones[c.hit_volumes[blade].bone].name,"R_Weapon"));
    assert(!std::strcmp(c.bones[c.dummies[dummy].bone].name,"R_Weapon"));
    bool material=false;
    for(uint32_t i=0;i<c.material_count;++i)material|=c.materials[i].reserved==54;
    assert(material);
    unsigned bullets=0;const auto& a=pack.anims[anim];
    for(uint32_t i=0;i<a.event_count;++i) {
        const auto& e=pack.events[a.first_event+i];int32_t q[3]{};
        if(e.type!=2 || e.param_size<12)continue;
        std::memcpy(q,e.params,sizeof(q));++bullets;
        assert(q[0]==1 && q[2]==800 && std::fabs(e.start-1.2333333f)<1e-5f);
    }
    assert(bullets==1);
    Mat34 model[256],skin[256];assert(c.bone_count<=256);
    const PlayerMeleeFrame from{1.2f,{0,0,0},0},to{1.25f,{0,0,0},0};
    Vec3 origin;float yaw=-1;
    assert(playerDummyAt(view,anim,dummy,1.2333333f,from,to,model,skin,&origin,&yaw) && yaw==0);
    assert(!playerDummyAt(view,anim,dummy,1.3f,from,to,model,skin,&origin,&yaw));
    // forwardFromAngles(0,0) is -z: the slam brings the blade near the ground ahead.
    std::printf("HOST Drake model PASS: dummy1 on R_Weapon, WP_A_0291 HITV + material bit53, a58_4300 TAE2@1.2333 judge800; "
                "dummy1 at slam = (%.3f %.3f %.3f) m from the feet\n",origin.x,origin.y,origin.z);
    *out_origin=origin;
    freeCharacter(&c);freeCharacter(&pack);
}

struct Beam { float range=0,time=0;unsigned links=0,steps=0;bool tunnel=false; };
static Beam fire(const CollisionQuery& query,CombatWorld& combat,int player,Vec3 feet,float yaw,Vec3 dummy,
                 unsigned* delivered=nullptr,int expect_target=-2,unsigned frames=1) {
    const auto* b=playerBullet(kDrake,584300);
    const auto& root=combat_source::kBulletLinks[b->link_first];
    ProjectileSpec s;
    s.speed=s.max_speed=s.minimum_speed=root.speed;s.range=root.range;s.gravity=root.gravity;s.far_gravity=root.far_gravity;
    s.lifetime=root.life;s.radius=root.radius;s.source_bullet=1000;s.source_physical=s.damage=270;s.source_attack=2305800;
    s.penetrate=root.penetrate;s.chain_count=uint8_t(b->link_count-1);s.chain=&combat_source::kBulletLinks[b->link_first+1];
    const float c=std::cos(yaw),sn=std::sin(yaw);
    // Model space (forward -z at yaw 0) rotated by the controller yaw.
    const Vec3 origin=feet+Vec3(c*dummy.x+sn*dummy.z,dummy.y,-sn*dummy.x+c*dummy.z);
    ProjectilePool pool;assert(pool.spawn(combat,player,origin,forwardFromAngles(yaw,root.elevation*float(M_PI)/180),s));
    Beam beam;HitEvent events[32];
    while(pool.activeCount() && beam.steps<600) {
        // The runtime passes simulation_steps * 1/60 per rendered frame (combat_dt).
        pool.update(combat,query,float(frames)*(1.f/60));++beam.steps;
        const auto n=pool.filterHits(events,combat.takeHits(events,32));
        if(delivered)*delivered+=n;
        for(unsigned i=0;i<n;++i)assert(expect_target==-2 || events[i].target!=expect_target);
        // Slot 0 keeps its last position after it ends: the final link may start and end
        // inside one call when a call spans several 1/60 substeps.
        const auto& shot=pool.shots()[0];
        CollisionHit below;
        // The head is never under the surface it travels over.
        if(shot.active && query.raycast(shot.position+Vec3(0,2,0),Vec3(0,-1,0),2.f,{},&below) && below.distance<2.f-.35f && below.normal.y>.7f)
            beam.tunnel=true;
        const Vec3 flat(shot.position.x-feet.x,0,shot.position.z-feet.z);
        beam.range=std::fmax(beam.range,length(flat));beam.links=shot.link;
    }
    beam.time=float(beam.steps*frames)/60.f;
    pool.reset(combat);
    return beam;
}

static void chain(const std::string& bundle,Vec3 dummy) {
    CollisionData data;CollisionBvh bvh;CollisionWorld world;CollisionQuery query;
    const std::string dir=bundle+"/maps/m10_01_00_00/";
    assert(loadCollision((dir+"collision.dsc").c_str(),&data)==LoadError::None);
    assert(loadCollisionBvh((dir+"collision.bvh").c_str(),data,&bvh)==LoadError::None);
    assert(world.init(&data));CollisionQueryConfig config;config.bvh=&bvh;assert(query.init(&world,config));
    // A flat stretch of the Burg deck around the Hellkite bridge (y ~9.5): the site and heading
    // with the longest clear run at knee height over level floor, and one heading whose level
    // floor ends at a wall (blocked at knee and chest height) at least 1 m past dummy 1.
    auto level=[&](Vec3 feet,Vec3 d,float until) {
        for(float t=.5f;t<=until;t+=.5f){CollisionHit edge;
            if(!query.raycast(feet+d*t+Vec3(0,2,0),{0,-1,0},6,{},&edge) || edge.normal.y<.9f || std::fabs(edge.point.y-feet.y)>.6f)return false;}
        return true;
    };
    Vec3 feet{},wall_feet{};float best_yaw=0,best=0,short_yaw=0,shortest=1e9f;
    const float reach=std::sqrt(dummy.x*dummy.x+dummy.z*dummy.z);
    for(float x=8;x<=22;x+=1)for(float z=33;z<=50;z+=1) {
        CollisionHit floor;
        if(!query.raycast({x,20,z},{0,-1,0},15,{},&floor) || floor.normal.y<.95f || floor.point.y<8 || floor.point.y>11)continue;
        for(unsigned k=0;k<16;++k) {
            const float yaw=k*float(M_PI)/8;const Vec3 d=forwardFromAngles(yaw,0);CollisionHit wall;
            const float clear=query.raycast(floor.point+Vec3(0,.5f,0),d,20,{},&wall)?wall.distance:20;
            if(clear>best && level(floor.point,d,std::fmin(clear,10.f)-.5f)){best=clear;best_yaw=yaw;feet=floor.point;}
            CollisionHit high;
            if(clear>=reach+1 && clear<=5 && clear<shortest && wall.normal.y<.3f && level(floor.point,d,clear-.5f) &&
               query.raycast(floor.point+Vec3(0,1.5f,0),d,clear+.3f,{},&high) && high.normal.y<.3f)
                {shortest=clear;short_yaw=yaw;wall_feet=floor.point;}
        }
    }
    assert(best>=10 && shortest<=5);
    CombatWorld combat;assert(combat.init());
    const int player=combat.add({.3f,1.8f,0},feet);
    const Beam open=fire(query,combat,player,feet,best_yaw,dummy);
    assert(!open.tunnel && open.links==15 && open.range>4 && open.range<9 && open.time<.6f);
    // Three Hollow-sized bodies on the path, one past the end: each hit once, the far one never.
    CombatWorld bodies;assert(bodies.init());
    const int owner=bodies.add({.3f,1.8f,0},feet);
    const Vec3 d=forwardFromAngles(best_yaw,0);
    int targets[3];
    for(unsigned i=0;i<3;++i)targets[i]=bodies.add({.35f,1.7f,1},feet+d*(1.5f+1.5f*i));
    const int far=bodies.add({.35f,1.7f,1},feet+d*(open.range+3));
    unsigned delivered=0;
    const Beam hit=fire(query,bodies,owner,feet,best_yaw,dummy,&delivered,far);
    assert(delivered==3 && hit.links==15);(void)targets;
    // 30 and 20 fps: a link hands the rest of its substep to the next one, so links, hits and
    // game time (to one frame) do not depend on the frame rate. 20 fps runs 1/80 s substeps
    // (float rounding in ceil); chords of the 60 m/s^2 arc then shift the end by about 1 cm.
    float slow_time[2]{};
    for(unsigned frames:{2u,3u}) {
        const Beam slow=fire(query,combat,player,feet,best_yaw,dummy,nullptr,-2,frames);
        assert(!slow.tunnel && slow.links==open.links && std::fabs(slow.range-open.range)<.02f);
        assert(std::fabs(slow.time-open.time)<=float(frames)/60.f);slow_time[frames-2]=slow.time;
        CombatWorld again;assert(again.init());
        const int who=again.add({.3f,1.8f,0},feet);
        for(unsigned i=0;i<3;++i)again.add({.35f,1.7f,1},feet+d*(1.5f+1.5f*i));
        const int beyond=again.add({.35f,1.7f,1},feet+d*(open.range+3));
        unsigned count=0;const Beam slow_hit=fire(query,again,who,feet,best_yaw,dummy,&count,beyond,frames);
        assert(count==3 && slow_hit.links==15);
    }
    // Toward a wall over level floor: the chain ends at it (a non-walkable hit ends the chain).
    const Beam wall=fire(query,combat,player,wall_feet,short_yaw,dummy);
    assert(!wall.tunnel && wall.range<=shortest+.35f);
    std::printf("HOST Drake chain PASS (m10_01 deck, feet %.2f %.2f %.2f): open yaw %.3f clear %.1f m -> range %.2f m in %.3f s, "
                "%u links, %u steps; 3/3 bodies once each, far body none; wall (feet %.2f %.2f %.2f) yaw %.3f clear %.2f m -> range %.2f m; "
                "30 fps %.3f s, 20 fps %.3f s, same range/links/hits\n",
                feet.x,feet.y,feet.z,best_yaw,best,open.range,open.time,open.links,open.steps,wall_feet.x,wall_feet.y,wall_feet.z,
                short_yaw,shortest,wall.range,slow_time[0],slow_time[1]);
    query.shutdown();world.shutdown();freeCollisionBvh(&bvh);freeCollision(&data);
}

int main(int argc,char** argv) {
    assert(argc==2);
    sourceTables();
    Vec3 dummy;
    playerModel(argv[1],&dummy);
    chain(argv[1],dummy);
    std::puts("drake sword: all checks passed");
    return 0;
}
