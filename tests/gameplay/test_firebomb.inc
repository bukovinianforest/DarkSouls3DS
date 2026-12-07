#include "gameplay/combat/npc_projectiles.h"
#include "visuals/projectile_proxy.h"
static void firebombs() {
    using namespace burg_encounter;
    const auto spec=npcProjectileSpec(kFirebomb.bullet);
    CHECK(spec.source_attack==25400 && spec.hit_bullet==25402 && spec.damage==0);
    CHECK(sourceNpcAttack(25400) && sourceNpcAttack(25400)->fire==140);
    CHECK(npcProjectileSpec(123456).speed==0);
    CHECK(npcProjectileSpec(25000).source_attack==25000);
    const Vec3 aim=npcProjectileAim({0,0,-4},25400);
    CHECK(std::fabs(length(aim)-1)<.00001f && aim.y>0 && aim.z<0);
    // Isolate expansion/delivery from source ballistic tuning. Actual parameters above
    // remain immutable; synthetic straight flight gives deterministic contact positions.
    auto straight=spec;straight.gravity=straight.far_gravity=0;straight.acceleration=0;
    for(unsigned schedule:{1u,2u,3u,6u}) {
        World w;CombatWorld cw;CHECK(cw.init());
        const int owner=cw.add({.35f,1.7f,1},{0,0,2});
        const int near=cw.add({.35f,1.7f,0},{0,0,-1});
        const int far=cw.add({.35f,1.7f,0},{.9f,0,-1});
        ProjectilePool pool;CHECK(pool.spawn(cw,owner,{0,1,0},{0,0,-1},straight));
        unsigned near_hits=0,far_hits=0;
        for(unsigned i=0;i<120;++i) {
            pool.update(cw,w.query,float(schedule)/60);
            HitEvent hits[32];const auto n=pool.filterHits(hits,cw.takeHits(hits,32));
            for(unsigned k=0;k<n;++k) {
                near_hits+=hits[k].target==near;far_hits+=hits[k].target==far;
                const auto* shot=pool.shotForSwing(hits[k].swing);
                CHECK(shot && shot->detonated && shot->spec.source_attack==25400);
            }
            CHECK(pool.filterHits(hits,n)==0); // replay cannot damage twice
        }
        CHECK(near_hits==1 && far_hits==1 && pool.detonations()==1 && pool.activeCount()==0);
        CHECK(pool.suppressedContacts()>=3); // carrier and explicit event replays
        pool.reset(cw);CHECK(pool.activeCount()==0);
        CHECK(pool.spawn(cw,owner,{0,1,0},{1,0,0},straight));
        cw.setEnabled(owner,false);pool.update(cw,w.query,1.f/60);
        CHECK(pool.activeCount()==0 && cw.takeHits(nullptr,0)==0);
    }
    // A melee event can disable the shooter after extraction but before delivery
    // of a queued child contact. Runtime must recheck ownership for every event.
    {
        World w;CombatWorld cw;CHECK(cw.init());const int owner=cw.add({.35f,1.7f,1},{});
        cw.add({.35f,1.7f,0},{0,0,-.3f});ProjectilePool pool;
        CHECK(pool.spawn(cw,owner,{0,1,0},{0,0,-1},straight));pool.update(cw,w.query,1.f/60);
        HitEvent hits[32];const auto count=pool.filterHits(hits,cw.takeHits(hits,32));CHECK(count==1);
        if(count) {CHECK(pool.liveOwner(cw,hits[0]));cw.setEnabled(owner,false);CHECK(!pool.liveOwner(cw,hits[0]));}
    }
    // The wall triggers a child; a victim just beyond it is within the blast radius
    // but must not receive damage under the documented conservative LOS policy.
    {
        World w(true);CombatWorld cw;CHECK(cw.init());
        const int owner=cw.add({.35f,1.7f,1},{});
        cw.add({.35f,1.7f,0},{0,0,-3.5f});ProjectilePool pool;
        CHECK(pool.spawn(cw,owner,{0,1,0},{0,0,-1},straight));unsigned delivered=0;
        for(unsigned i=0;i<120;++i){pool.update(cw,w.query,1.f/60);HitEvent hits[32];delivered+=pool.filterHits(hits,cw.takeHits(hits,32));}
        CHECK(pool.worldHits()==1 && pool.detonations()==1 && delivered==0 && pool.occludedBlastContacts()==1);
    }
    // Incomplete explosion batches fail closed, independent of actor registration order.
    {
        World w;CombatWorld cw;CHECK(cw.init(64,1));
        const int owner=cw.add({.35f,1.7f,1},{});
        cw.add({.35f,1.7f,0},{-.1f,0,-.2f});cw.add({.35f,1.7f,0},{.1f,0,-.2f});
        ProjectilePool pool;CHECK(pool.spawn(cw,owner,{0,1,0},{0,0,-1},straight));
        pool.update(cw,w.query,1.f/60);HitEvent hit[32];CHECK(cw.dropped()>0);
        CHECK(pool.filterHits(hit,cw.takeHits(hit,32))==0);
    }
    // Fire damage uses the existing channel reductions and guard state; no fake physical arrow.
    {
        World w;auto inventory_state=inventory();CharacterController player;
        auto cfg=player.combatSettings();applyKnightGuard(inventory_state.shield(),&cfg);applyKnightArmor(inventory_state,&cfg);
        player.setCombatSettings(cfg);player.setStart({},0,&w.collision);
        const auto hit=sourceNpcHit(25400,{0,0,-2},kNpcPhysicalScale,&player.combatSettings());
        const float hp=player.health();CHECK(player.hit(hit)==HitResult::Staggered);const float unguarded=hp-player.health();
        CHECK(unguarded>0);player.setStart({},0,&w.collision);PlayerInput guard;guard.guard=true;
        for(unsigned i=0;i<60;++i)player.update(guard,0,1.f/60,&w.collision);
        const float stamina=player.stamina();CHECK(player.hit(hit)==HitResult::Blocked);
        CHECK(player.stamina()<stamina && hp-player.health()<unguarded);
    }
    // Fixed pool/channel exhaustion, malformed data, finite visible proxy and bounds.
    {
        World w;CombatWorld cw;CHECK(cw.init());ProjectilePool pool;
        for(unsigned i=0;i<8;++i){const int owner=cw.add({.35f,1.7f,1},{float(i),0,0});CHECK(pool.spawn(cw,owner,{0,1,0},{1,0,0},spec));}
        CHECK(pool.activeCount()==8 && !pool.spawn(cw,0,{0,1,0},{1,0,0},spec));
        visuals::SurfaceVertex v[visuals::kProjectileProxyVertices+1]{};v[24].position[0]=123;
        auto shot=pool.shots()[0];CHECK(visuals::projectileProxy(shot,v,23)==0);
        CHECK(visuals::projectileProxy(shot,v,25)==24 && v[24].position[0]==123);
        for(unsigned i=0;i<24;++i)CHECK(std::isfinite(v[i].position[0]) && v[i].color[3]==255);
        shot.detonated=true;shot.time=.3f;CHECK(std::fabs(shot.radius()-.9f)<.0001f);
        CHECK(visuals::projectileProxy(shot,v,24)==24 && v[0].color[3]>0 && v[0].color[3]<255);
        shot.active=false;CHECK(visuals::projectileProxy(shot,v,24)==0);
        pool.reset(cw);CHECK(pool.activeCount()==0);
        auto bad=spec;bad.blast_lifetime=NAN;CHECK(!pool.spawn(cw,0,{0,1,0},{1,0,0},bad));
        bad=spec;bad.source_attack=0;CHECK(!pool.spawn(cw,0,{0,1,0},{1,0,0},bad));
    }
}
