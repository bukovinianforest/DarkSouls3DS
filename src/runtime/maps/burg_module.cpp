#include "merchant_camera_source.h"
#include "burg_module.h"
#include "scripted_map.h"
#include "runtime/boss_fall.h"
#include "runtime/hellkite_integration.h"
#include "runtime/game_runtime.h"
#include "gameplay/boss/taurus_encounter.h"
#include "gameplay/boss/taurus_fog_source.h"
#include "gameplay/boss/taurus_passage_source.h"
#include "gameplay/progression/map_speakers.h"
#include "gameplay/props/breakable_source_tables.h"
#include <cstdlib>
namespace ds::runtime {
using namespace ds::app;
namespace {
void clearHellkiteDirect(Actors& a) {a.hellkite_boss.cancelAttacks();}
void clearHellkiteAttacks(Actors& a) {cancelHellkiteAttacks(a);}
unsigned perchTicket() {
    // Uniform source interval; DSR RNG sequence identity is not claimed.
    constexpr unsigned count=hellkite_source::kPerchTickets;
    constexpr unsigned limit=unsigned(RAND_MAX)-unsigned(RAND_MAX)%count;
    unsigned value;do {value=unsigned(std::rand());}while(value>=limit);
    return value%count;
}
const hellkite_source::Region* hellkiteRegion(uint32_t id) {
    for(const auto& r:hellkite_source::kRegions)if(r.id==id)return &r;
    return nullptr;
}
bool placeHellkite(Actors& A,CharHandle actor,uint32_t region,uint32_t clip,bool loop=false) {
    const auto* r=hellkiteRegion(region);if(!r||!actor||A.hellkite_model<0)return false;
    auto& model=A.models[A.hellkite_model];const int index=animationIndex(model.data,clip);if(index<0)return false;
    if(actor==A.hellkite_actor) {
        if(!A.hellkite_boss.setPlacement(r->point,r->yaw) || !playHellkite(A,clip,loop))return false;
    } else {
        AnimPlayParams motion;motion.loop=loop?AnimLoop::Loop:AnimLoop::Once;motion.fade=0;
        if(!A.anim.play(A.world.animation(actor),index,motion))return false;
        CharTransform t;t.position=r->point;quatFromYaw(r->yaw,t.rotation);A.world.setTransform(actor,t);
        A.hellkite_previous_time=-1;
    }
    A.world.setVisible(actor,true);return true;
}
void traceHellkiteTower(const Scene& scene,const Actors& a,const DrawList& draws) {
    // Bounded read-only witness for the missing tower observed in the bridge
    // capture. No visibility, residency or renderer state is changed here.
    const auto& data=scene.data();
    for(uint32_t i=0;i<data.chunk_count;++i) {
        const auto& c=data.chunks[i];
        if(c.part>=data.part_count || std::strcmp(data.parts[c.part].name,"m3001B1"))continue;
        const bool groups=!a.use_view_groups || ((c.draw_groups[0]&a.view_groups[0])|
            (c.draw_groups[1]&a.view_groups[1])|(c.draw_groups[2]&a.view_groups[2])|(c.draw_groups[3]&a.view_groups[3]));
        uint32_t selected=0;for(uint32_t j=0;j<draws.count;++j)selected+=draws.items[j].chunk==i;
        logf("Hellkite tower witness part=m3001B1 chunk=%lu cell=%lu resident=%u/%u groups=%u triangles=%lu/%lu upperY=%.5f selected_draws=%lu",
            (unsigned long)i,(unsigned long)c.cell,unsigned(scene.blobLoaded(c.cell,0)),unsigned(scene.blobLoaded(c.cell,1)),
            unsigned(groups),(unsigned long)c.triangle_count,(unsigned long)c.lod1_triangle_count,c.aabb_max[1],(unsigned long)selected);
    }
}
}
bool BurgModule::prepareCollision(GameRuntime& rt) {
    auto& map=session(rt);
    if(!map.fog_barriers.bind(map.world,taurus_fog_source::kBarriers,2) || !synchronizeFogBarriers(rt)) {
        logf("Taurus fog activation rejected entity=%lu reason=%s; map rollback required",
             (unsigned long)map.fog_barriers.errorEntity(),map.fog_barriers.error());
        return false;
    }
    if(!map.player_passage.bind(taurus_fog_source::kEntry,map.fog_barriers,map.world,map.col_query,map.player_collision_layers)) {
        logf("Taurus passage query binding failed before placement");return false;
    }
    logf("Taurus fog bindings entry=%d exit=%d enabled=%u; source line-action ready; player-only grounded7410 adapter",
         map.fog_barriers.part(1011890),map.fog_barriers.part(1011892),
         unsigned(!persistentSession(rt).progression.flag(taurus_source::kDefeated)));
    return prepareGargoyleFog(rt) && prepareParishGate(rt) && prepareSideGate(rt);
}
bool BurgModule::synchronizeFogBarriers(GameRuntime& rt) {
    auto& barriers=session(rt).fog_barriers;
    const bool enabled=!persistentSession(rt).progression.flag(taurus_source::kDefeated);
    if(!barriers.apply(enabled)) {
        logf("Taurus fog state rejected entity=%lu reason=%s",(unsigned long)barriers.errorEntity(),barriers.error());
        return false;
    }
    return true;
}
void BurgModule::prepareVisuals(GameRuntime& rt,RuntimeFrame& frame) {
    // Single-player constructor and EMEVD11010901 remove both source walls.
    const bool enabled=!persistentSession(rt).progression.flag(taurus_source::kDefeated);
    // Bell Gargoyle walls: present from map load until EMEVD 11010001 (flag 3).
    const bool gargoyles=!persistentSession(rt).progression.flag(bell_gargoyle_source::kDefeated);
    // The two walls of light on the way: the map's script takes each away at its first crossing (EMEVD 11010090).
    const auto light=[&](uint32_t effect){return map_ && map_->effectShown(effect);};
    frame.fog_gates={6,{{1011891,enabled},{1011893,enabled},
        {bell_gargoyle_source::kEntryFogVfx,gargoyles},{bell_gargoyle_source::kExitFogVfx,gargoyles},
        {1011701,light(1011701)},{1011703,light(1011703)}}};
}
void BurgModule::beforeActorsLoad(GameRuntime& rt) {
    if(!SolaireState::initialize(persistentSession(rt).progression))
        logf("Solaire source initialization rejected: persistent flag capacity");
    auto& p=persistentSession(rt).progression;
    if(p.flag(1005) && !p.ensureSolaireTreasure())
        logf("Solaire mandatory ItemLot6000 deferred: pending storage full");
    loadScript(rt);
    // Without the script nothing would open the walls of light on the only way through the map.
    auto& map=session(rt);const auto* parts=map.world.data();
    for(uint32_t k=0;!map_ && parts && k<parts->part_count;++k)
        for(const char* wall:{"o1416_0000","o1419_0000"})if(!std::strcmp(parts->parts[k].name,wall))map.world.setPartEnabled(k,false);
}
void BurgModule::afterFrame(GameRuntime& rt) {
    startBellCutscene(rt);
    // Four read-only observations at most; no new owner, allocation or render state.
    const auto frame=frameNumber(rt);
    if(!config(rt).combat_log || frame>360 || frame%120)return;
    auto& map=session(rt);const Vec3 feet=playerCharacter(rt).position();
    if(std::fabs(feet.x+104.625f)>2 || std::fabs(feet.y+33.604f)>2 || std::fabs(feet.z-41.599f)>2)return;
    const auto& data=map.scene.data();
    if(data.chunk_count<=733 || data.chunks[733].part>=data.part_count ||
       std::strcmp(data.parts[data.chunks[733].part].name,"m2430B1"))return;
    const auto& chunk=data.chunks[733];unsigned selected=0,tunnel=0;int lod=-1;
    for(uint32_t i=0;i<map.dl.count;++i){const auto& d=map.dl.items[i];
        if(d.chunk==733){++selected;lod=data.batches[d.batch].lod;}
        if(d.chunk==727)++tunnel;
    }
    const int zone=currentPart(map.world,feet+Vec3(0,1.6f,0));
    logf("merchant GFX witness: frame=%lu zone=%s groups=%u mask=%08lx/%08lx/%08lx/%08lx chunk=733 cell=%lu resident=%u/%u selected=%u lod=%d tunnel727=%u draws=%lu triangles=%lu geometry=%lu",
        (unsigned long)frame,zone>=0?map.coll.parts[zone].name:"NONE",unsigned(map.actors.use_view_groups),
        (unsigned long)map.actors.view_groups[0],(unsigned long)map.actors.view_groups[1],
        (unsigned long)map.actors.view_groups[2],(unsigned long)map.actors.view_groups[3],
        (unsigned long)chunk.cell,unsigned(map.scene.blobLoaded(chunk.cell,0)),unsigned(map.scene.blobLoaded(chunk.cell,1)),
        selected,lod,tunnel,(unsigned long)map.dl.count,(unsigned long)map.dl.triangles,(unsigned long)map.scene.geometryBytes());
}
bool BurgSeamModule::prepareCamera(GameRuntime& rt) {
    auto& map=session(rt);const auto& cfg=config(rt);
    for(const auto& asset:merchant_camera_source::kAssets) {
        if(asset.active_map!=gameplay::world_maps::id(cfg.map))continue;
        const auto result=map.adjacent_camera.load(cfg.data_root,asset);
        logf("merchant camera load: map=%s payload=%s result=%s bytes=%lu triangles=%lu parts=%lu normal=%lu linear=0",
            cfg.map,asset.relative_path,loadErrorString(result),(unsigned long)asset.bytes,
            (unsigned long)asset.triangles,(unsigned long)asset.parts,(unsigned long)map.adjacent_camera.residentBytes());
        return result==LoadError::None; // normal activation rejection / MapManager rollback
    }
    return false;
}

// The aqueduct door (o1308) stands on both maps of the seam and opens from one side: from the marker 101, where it is pushed
// (EMEVD 11010101; 11010102 answers at the marker 100).
bool BurgSeamModule::atOpenSide(GameRuntime& rt) {
    if(TalkModule::atOpenSide(rt))return true;
    const auto& a=session(rt).actors;
    if(a.door_hint<0)return false;
    const auto* o=gameplay::WorldObjectPolicy::object(world_maps::id(config(rt).map),a.world.name(a.doors.handle(a.door_hint)));
    return o && o->entity==1011320 && a.doors.pushSide(a.door_hint,playerCharacter(rt).position());
}

void BurgSeamModule::afterGameplayFrame(GameRuntime& rt, const Vec3& previous) {
    const auto& cfg=config(rt);auto& persistent=persistentSession(rt);auto& player=playerCharacter(rt);
    const uint32_t map=world_maps::id(cfg.map);
    if(map!=world_maps::Firelink && map!=world_maps::Burg)return;
    playScene(rt);
    namespace lift=gameplay::firelink_lift_source;
    // Near the lift doorway line (x within 2 m, inside the doorway z and y band).
    auto nearLift=[](const Vec3& p){
        return std::fabs(liftSeamSide(p))<=2 && p.z>=lift::kSeamZ[0]-2 && p.z<=lift::kSeamZ[1]+2 &&
               std::fabs(p.y-lift::kSeamY)<=lift::kSeamYBand+2;
    };
    if(std::fabs(burgSeamSide(previous))<=2 || std::fabs(merchantSeamSide(previous))<=2 || nearLift(previous))
        departure_anchor_.observe(previous,collision(rt));
    if(std::fabs(burgSeamSide(player.position()))>2 && std::fabs(merchantSeamSide(player.position()))>2 &&
       !nearLift(player.position())) persistent.blocked_seam_map_=0;
    MapManager* maps=mapManager(rt);
    if(!maps || persistent.blocked_seam_map_==map)return;
    // The lift doorway hands over even mid-roll or mid-attack: only death, a ladder and zero health refuse.
    const uint32_t lift_target=liftSeamTarget(map,player.position());
    const auto state=player.state();
    const bool lift_seam=lift_target!=0 && state!=gameplay::CharacterState::Dead &&
        state!=gameplay::CharacterState::Climbing && player.health()>0 &&
        liftSeamGrounded(collision(rt),player.position()); // airborne: retry after landing
    if(!lift_seam && (!persistent.player_.canTravel() ||
       !(crossesBurgSeam(map,previous,player.position()) || crossesMerchantSeam(map,previous,player.position()))))return;
    const bool merchant_seam=!lift_seam && crossesMerchantSeam(map,previous,player.position());
    const char* target=world_maps::name(map==world_maps::Firelink?world_maps::Burg:world_maps::Firelink);
    if(!departure_anchor_.valid()) {
        logf("source map seam: no supported departure anchor; transition deferred");return;
    }
    // The aqueduct ends in the lower Burg, a zone of its own where its files are installed.
    const char* lower=merchant_seam && map==world_maps::Firelink?world_maps::name(world_maps::LowerBurg):nullptr;
    if(lower && maps->requestAdjacent(lower,player.position(),player.yaw(),departure_anchor_.position(),false))target=lower;
    else if(!maps->requestAdjacent(target,player.position(),player.yaw(),departure_anchor_.position(),lift_seam))return;
    persistent.blocked_seam_map_=map;
    logf("source map seam: %s -> %s pos=(%.6f %.6f %.6f) yaw=%.6f checkpoint=%lu; %s",
         cfg.map,target,player.position().x,player.position().y,player.position().z,player.yaw(),
         (unsigned long)respawnEntity(rt),
         lift_seam?"lift o1460 doorway (end_action)":merchant_seam?"HKX h0031B2/h1127B1":"HKX h0030B2/h1070B1");
    const auto& anchor=departure_anchor_.position();
    logf("source map seam rollback anchor=(%.6f %.6f %.6f)",anchor.x,anchor.y,anchor.z);
}

void BurgModule::actorsLoaded(GameRuntime& rt) {
    poseLiftCopy(rt, false);  // logged once, from worldObjectsRestored
    resetParishGate(rt);
    resetSideGate(rt);
    initializeBurgFire(rt);
    initializeTaurus(rt);
    initializeGargoyles(rt);
    initializeAlley(rt);
    initializePassageAmbush(rt);
    initializeSolaire(rt);
    initializeHellkite(rt);
    placeScript(rt); // the people, by the game's own scripts; else the one a map converted earlier has
    if(!peopled() && loadTalk(rt))for(const auto& s:map_speakers::kSpeakers)
        if(s.map==world_maps::Burg)addBystander(rt,s.entity,s.talk,s.name);
}
void BurgModule::actorsReset(GameRuntime& rt) {
    restoreEncounters(rt);
    if(peopled())restScript(rt);
}
void BurgModule::playerRespawned(GameRuntime& rt) {
    restoreEncounters(rt);
    if(peopled())reloadScript(rt);
}
void BurgModule::restoreEncounters(GameRuntime& rt) {
    resetParishGate(rt);
    resetSideGate(rt);
    initializeBurgFire(rt);
    synchronizeFogBarriers(rt);
    initializeAlley(rt);
    initializePassageAmbush(rt);
    resetTaurus(rt);
    synchronizeGargoyleFog(rt);
    resetGargoyles(rt);
    initializeSolaire(rt);
    initializeHellkite(rt);
}
void BurgModule::beforeNpcUpdate(GameRuntime& rt, RuntimeFrame& frame) {
    session(rt).actors.residency.sealed=false; // updateGargoylesBefore sets it while the gargoyle arena is sealed
    // Also observes a restored completion when the defeated actor is absent. The owner
    // has reserved both backups at load, so steady state and completion do not allocate.
    if(!synchronizeFogBarriers(rt))return;
    if(session(rt).actors.taurus_boss.active()) {
        const uint64_t started=ticks();updateTaurusBefore(rt,frame.combat_dt);frame.boss_ms+=msSince(started);
    }
    // Before the gargoyle update: the frame that sets flag 3 starts the 9020 timer and is not counted.
    settleGargoyleLots(rt,frame.combat_dt);
    if(session(rt).actors.gargoyle_model>=0) {
        const uint64_t started=ticks();updateGargoylesBefore(rt,frame.combat_dt);
        updateGargoyleTail(rt);frame.boss_ms+=msSince(started);
    }
    settleGargoyleTailLot(rt);
    updateParishGate(rt,frame.combat_dt);
    updateSideGate(rt,frame.combat_dt);
    updateBell(rt,frame.combat_dt);
    updateBurgFire(rt,frame.combat_dt);
    updateAlley(rt,frame.combat_dt);
    updatePassageAmbush(rt);
    updateSolaire(rt);
    updateHellkiteBefore(rt,frame.combat_dt);
}
void BurgModule::afterBossUpdate(GameRuntime& rt, RuntimeFrame& frame) {
    updateHellkiteAfter(rt,frame.combat_dt);
    if(session(rt).actors.taurus_boss.active()) {
        const uint64_t started=ticks();updateTaurusAfter(rt);frame.boss_ms+=msSince(started);
    }
    if(session(rt).actors.gargoyle_model>=0) {
        const uint64_t started=ticks();updateGargoylesAfter(rt,frame.combat_dt);frame.boss_ms+=msSince(started);
    }
}
void BurgModule::shutdown(GameRuntime& rt) {
    stopHellkite(rt);
    stopGargoyleBreath(rt);
    stopBurgFire(rt);
    if(uiReady(rt))closeTalk(rt);
    solaire_dialogue_.cancel();persistentSession(rt).finite_audio.stop();
    if(uiReady(rt))dualScreen(rt).clearDialogue();
    dropScript(rt);
    flushTaurusTrace(rt);
}

void BurgModule::stopBurgFire(GameRuntime& rt) {
    auto& A=session(rt).actors;
    if(A.burg_fire_owner>=0)A.combat.remove(A.burg_fire_owner);
    A.burg_fire_owner=-1;
    for(unsigned i=0;i<Actors::kBurgFires;++i){A.burg_fire_swing[i]=-1;A.burg_fire_clock[i]=0;}
}
void BurgModule::initializeBurgFire(GameRuntime& rt) {
    auto& A=session(rt).actors;stopBurgFire(rt);
    if(!A.combat.initialized())return;
    // Never hit (disabled), and team 2 so its swings reach both the player and NPCs.
    A.burg_fire_owner=A.combat.add(CombatantDesc{.01f,.02f,2},{});
    if(A.burg_fire_owner<0){logf("Burg fire: hazard combat slot unavailable");return;}
    A.combat.setEnabled(A.burg_fire_owner,false);
}
void BurgModule::updateBurgFire(GameRuntime& rt,float dt) {
    auto& A=session(rt).actors;
    if(A.burg_fire_owner<0 || !A.combat.valid(A.burg_fire_owner) || !(dt>0))return;
    // CreateHazard life 0 (permanent), repetition_time: a fresh swing per period admits each
    // character at most once per period (period window, a port approximation of per-target timing).
    for(unsigned i=0;i<Actors::kBurgFires;++i) {
        const auto& h=burg_fire::kHazards[i];
        A.burg_fire_clock[i]+=dt;
        if(A.burg_fire_swing[i]<0 || A.burg_fire_clock[i]>=h.repeat) {
            A.burg_fire_swing[i]=A.combat.beginSwing(A.burg_fire_owner,int(i));A.burg_fire_clock[i]=0;
        }
        if(A.burg_fire_swing[i]>=0)A.combat.sweep(A.burg_fire_swing[i],h.point,h.point,h.point,h.point,h.radius,1);
    }
}
void BurgModule::stopHellkite(GameRuntime& rt) {
    auto& A=session(rt).actors;
    clearHellkiteAttacks(A);A.hellkite_perch.reset();
    if(A.hellkite_fire_owner>=0)A.combat.remove(A.hellkite_fire_owner);
    A.hellkite_fire_owner=A.hellkite_fire_swing=-1;A.hellkite_boss.release();
    if(A.hellkite_flyby)A.world.destroy(A.hellkite_flyby);
    if(A.hellkite_tail)A.world.destroy(A.hellkite_tail);
    A.hellkite_actor={};A.hellkite_flyby={};A.hellkite_tail={};A.hellkite_command={};
}
void BurgModule::initializeHellkite(GameRuntime& rt) {
    auto& A=session(rt).actors;stopHellkite(rt);auto& progression=persistentSession(rt).progression;
    auto failed=[&](){A.burg_bindings_ready=false;stopHellkite(rt);};
    A.hellkite_encounter.reset(progression);A.hellkite_battle.reset(progression);
    A.hellkite_breath_started=false;A.hellkite_samples=0;A.hellkite_suspended=false;
    A.hellkite_return_request=false;A.hellkite_reward_revision=UINT32_MAX;
    if(A.hellkite_encounter.state()==HellkiteEncounter::State::Absent)return;
    if(A.hellkite_model<0 || A.hellkite_tail_model<0 || !A.original_ai.data()) {
        logf("Hellkite unavailable: source model/profiles missing; flags retained");failed();return;
    }
    const auto& m=A.models[A.hellkite_model];
    for(uint32_t id:{0u,200u,2200u,3000u,3001u,3002u,3003u,3004u,3005u,3006u,3007u,3008u,3009u,3010u,3011u,
                    7005u,7006u,7012u,7004u,7008u,7009u,7011u,7007u,7010u,7016u,8000u,8010u})
        if(animationIndex(m.data,id)<0) {logf("Hellkite required clip=%lu missing",(unsigned long)id);failed();return;}
    for(unsigned i=0;i<m.data.instance_count;++i) {
        const auto& in=m.data.instances[i];
        if(in.entity_id!=int(hellkite_source::kEntity)&&in.entity_id!=int(hellkite_source::kFlyby))continue;
        CharHandle& handle=in.entity_id==int(hellkite_source::kEntity)?A.hellkite_actor:A.hellkite_flyby;
        if(handle){failed();return;}
        if(in.entity_id==int(hellkite_source::kEntity)) {
            if(!A.hellkite_boss.spawn(&A.world,&A.anim,&A.combat,m.world_model,vec3(in.pos),in.yaw,2)){failed();return;}
            handle=A.hellkite_boss.handle();A.hellkite_boss.setHittable(false);A.hellkite_boss.setAttacksEnabled(false);
        } else {
            CharTransform t;t.position=vec3(in.pos);quatFromYaw(in.yaw,t.rotation);handle=A.world.create(m.world_model,t);
        }
        if(!handle){failed();return;}
        A.world.setName(handle,in.name);A.world.setDisplayMask(handle,in.reserved);
        A.world.setDrawGroups(handle,in.draw_groups);A.world.setVisible(handle,false);
        A.anim.setForcedLod(A.world.animation(handle),0);
    }
    if(!A.hellkite_actor || !A.hellkite_flyby){failed();return;}
    // Propagation has an independent owner: a four-volume ground attack must
    // not compete with its fire paths for a CombatWorld channel.
    A.hellkite_fire_owner=A.combat.add(CombatantDesc{.01f,.02f,2},{});
    A.combat.setEnabled(A.hellkite_fire_owner,false);
    CharTransform tail;A.hellkite_tail=A.world.create(A.models[A.hellkite_tail_model].world_model,tail);
    if(A.hellkite_fire_owner<0 || !A.hellkite_tail){failed();return;}
    A.world.setName(A.hellkite_tail,"c3431_0000");A.world.setVisible(A.hellkite_tail,false);
    A.anim.setForcedLod(A.world.animation(A.hellkite_tail),0);
    if(!A.hellkite_ai_attached) {
        SourceBossProfile profile;profile.hp=hellkite_source::kHp;profile.turn_rate=hellkite_source::kTurnRate;
        profile.point_body_radius=hellkite_source::kBodyRadius;profile.standby=7006;profile.entrance=7010;profile.source_only=true;
        if(!A.hellkite_controller.configureSource(profile) ||
           !A.hellkite_ai.attachSource(A.original_ai,A.hellkite_controller,world_maps::name(world_maps::Burg),1010300,343000,343000)) {
            logf("Hellkite source AI binding failed: %s",A.original_ai.error());failed();return;
        }
        A.hellkite_ai_attached=true;
    }
    A.hellkite_controller.reset();A.hellkite_controller.enterEncounter();A.hellkite_controller.resumeSourceEncounter();
    if(A.hellkite_encounter.state()==HellkiteEncounter::State::Perched) {
        const bool ground=A.hellkite_battle.ground(),dying=!A.hellkite_battle.alive();
        if(!placeHellkite(A,A.hellkite_actor,ground?1012320:1012310,dying?7007:ground?0:7006,!dying)){failed();return;}
        A.hellkite_boss.setHittable(A.hellkite_battle.alive());
    }
    if(A.hellkite_battle.tailSevered())applyHellkiteTailMask(A);
    for(uint32_t id=1012330;id<=1012336;++id) {
        bool inside=false;if(!A.original_ai.data()->contains(id,playerCharacter(rt).position(),inside)){failed();return;}
    }
    logf("Hellkite ready source AI343000 phase=%u tail=%u HP=%.0f bodies=%lu",
         unsigned(A.hellkite_battle.phase()),unsigned(A.hellkite_battle.tailSevered()),A.hellkite_battle.hp(),(unsigned long)m.data.body_volume_count);
}
void BurgModule::updateHellkiteBefore(GameRuntime& rt,float dt) {
    auto& A=session(rt).actors;auto& p=persistentSession(rt).progression;
    if(A.hellkite_reward_revision!=p.revision()) {
        const auto result=settleEventLot(p,hellkite_source::kTailSevered,hellkite_source::kTailLot);
        A.hellkite_reward_revision=p.revision();
        if(result==ProgressionState::LotResult::Awarded) {
            if(uiReady(rt))dualScreen(rt).postItemNotice({ds::ui::ItemSpace::Weapon,hellkite_source::kSword},1,4);
            logf("Hellkite tail reward lot=34310000 weapon=211000 receipt=51010980 awarded once");saveProgression(rt,false);
        } else if(result==ProgressionState::LotResult::Capacity)logf("Hellkite tail reward pending: inventory/flag capacity; entitlement11015301 retained");
    }
    if(!A.hellkite_actor || !A.hellkite_flyby)return;
    using Phase=HellkiteBattle::Phase;
    resolveHellkiteDamage(A,p);
    if(A.hellkite_battle.phase()==Phase::Dying || A.hellkite_battle.phase()==Phase::Defeated)return;
    if(playerCharacter(rt).health()<=0) {
        if(!A.hellkite_suspended) {
            clearHellkiteAttacks(A);A.hellkite_boss.setAttacksEnabled(false);A.hellkite_command={};
            A.hellkite_perch.reset();A.world.setVisible(A.hellkite_flyby,false);A.hellkite_suspended=true;
            logf("Hellkite player death: attacks revoked; source progression retained");
        }
        return;
    }
    A.hellkite_suspended=false;
    if(!A.hellkite_fire.active() && A.hellkite_fire_swing>=0) {A.combat.endSwing(A.hellkite_fire_swing);A.hellkite_fire_swing=-1;}
    const auto* source=A.original_ai.data();if(!source)return;
    const auto phase=A.hellkite_battle.phase();
    if(phase==Phase::Ground) {
        bool inside=false;if(!source->contains(1012334,playerCharacter(rt).position(),inside))return;
        if(A.hellkite_return_request==inside) {
            A.hellkite_return_request=!inside;clearHellkiteAttacks(A);
            A.hellkite_ai.replan();A.hellkite_controller.replanSource();
            logf("Hellkite event11015308 region1012334=%u command_slot1=%d",unsigned(inside),inside?-1:1);
        }
        const auto clip=A.hellkite_boss.clipState();
        AsylumDemonInput in;in.dt=dt;in.boss_feet=A.hellkite_boss.feet();in.boss_yaw=A.hellkite_boss.yaw();
        in.player_feet=playerCharacter(rt).position();in.clip_id=clip.anim_id;in.clip_time=clip.time;in.clip_finished=clip.finished;
        in.health_ratio=A.hellkite_battle.hp()/hellkite_source::kHp;
        in.source_home_known=source->point(1012320,in.source_home);in.source_event_request[0]=A.hellkite_return_request?1:0;
        in.known_parts=1;in.broken_parts=A.hellkite_battle.tailSevered()?1:0;in.movement_blocked=A.hellkite_blocked;
        in.target_distance_known=sourceAttackDistance(in.player_feet-in.boss_feet,hellkite_source::kBodyRadius,playerCharacter(rt).settings().radius,in.target_distance);
        const auto gap=in.player_feet-in.boss_feet;
        in.target_distance_xz=std::fmax(0.f,std::sqrt(gap.x*gap.x+gap.z*gap.z)-hellkite_source::kBodyRadius-playerCharacter(rt).settings().radius);
        const auto& cd=*A.hellkite_boss.data();const PoseSource pose{&A.anim,A.hellkite_boss.animation(),nullptr};
        bool* observations[]={&in.observe_dummy3,&in.observe_dummy4,&in.observe_dummy_extra};const float radius[]={2.3f,2.5f,2.3f};
        for(unsigned i=0;i<cd.dummy_count;++i)if(cd.dummies[i].ref_id>=100 && cd.dummies[i].ref_id<=102) {
            Vec3 position;const unsigned index=cd.dummies[i].ref_id-100;
            if(dummyWorldPosition(cd,i,pose,A.hellkite_boss.worldMatrix(),&position))*observations[index]=length(in.player_feet-position)<=radius[index];
        }
        in.source_combo=clip.clip>=0 && sourceActionFlag(cd,unsigned(clip.clip),clip.time,23);
        A.hellkite_ai.advance(dt);A.hellkite_command=A.hellkite_controller.update(in);
        const auto& cmd=A.hellkite_command;
        if(cmd.stop_attacks || cmd.interrupt!=AsylumBossInterrupt::None)A.hellkite_boss.cancelAttacks();
        A.hellkite_boss.setAttacksEnabled(cmd.enable_attacks);
        if(cmd.play_clip) {
            const bool played=playHellkite(A,cmd.clip_id,cmd.loop);
            logf("Hellkite ground clip=%lu previous=%lu goal=%lu played=%u HP=%.3f tail=%u",
                (unsigned long)cmd.clip_id,(unsigned long)clip.anim_id,(unsigned long)A.hellkite_controller.sourceGoal(),unsigned(played),A.hellkite_battle.hp(),unsigned(A.hellkite_battle.tailSevered()));
        }
        if(A.hellkite_ai.error()) {A.hellkite_boss.setAttacksEnabled(false);logf("Hellkite ground source OPEN: %s",A.hellkite_ai.error());}
        return;
    }
    if(phase!=Phase::Perched)return;
    bool early=false,entry=false,excluded=false;
    source->contains(1012301,playerCharacter(rt).position(),early);source->contains(1012305,playerCharacter(rt).position(),entry);
    source->contains(1012337,playerCharacter(rt).position(),excluded);
    const auto state=A.hellkite_encounter.state();
    if(state==HellkiteEncounter::State::WaitingFlyby && early) {
        ProgressionState next=p;if(!A.hellkite_encounter.beginFlyby(next,true))return;
        if(!placeHellkite(A,A.hellkite_flyby,1012300,7012)){A.hellkite_encounter.reset(p);return;}p=next;saveProgression(rt,false);
        logf("Hellkite event11010790 source7012");
    } else if(state==HellkiteEncounter::State::WaitingBridge && entry && !excluded) {
        ProgressionState next=p;if(!A.hellkite_encounter.beginEntry(next,true,false))return;
        if(!placeHellkite(A,A.hellkite_actor,1012302,7005)){A.hellkite_encounter.reset(p);return;}p=next;saveProgression(rt,false);
        logf("Hellkite event11010791 source7005");
    } else if(state==HellkiteEncounter::State::Perched) {
        unsigned regions=0;for(unsigned i=0;i<7;++i) {bool inside=false;if(!source->contains(1012330+i,playerCharacter(rt).position(),inside))return;if(inside)regions|=1u<<i;}
        if(excluded)regions=0;A.hellkite_perch.observe(dt,regions,p.flag(11010100));
        if(!A.hellkite_perch.ready())return;
        const unsigned ticket=perchTicket();const auto* choice=A.hellkite_perch.choice(ticket);
        if(!choice){A.hellkite_perch.defer();return;}
        if(choice->action==7010) {
            if(!A.hellkite_battle.descend(p)){A.hellkite_perch.defer();return;}
            clearHellkiteAttacks(A);A.hellkite_perch.reset();A.hellkite_command={};
            placeHellkite(A,A.hellkite_actor,1012310,7010);A.hellkite_boss.setAttacksEnabled(true);
            logf("Hellkite source11010800 descent7010 wait111frames");return;
        }
        if(!choice->frames || (choice->action!=7006 && !placeHellkite(A,A.hellkite_actor,1012310,choice->action))) {A.hellkite_perch.defer();return;}
        clearHellkiteDirect(A);A.hellkite_boss.setAttacksEnabled(choice->action!=7006);A.hellkite_breath_started=false;
        A.hellkite_perch.begin(choice);
        logf("Hellkite perch choice conditions=%u ticket=%u clip=%u wait_frames=%u",A.hellkite_perch.conditions(),ticket,choice->action,choice->frames);
    }
}
void BurgModule::updateHellkiteAfter(GameRuntime& rt,float dt) {
    auto& map=session(rt);auto& A=map.actors;auto& p=persistentSession(rt).progression;
    if(!A.hellkite_actor || !A.hellkite_flyby || A.hellkite_model<0)return;
    using Phase=HellkiteBattle::Phase;
    const auto phase=A.hellkite_battle.phase();
    if(phase==Phase::Defeated || (A.hellkite_suspended && phase!=Phase::Dying))return;
    const auto state=A.hellkite_encounter.state();const auto& cd=*A.hellkite_boss.data();
    if(state==HellkiteEncounter::State::Flyby) {
        const auto h=A.world.animation(A.hellkite_flyby);const int clip=A.anim.clip(h);const float time=A.anim.time(h);
        CharTransform t;A.world.getTransform(A.hellkite_flyby,&t);Vec3 delta;
        if(clip>=0 && rootMotionDelta(cd,unsigned(clip),std::max(0.f,A.hellkite_previous_time),time,&delta)) {
            const float yaw=hellkiteRegion(1012300)->yaw,c=std::cos(yaw),s=std::sin(yaw);
            t.position+=Vec3(c*delta.x+s*delta.z,delta.y,-s*delta.x+c*delta.z);A.world.setTransform(A.hellkite_flyby,t);
        }
        A.hellkite_previous_time=time;
        if(A.anim.finished(h)){A.world.setVisible(A.hellkite_flyby,false);A.hellkite_encounter.finishFlyby();}
    }
    if(A.world.visible(A.hellkite_actor)) {
        const auto clip=A.hellkite_boss.clipState();const float previous=A.hellkite_previous_time;
        BossMoveInput move;move.clip_space_root=true;move.ground_radius=hellkite_source::kBodyRadius;
        move.turn=phase==Phase::Ground?A.hellkite_command.turn:0;
        // Authored airborne clips retain their complete vertical root track.
        move.follow_ground=A.hellkite_battle.ground() && clip.anim_id!=3002 && clip.anim_id!=3008 && clip.anim_id!=3009 && clip.anim_id!=3010;
        UprightBody body{playerCharacter(rt).position(),playerCharacter(rt).settings().radius,playerCharacter(rt).settings().height};
        if(phase==Phase::Ground){move.bodies=&body;move.body_count=1;}
        const auto result=A.hellkite_boss.update(phase==Phase::Ground && map.col_query.valid()?&map.col_query:nullptr,CollisionFilter(),move);
        A.hellkite_blocked=result.move.blocked;
        A.hellkite_boss.setHittable(A.hellkite_battle.alive() && state==HellkiteEncounter::State::Perched);
        bool return_signal=false;
        const dsf::TaeEvent* clip_events=clip.clip>=0?characterClipEvents(cd,uint32_t(clip.clip)):nullptr;
        if(clip_events)for(unsigned i=0;i<cd.anims[clip.clip].event_count;++i) {
            const auto& e=clip_events[i];
            if(e.type==0 && e.param_size>=4 && e.start<=clip.time && phase==Phase::Dying) {
                int32_t flag;std::memcpy(&flag,e.params,4);
                if(flag==12 && A.hellkite_battle.deathAtSignal(p)) {
                    logf("Hellkite source death flag12 clip=%lu time=%.7f souls=10000 once",(unsigned long)clip.anim_id,clip.time);
                    saveProgression(rt,false);
                }
            }
            if(e.type!=231 || e.param_size<4 || e.start>clip.time)continue;
            int32_t signal;std::memcpy(&signal,e.params,4);
            if(e.start<=previous && !(signal==400 && !A.hellkite_battle.tailSevered()))continue;
            if(signal==500)A.hellkite_battle.protect(true);else if(signal==600)A.hellkite_battle.protect(false);
            else if(signal==700 && phase==Phase::Ground)return_signal=true;
            else if(signal==400 && A.hellkite_battle.severAtSignal(p)) {
                applyHellkiteTailMask(A);const PoseSource pose{&A.anim,A.hellkite_boss.animation(),nullptr};Vec3 anchor;bool found=false;
                for(unsigned d=0;d<cd.dummy_count;++d)if(cd.dummies[d].ref_id==66)found=dummyWorldPosition(cd,d,pose,A.hellkite_boss.worldMatrix(),&anchor);
                if(found) {
                    CharTransform tail;tail.position=anchor;quatFromYaw(A.hellkite_boss.yaw(),tail.rotation);A.world.setTransform(A.hellkite_tail,tail);
                    const int motion=animationIndex(A.models[A.hellkite_tail_model].data,8100);AnimPlayParams play;play.loop=AnimLoop::Once;play.fade=0;
                    A.anim.play(A.world.animation(A.hellkite_tail),motion,play);A.world.setVisible(A.hellkite_tail,true);
                }
                logf("Hellkite sever source11015301 signal400 mask0=off collision1=off c3431/8100=%u tailHP=%.3f",unsigned(found),A.hellkite_battle.tailHp());
                A.hellkite_ai.replan();A.hellkite_controller.replanSource();saveProgression(rt,false);
            }
        }
        const auto* breath=hellkite_source::groundBreath(clip.anim_id);
        if(breath && A.hellkite_battle.alive() && !A.hellkite_breath_started && clip.time>=breath->trigger) {
            A.hellkite_breath_started=true;const PoseSource pose{&A.anim,A.hellkite_boss.animation(),nullptr};Vec3 mouth;bool valid=false;
            for(unsigned i=0;i<cd.dummy_count;++i)if(cd.dummies[i].ref_id==10)valid=dummyWorldPosition(cd,i,pose,A.hellkite_boss.worldMatrix(),&mouth);
            if(valid && A.hellkite_fire.start(mouth,A.hellkite_boss.yaw(),*breath)) {
                if(A.hellkite_fire_swing>=0)A.combat.endSwing(A.hellkite_fire_swing);
                A.combat.setPosition(A.hellkite_fire_owner,mouth);A.combat.setEnabled(A.hellkite_fire_owner,true);
                A.hellkite_fire_swing=A.combat.beginSwing(A.hellkite_fire_owner,3);
                logf("Hellkite fire clip=%lu source=%lu paths=%u",(unsigned long)clip.anim_id,(unsigned long)breath->attack.id,A.hellkite_fire.pathCount());
            }
        }
        A.hellkite_previous_time=clip.time;A.hellkite_battle.advance(dt);
        if(return_signal) {
            clearHellkiteAttacks(A);A.hellkite_battle.returnToPerch();A.hellkite_command={};
            placeHellkite(A,A.hellkite_actor,1012340,7016);logf("Hellkite source11015307 signal700 return7016 wait110frames");
        } else if(A.hellkite_battle.phaseReady()) {
            A.hellkite_battle.finishPhase(p);clearHellkiteAttacks(A);
            if(phase==Phase::Descending) {playHellkite(A,0,true);A.hellkite_ai.replan();A.hellkite_controller.replanSource();}
            else {placeHellkite(A,A.hellkite_actor,1012310,7006,true);A.hellkite_perch.reset();A.hellkite_return_request=false;}
            logf("Hellkite source phase=%u HP=%.3f",unsigned(A.hellkite_battle.phase()),A.hellkite_battle.hp());
        } else if(clip.finished) {
            if(phase==Phase::Dying && p.flag(hellkite_source::kDead)) {clearHellkiteAttacks(A);A.hellkite_battle.finishPhase(p);A.world.setVisible(A.hellkite_actor,false);A.world.setVisible(A.hellkite_tail,false);logf("Hellkite death complete clip=%lu persistent11010900=1 souls=%lu",(unsigned long)clip.anim_id,(unsigned long)p.souls());saveProgression(rt,false);}
            else if(phase==Phase::CutGround || phase==Phase::CutPerched) {A.hellkite_battle.finishPhase(p);playHellkite(A,phase==Phase::CutGround?0:7006,true);}
            else if(state==HellkiteEncounter::State::Entering) {placeHellkite(A,A.hellkite_actor,1012310,7006,true);A.hellkite_encounter.finishEntry();if(config(rt).combat_log)traceHellkiteTower(map.scene,A,map.dl);}
        }
        if(phase==Phase::Perched && state==HellkiteEncounter::State::Perched && A.hellkite_perch.advance(dt)) {
            clearHellkiteDirect(A);A.hellkite_boss.setAttacksEnabled(false);placeHellkite(A,A.hellkite_actor,1012310,7006,true);
        }
    }
    if(A.hellkite_tail && A.world.visible(A.hellkite_tail) && A.anim.finished(A.world.animation(A.hellkite_tail)))A.world.setVisible(A.hellkite_tail,false);
    A.hellkite_flame_count=0;
    if(!A.hellkite_fire.active())return;
    const float previous=A.hellkite_fire.time();A.hellkite_fire.advance(dt);
    float best[5]={1e30f,1e30f,1e30f,1e30f,1e30f};
    for(unsigned i=0;i<A.hellkite_fire.pathCount();++i) {
        Vec3 a,b;const bool old=A.hellkite_fire.sample(i,previous,a);
        const bool live=A.hellkite_fire.sample(i,A.hellkite_fire.time(),b);
        if(!old && !live)continue;
        if(!old)a=b;
        if(!live)b=a;
        if(A.hellkite_fire_swing>=0)A.combat.sweep(A.hellkite_fire_swing,a,a,b,b,A.hellkite_fire.profile().radius);
        // The same path segment breaks props: AtkParam_Npc 5130..5170 (the breath's own row) atkObj 100.
        if(A.breakables)A.breakables->sweepCapsule(a,a,b,b,A.hellkite_fire.profile().radius,
            gameplay::breakable_source::atkObjNpc(A.hellkite_fire.profile().attack.id),BreakSource::NpcAttack);
        if(!live)continue;
        // Five display slots represent separate parts of the wave instead of
        // stacking adjacent source paths at the player's feet. Visual spacing
        // does not remove or resize any CombatWorld sweep above.
        bool overlapping=false;
        const float spacing=2*A.hellkite_fire.profile().radius;
        for(unsigned j=0;j<A.hellkite_flame_count;++j)
            if(length(b-A.hellkite_flames[j])<spacing){overlapping=true;break;}
        if(overlapping)continue;
        const float distance=length(b-playerCharacter(rt).position());
        unsigned index=0;while(index<5 && best[index]<distance)++index;
        if(index<5) {
            for(unsigned j=4;j>index;--j){best[j]=best[j-1];A.hellkite_flames[j]=A.hellkite_flames[j-1];}
            best[index]=distance;A.hellkite_flames[index]=b;
            A.hellkite_flame_count=std::min<unsigned>(5,A.hellkite_flame_count+1);
        }
    }
    if(!A.hellkite_fire.active()) {
        A.hellkite_flame_count=0;
        logf("Hellkite source=%lu path window completed time=%.7f dropped_contacts=%lu",(unsigned long)A.hellkite_fire.profile().attack.id,A.hellkite_fire.time(),(unsigned long)A.combat.dropped());
    }
}

void BurgModule::initializeSolaire(GameRuntime& rt) {
    auto& map=session(rt);auto& A=map.actors;
    solaire_dialogue_.cancel();solaire_actor_=-1;solaire_ready_=solaire_hint_=false;
    solaire_pose_samples_=solaire_combat_samples_=0;solaire_last_clip_=UINT32_MAX;solaire_corpse_=false;
    auto& progression=persistentSession(rt).progression;
    if(progression.flag(1005) && !progression.ensureSolaireTreasure())
        logf("Solaire mandatory ItemLot6000 deferred at reset: pending storage full");
    char path[256];snprintf(path,sizeof(path),"%s/solaire.odlg",map.map_dir);
    const bool bank=map.oscar_dialogue_bank.loadFile(path);
    for(int i=0;i<A.actor_count;++i)if(A.actors[i].entity_id==6001) {
        if(solaire_actor_>=0){logf("Solaire duplicate source6001; dialogue rejected");return;}
        solaire_actor_=i;
    }
    if(solaire_actor_<0){logf("Solaire source6001 actor absent permanent1005=%u; no replacement actor",unsigned(persistentSession(rt).progression.flag(1005)));return;}
    auto& a=A.actors[solaire_actor_];const auto& data=A.models[a.model].data;
    const int clip=animationIndex(data,7845);
    const bool combat=enemyAiForActor(&A,solaire_actor_)>=0 && a.can_attack;
    // No arbitrary invulnerability: the verified PC sword/receiving resource
    // and source GOAL6000 must be bound even for a friendly talk instance.
    solaire_ready_=bank && clip>=0 && combat;
    const bool hostile=persistentSession(rt).progression.flag(1004);
    a.interaction_only=!hostile;a.engaged=true;
    if(!hostile && !a.dead && clip>=0) {
        AnimPlayParams p;p.loop=AnimLoop::Loop;
        if(!A.anim.play(A.world.animation(a.ch),clip,p))solaire_ready_=false;
        a.clip=clip;
    }
    A.world.setName(a.ch,"Knight Solaire");
    updateSolaire(rt);
    logf("Solaire source entity=6001 part=c0000_0002 CharaInit/NPC/Think/GOAL=6000 talk=101600 initial=7845 draw_parent=h1114B1 ready=%u combat=%u lines=%u pos=(%.7f %.7f %.7f) yaw=%.7f",
        unsigned(solaire_ready_),unsigned(combat),map.oscar_dialogue_bank.count(),a.home.x,a.home.y,a.home.z,a.home_yaw);
}
void BurgModule::updateSolaire(GameRuntime& rt) {
    if(solaire_actor_<0)return;
    auto& map=session(rt);auto& A=map.actors;auto& a=A.actors[solaire_actor_];
    auto& p=persistentSession(rt).progression;
    const bool present=SolaireState::present(p),hostile=p.flag(1004);
    if(p.flag(11510594) && A.original_ai.data()) {
        Vec3 point;
        if(A.original_ai.data()->point(1012530,point) && length(a.home-point)>.001f) {
            CharTransform t;A.world.getTransform(a.ch,&t);t.position=point;
            A.world.setTransform(a.ch,t);A.combat.setPosition(a.combat,point);a.home=point;
            logf("Solaire source11510594 Move/Nest=1012530 draw_parent=1013050 pos=(%.7f %.7f %.7f); later dialogue unsupported",point.x,point.y,point.z);
        }
    }
    // A newly killed actor retains its source6065 animation and final pose.
    // Rest/map load remove the corpse; durable treasure is independent of it.
    if(a.visit_enabled && a.dead && p.flag(1005))solaire_corpse_=true;
    a.visit_enabled=present;a.dead=p.flag(1005)||a.dead;
    a.interaction_only=!hostile;a.engaged=true;
    A.world.setVisible(a.ch,(present && !a.dead)||solaire_corpse_);
    A.combat.setEnabled(a.combat,present && !a.dead && a.can_attack);
    if(solaire_corpse_) {
        const auto h=A.world.animation(a.ch);const int clip=A.anim.clip(h);const auto& data=A.models[a.model].data;
        if(clip>=0 && unsigned(clip)<data.anim_count && A.anim.finished(h)) {
            const uint32_t hold=SolaireState::deathHold(data.anims[clip].id);
            if(hold) {
                AnimPlayParams motion;motion.loop=AnimLoop::Once;motion.fade=.05f;
                const bool played=A.anim.play(h,animationIndex(data,hold),motion);
                logf("Solaire death terminal source clip=%lu playback=%u",(unsigned long)hold,unsigned(played));
            }
        }
    }
    if(config(rt).combat_log && (hostile||a.dead) && solaire_combat_samples_<32) {
        const auto h=A.world.animation(a.ch);const int clip=A.anim.clip(h);
        const auto& data=A.models[a.model].data;
        const uint32_t id=clip>=0 && unsigned(clip)<data.anim_count?data.anims[clip].id:UINT32_MAX;
        if(id!=solaire_last_clip_) {
            solaire_last_clip_=id;++solaire_combat_samples_;
            logf("Solaire combat playback entity=6001 frame=%lu clip=%lu time=%.7f state=%u hostile=%u dead=%u corpse=%u HP=%.3f",
                (unsigned long)frameNumber(rt),(unsigned long)id,A.anim.time(h),unsigned(A.anim.state(h)),unsigned(hostile),unsigned(a.dead),unsigned(solaire_corpse_),a.health);
        }
    }
    if(config(rt).combat_log && solaire_pose_samples_<3 && frameNumber(rt)%30==0) {
        const auto h=A.world.animation(a.ch);const int model=A.anim.modelOf(h),clip=A.anim.clip(h);
        const int bone=A.anim.findBone(model,"R_Weapon");Mat34 pose;
        if(A.anim.poseValid(h) && A.anim.boneModelTransform(h,bone,&pose)) {
            ++solaire_pose_samples_;AnimClipInfo info;A.anim.clipInfo(model,clip,&info);
            logf("Solaire playback sample=%u frame=%lu active=%u clip=%lu time=%.7f loop=%u bone=R_Weapon pose=(%.7f %.7f %.7f %.7f %.7f %.7f)",
                unsigned(solaire_pose_samples_),(unsigned long)frameNumber(rt),unsigned(present),(unsigned long)info.id,A.anim.time(h),unsigned(A.anim.looping(h)),
                pose.m[0][0],pose.m[1][1],pose.m[2][2],pose.m[0][3],pose.m[1][3],pose.m[2][3]);
        }
    }
    if(solaire_dialogue_.active() && (!present||hostile||a.attacked_by_player||playerCharacter(rt).health()<=0)) {
        solaire_dialogue_.cancel();publishSolaire(rt);
    }
}
bool BurgModule::publishSolaire(GameRuntime& rt) {
    auto& map=session(rt);auto& ui=dualScreen(rt);
    persistentSession(rt).finite_audio.stop();
    if(!solaire_dialogue_.active()){ui.clearDialogue();return true;}
    const auto* line=map.oscar_dialogue_bank.line(solaire_dialogue_.state(),solaire_dialogue_.line());
    if(!line){solaire_dialogue_.cancel();ui.clearDialogue();logf("Solaire missing ODLG line; no effects applied");return false;}
    ds::ui::DialogueSnapshot d;d.active=d.cancelable=true;
    snprintf(d.speaker,sizeof(d.speaker),"Knight Solaire");snprintf(d.text,sizeof(d.text),"%s",line->text);
    if(solaire_dialogue_.choice()) {
        d.choice_count=2;snprintf(d.choices[0],sizeof(d.choices[0]),"Yes");snprintf(d.choices[1],sizeof(d.choices[1]),"No");
    }
    ui.setDialogue(d);
    const bool voiced=line->voice_id && persistentSession(rt).finite_audio.play(line->voice_id);
    logf("Solaire talk101600 state=%u line=%u TalkParam=%lu FMG=%lu voice=%lu played=%u choice=%u",
        solaire_dialogue_.state(),solaire_dialogue_.line(),(unsigned long)line->talk_param,
        (unsigned long)line->message_id,(unsigned long)line->voice_id,unsigned(voiced),unsigned(solaire_dialogue_.choice()));
    return true;
}
bool BurgModule::uiAction(GameRuntime& rt,const ds::ui::UIAction& action) {
    if(merchantAction(rt,action) || talkAction(rt,action))return true;
    if(!solaire_dialogue_.active())return false;
    auto& map=session(rt);auto& p=persistentSession(rt).progression;
    const auto before=solaire_dialogue_.state();const auto gifts=p.quantity(100);bool ok=false;
    if(action.type==ds::ui::UIActionType::DialogueCancel) {
        // Source generic-dialog result0 is the No branch, not a successful Yes.
        if(solaire_dialogue_.choice())ok=solaire_dialogue_.choose(false,p);
        else {solaire_dialogue_.cancel();ok=true;}
    } else if(action.type==ds::ui::UIActionType::DialogueChoice && action.slot<2)
        ok=solaire_dialogue_.choose(action.slot==0,p);
    else if(action.type==ds::ui::UIActionType::DialogueAdvance && !solaire_dialogue_.choice())
        ok=solaire_dialogue_.advance(p,map.oscar_dialogue_bank.lineCount(before));
    else return false;
    if(ok) {
        publishSolaire(rt);
        if(p.quantity(100)>gifts)dualScreen(rt).postItemNotice({ds::ui::ItemSpace::Goods,100},1,4);
    }
    else dualScreen(rt).postMessage("Interaction could not be saved",3);
    logf("Solaire transition state=%u -> %u accepted=%u flags1000/1001=%u/%u gift11010591=%u lot50000000=%u soapstone100=%lu",
        before,solaire_dialogue_.state(),unsigned(ok),unsigned(p.flag(1000)),unsigned(p.flag(1001)),
        unsigned(p.flag(11010591)),unsigned(p.flag(50000000)),(unsigned long)p.quantity(100));
    saveProgression(rt,false);return true;
}
void BurgModule::interaction(GameRuntime& rt,RuntimeFrame& f) {
    useParishLever(rt,f);
    useSideLever(rt,f);
    useBellLever(rt,f);
    if(!peopled() || !gamePaused(rt))updateTalk(rt,f);
    auto& map=session(rt);
    // The module's own prompts go first; map.solaire_hint is still the last frame's here.
    const auto& A=map.actors;
    const bool offered=A.door_hint>=0 || A.ladder_hint>=0 || A.taurus_fog_hint || map.parish_gate.hint || map.side_gate.hint || map.parish_bell.hint ||
        map.solaire_hint || map.merchant_hint || map.talk_hint || map.source_object_hint || map.chest_loot_hint>=0 ||
        map.burg_treasure_hint>=0 || map.breakable_treasure_hint>=0 || A.map_treasure_hint>=0;
    if(peopled() && !gamePaused(rt) && attach(rt))updateScript(rt,f,offered || busy(rt));
    auto& p=persistentSession(rt).progression;
    auto& player=playerCharacter(rt);auto& ui=dualScreen(rt);
    map.solaire_hint=solaire_hint_=false;
    if(!uiReady(rt)||solaire_actor_<0)return;
    auto& a=map.actors.actors[solaire_actor_];const Vec3 point=actorFeet(&map.actors,solaire_actor_);
    const auto delta=point-player.position();const float distance=length(delta);
    // t101600 state6 uses the player's relative facing and <=2m. Existing
    // interaction helper also checks authoritative collision/visibility.
    const float facing=SolaireState::facing(player.yaw(),delta);
    if(solaire_dialogue_.active()) {
        if(!SolaireState::canTalk(p)||!a.aliveForGameplay()||distance>5||facing<-.5f||player.health()<=0) {
            solaire_dialogue_.cancel();publishSolaire(rt);
        }
        return;
    }
    if(player.state()==CharacterState::Acting||player.state()==CharacterState::Dead||player.state()==CharacterState::Climbing||ui.dialogueActive())return;
    // canInteractAt has a1.5m pickup policy. t101600 uses2m: retain the same
    // grounded/state/LOS contract with this source talk distance locally.
    SurfaceHit obstruction;
    solaire_hint_=solaire_ready_ && SolaireState::canTalk(p) && a.aliveForGameplay() && distance<=2 && facing>=.70710678f &&
        collision(rt).valid() && player.grounded() && std::fabs(delta.y)<=.8f &&
        (player.state()==CharacterState::Idle||player.moving());
    if(solaire_hint_ && distance>=.01f && collision(rt).raycast(player.position()+Vec3(0,.5f,0),delta*(1/distance),distance,&obstruction))
        solaire_hint_=false;
    map.solaire_hint=solaire_hint_;
    if(solaire_hint_ && (f.down&KEY_A) && map.actors.door_hint<0 && map.actors.ladder_hint<0) {
        if(solaire_dialogue_.interact(p))publishSolaire(rt);
        else ui.postMessage("Later Solaire quest dialogue is unavailable",3);
        f.down&=~KEY_A;f.held=0;f.cp.dx=f.cp.dy=0;combatInput(rt).clear();
    }
}

void BurgModule::initializeAlley(GameRuntime& rt) {
    auto& map=session(rt);auto& persistent=persistentSession(rt);auto& player=playerCharacter(rt);
    auto& A=map.actors;
    for(int i=0;i<A.actor_count;++i)if(A.actors[i].progression_key==burg_encounter::kActivation.entity) {
        A.actors[i].event_controlled=!persistent.progression.flag(burg_encounter::kActivation.event);
        logf("Burg population source event=%lu entity=%lu initial_AI=%u region=%lu distance=%.6f",
             (unsigned long)burg_encounter::kActivation.event,(unsigned long)burg_encounter::kActivation.entity,
             unsigned(!A.actors[i].event_controlled),(unsigned long)burg_encounter::kActivation.region,
             burg_encounter::kActivation.distance);
    }
    map.burg_alley.load(persistent.progression);
    map.burg_ambush_actor=map.burg_ambush_door=-1;map.burg_ambush_ready=false;
    for(int i=0;i<A.actor_count;++i)if(A.actors[i].entity_id==int(BurgAlleyEvent::kActor))map.burg_ambush_actor=i;
    for(uint32_t i=0;i<A.doors.count();++i)if(!strcmp(A.world.name(A.doors.handle(int(i))),"o1318_01"))map.burg_ambush_door=int(i);
    if(map.burg_ambush_actor<0 || map.burg_ambush_door<0) {
        logf("Burg11010111 unavailable: actor=%d door=%d; no collision bypass",map.burg_ambush_actor,map.burg_ambush_door);return;
    }
    auto& actor=A.actors[map.burg_ambush_actor];const auto& data=A.models[actor.model].data;
    const auto door=A.doors.handle(map.burg_ambush_door);const auto door_anim=A.world.animation(door);
    const auto* source=A.original_ai.data();Vec3 anchor;bool inside=false;
    map.burg_ambush_ready=animationIndex(data,7000)>=0 && A.anim.findClip(A.anim.modelOf(door_anim),2)>=0 &&
        A.doors.collisionPart(map.burg_ambush_door)>=0 && source && source->point(BurgAlleyEvent::kAnchor,anchor) &&
        source->contains(BurgAlleyEvent::kTrigger,player.position(),inside);
    A.doors.close(map.burg_ambush_door);
    if(map.burg_alley.restoreOpen() && !A.doors.openSource(map.burg_ambush_door,2,true))map.burg_ambush_ready=false;
    actor.event_controlled=!map.burg_alley.aiEnabled();
    logf("Burg11010111 load ready=%u actor=%d object=%d event=%u object_flag=%u AI=%u collision=%u",unsigned(map.burg_ambush_ready),
        map.burg_ambush_actor,map.burg_ambush_door,unsigned(persistent.progression.flag(BurgAlleyEvent::kEvent)),
        unsigned(persistent.progression.flag(BurgAlleyEvent::kObjectState)),unsigned(!actor.event_controlled),
        unsigned(map.world.partEnabled(unsigned(A.doors.collisionPart(map.burg_ambush_door)))));
}

void BurgModule::initializePassageAmbush(GameRuntime& rt) {
    auto& A=session(rt).actors;const auto& src=gameplay::ParishPassageAmbush::kSource;
    passage_ambush_.reset();passage_ambush_actor_=-1;
    for(int i=0;i<A.actor_count;++i)if(A.actors[i].progression_key==src.entity)passage_ambush_actor_=i;
    const int ai=passage_ambush_actor_>=0 ? enemyAiForActor(&A,passage_ambush_actor_) : -1;
    const auto* data=A.original_ai.data();Vec3 nest;bool inside=false;
    passage_ambush_ready_=ai>=0 && data && data->point(src.nest_region,nest) &&
        data->contains(src.wake_region,nest,inside) && data->contains(src.nest_trigger,nest,inside);
    if(ai>=0) {
        A.actors[passage_ambush_actor_].event_controlled=passage_ambush_ready_;
        A.enemy_ai[ai].event_request[0]=0;A.enemy_ai[ai].nest_set=false;
    }
    logf("Parish11015112 load ready=%u actor=%d AI=%u",unsigned(passage_ambush_ready_),passage_ambush_actor_,
         unsigned(passage_ambush_actor_>=0 && !A.actors[passage_ambush_actor_].event_controlled));
}

void BurgModule::updatePassageAmbush(GameRuntime& rt) {
    if(!passage_ambush_ready_ || passage_ambush_.phase()==gameplay::ParishPassageAmbush::Phase::Complete)return;
    auto& A=session(rt).actors;auto& player=playerCharacter(rt);
    const auto& src=gameplay::ParishPassageAmbush::kSource;
    auto& actor=A.actors[passage_ambush_actor_];
    const int ai=enemyAiForActor(&A,passage_ambush_actor_);
    if(ai<0 || !actor.aliveForGameplay())return;
    const auto* data=A.original_ai.data();bool wake=false,nest=false;
    data->contains(src.wake_region,player.position(),wake);
    data->contains(src.nest_trigger,player.position(),nest);
    // Source Attacked observes the real accepted player contact, including a guarded hit.
    const uint8_t command=passage_ambush_.tick(actor.attacked_by_player,wake,nest);
    if(!command)return;
    auto& enemy=A.enemy_ai[ai];
    actor.event_controlled=!passage_ambush_.aiEnabled();
    if(command&gameplay::ParishPassageAmbush::SetNest)enemy.nest_set=data->point(src.nest_region,enemy.nest);
    // ReplanAI: drop the current plan so the next decision reads the new command (port: a
    // controller reset, which also re-acquires the player after its reaction delay).
    enemy.event_request[0]=passage_ambush_.eventRequest();enemy.controller.reset(enemy.nest_set ? enemy.nest : actor.home);
    logf("Parish11015112 command=%u phase=%u attacked=%u wake=%u nest=%u request=%d player=(%.6f %.6f %.6f)",
         unsigned(command),unsigned(passage_ambush_.phase()),unsigned(actor.attacked_by_player),unsigned(wake),unsigned(nest),
         enemy.event_request[0],player.position().x,player.position().y,player.position().z);
}

void BurgModule::updateAlley(GameRuntime& rt, float dt) {
    auto& map=session(rt);auto& persistent=persistentSession(rt);auto& player=playerCharacter(rt);
    const auto& gate=burg_encounter::kActivation;
    for(int i=0;i<map.actors.actor_count;++i)if(map.actors.actors[i].progression_key==gate.entity) {
        auto& actor=map.actors.actors[i];
        if(persistent.progression.flag(gate.event)){actor.event_controlled=false;break;}
        actor.event_controlled=true;
        bool region=false;
        const auto* data=map.actors.original_ai.data();
        if(data)data->contains(gate.region,player.position(),region);
        const Vec3 delta=player.position()-actorFeet(&map.actors,i);
        const bool near=dot(delta,delta)<=gate.distance*gate.distance;
        if(actor.aliveForGameplay() && (region || near || actor.attacked_by_player) && persistent.progression.setFlag(gate.event)) {
            actor.event_controlled=false;
            logf("Burg population source event=%lu entity=%lu EnableAI region=%u near=%u attacked=%u player=(%.7f %.7f %.7f)",
                 (unsigned long)gate.event,(unsigned long)gate.entity,unsigned(region),unsigned(near),unsigned(actor.attacked_by_player),
                 player.position().x,player.position().y,player.position().z);
        }
        break;
    }
    if(!map.burg_ambush_ready)return;
    auto& A=map.actors;auto& actor=A.actors[map.burg_ambush_actor];
    const auto actor_anim=A.world.animation(actor.ch);const auto& data=A.models[actor.model].data;
    bool inside=false;A.original_ai.data()->contains(BurgAlleyEvent::kTrigger,player.position(),inside);
    // Source Attacked observes the real accepted player contact, including a guarded hit.
    const bool attacked=actor.attacked_by_player;
    const auto previous_phase=map.burg_alley.phase();
    const uint8_t command=map.burg_alley.tick(dt,inside,attacked,true,
        A.doors.state(map.burg_ambush_door)==DoorState::Open,persistent.progression);
    if(command&BurgAlleyEvent::ActorKick) {
        Vec3 anchor;A.original_ai.data()->point(BurgAlleyEvent::kAnchor,anchor);
        CharTransform transform;A.world.getTransform(actor.ch,&transform);transform.position=anchor;
        // EMEVD Move(short_move=True) targets region1012171; this is the NPC,
        // never the player. The destination is the source region placement.
        quatFromYaw(burg_ambush_source::kAnchorYaw,transform.rotation);
        A.world.setTransform(actor.ch,transform);A.combat.setPosition(actor.combat,anchor);
        AnimPlayParams p;p.loop=AnimLoop::Once;A.anim.setForcedLod(actor_anim,0);
        if(!A.anim.play(actor_anim,animationIndex(data,7000),p))map.burg_alley.fail();
        logf("Burg11010111 trigger region=%u attacked=%u player=(%.6f %.6f %.6f) NPC Move1012171=(%.6f %.6f %.6f) source_clip=7000",unsigned(inside),unsigned(attacked),
            player.position().x,player.position().y,player.position().z,anchor.x,anchor.y,anchor.z);
    }
    if(command&BurgAlleyEvent::ObjectKick) {
        if(!A.doors.openSource(map.burg_ambush_door,2))map.burg_alley.fail();
        logf("Burg11010111 object1011318 source_clip=2 after Wait(0.2); collision retained until completion");
    }
    if(command&BurgAlleyEvent::Opened) {
        const auto h=A.world.animation(A.doors.handle(map.burg_ambush_door));
        AnimClipInfo info;A.anim.clipInfo(A.anim.modelOf(h),A.anim.clip(h),&info);
        logf("Burg11010111 object1011318 source_clip=%lu completed; collision=off flag61010518=1",(unsigned long)info.id);
    }
    if(command&BurgAlleyEvent::ObjActRestored)
        logf("Burg11010111 Wait(4) complete: source enables ObjAct1318 indices2/3; native reverse-closing interaction remains unsupported");
    if(previous_phase!=BurgAlleyEvent::Phase::Failed && map.burg_alley.phase()==BurgAlleyEvent::Phase::Failed)
        logf("Burg11010111 failed: source animation/flag admission rejected; no collision bypass or forced completion");
    const int clip=A.anim.clip(actor_anim);
    actor.event_controlled=!map.burg_alley.aiEnabled() || (clip>=0 && data.anims[clip].id==7000 &&
        !A.anim.finished(actor_anim) && actor.react<=0 && !actor.dead);
    if(!actor.event_controlled)A.anim.setForcedLod(actor_anim,-1);
}
namespace {
bool taurusRegion(const Actors& a,uint32_t id,Vec3 p) {
    bool inside=false;return a.original_ai.data() && a.original_ai.data()->contains(id,p,inside) && inside;
}
Vec3 taurusRetryFeet(const BossActor& boss) {
    // Original entrance endpoint, not an authored warp. Used only for initial retry placement.
    (void)boss;
    return Vec3(taurus_source::kRetry[0],taurus_source::kRetry[1],taurus_source::kRetry[2]);
}
}
void BurgModule::initializeTaurus(GameRuntime& rt) {
    auto& map=session(rt);
    auto& a=map.actors;if(!a.taurus_boss.active())return;
    SourceBossProfile p;p.hp=area_strength::kTaurus.hp;p.turn_rate=taurus_source::kTurnRate;
    p.standby=9001;p.entrance=9061;p.source_only=true;p.point_body_radius=taurus_source::kRadius;
    if(!a.taurus_controller.configureSource(p) ||
       !a.taurus_ai.attachSource(a.original_ai,a.taurus_controller,world_maps::name(world_maps::Burg),1010700,225000,225000)) {
        logf("Taurus original AI binding failed: %s; encounter disabled",a.original_ai.error());
        a.taurus_boss.setHittable(false);a.taurus_boss.setAttacksEnabled(false);return;
    }
    if(map.navmesh.valid() && !a.taurus_nav_query.init(&map.navmesh,512))
        logf("Taurus navigation allocation failed; collision remains authoritative");
    resetTaurus(rt);
    logf("Taurus original provider bound: entity=1010700 goal=225000 think=225000; source-only shared boss FSM");
}
void BurgModule::resetTaurus(GameRuntime& rt) {
    auto& map=session(rt);
    auto& persistent=persistentSession(rt);
    auto& a=map.actors;if(!a.taurus_boss.active())return;
    flushTaurusTrace(rt);a.taurus_steps=0;a.taurus_replans=0;a.taurus_wall_normal={};
    a.taurus_health_feedback.reset();
    a.taurus_boss.stopAttacks();a.taurus_hud=a.taurus_hit=a.taurus_blocked=a.taurus_attacked=a.taurus_on_ground=a.taurus_anchor_support=false;
    const bool defeated=persistent.progression.flag(taurus_source::kDefeated);
    a.taurus_event_clip=0;a.taurus_event_time=-1;a.taurus_death_sound=false;a.taurus_controller.reset(defeated);a.taurus_nav_path={};a.taurus_nav_point=0;a.taurus_nav_retry=0;
    a.world.setVisible(a.taurus_boss.handle(),!defeated);
    a.taurus_boss.setHittable(!defeated);a.taurus_boss.setAttacksEnabled(false);
    if(defeated)return;
    a.taurus_controller.enterEncounter();
    a.taurus_boss.setPlacement(Vec3(taurus_source::kHome[0],taurus_source::kHome[1],taurus_source::kHome[2]),taurus_source::kYaw);
    a.taurus_boss.playClip(9001,true,0);
    if(persistent.progression.flag(taurus_source::kEntranceSeen)) {
        a.taurus_boss.setPlacement(taurusRetryFeet(a.taurus_boss),taurus_source::kYaw);
        a.taurus_controller.resumeSourceEncounter();a.taurus_boss.playClip(0,true,0);
    }
    logf("Taurus reset hp=%.0f entered=%u linear=%lu heap=%lu",a.taurus_controller.hp(),unsigned(persistent.progression.flag(taurus_source::kEntranceSeen)),(unsigned long)linearSpaceFree(),(unsigned long)mallinfo().uordblks);
}
void BurgModule::updateTaurusBefore(GameRuntime& rt,float dt) {
    auto& map=session(rt);
    auto& persistent=persistentSession(rt);
    auto& player=playerCharacter(rt);
    auto& ui=dualScreen(rt);
    const bool ui_ready=uiReady(rt);
    auto& a=map.actors;if(!a.taurus_boss.active() || !a.taurus_controller.active())return;
    a.taurus_dt=dt;a.taurus_steps+=uint64_t(std::lround(dt/FixedStep::kStep));
    const auto clip=a.taurus_boss.clipState();
    if(a.taurus_boss.falling() && a.taurus_controller.hp()>0) {
        // An unsupported body cannot admit another grounded GOAL or apply an
        // attack's locomotion. Keep the source owner; resume after real support.
        a.taurus_command={};a.taurus_boss.setAttacksEnabled(false);
        a.taurus_hud=a.taurus_controller.healthBarVisible() && taurusRegion(a,1012890,player.position());
        return;
    }
    // Original EMEVD11015386: source-authored jump-start anchors, triggered by
    // TAE231 markers700/710. Never used as a blocked-movement recovery.
    if(clip.clip>=0 && a.taurus_boss.data()) {
        const auto& data=*a.taurus_boss.data();const auto& animation=data.anims[clip.clip];
        const float previous=a.taurus_event_clip==clip.anim_id?a.taurus_event_time:-1;
        const dsf::TaeEvent* events=characterClipEvents(data,uint32_t(clip.clip));
        for(unsigned i=0;events && i<animation.event_count;++i) {
            const auto& e=events[i];if(e.type!=231 || e.param_size<4 || !(e.start>previous && e.start<=clip.time))continue;
            int32_t marker;std::memcpy(&marker,e.params,4);const uint32_t region=marker==700?1012741:marker==710?1012740:0;
            Vec3 point;if(region && a.original_ai.data()->point(region,point)) {
                a.taurus_boss.setPlacement(point,a.taurus_boss.yaw());
                a.taurus_anchor_support=true;
                logf("Taurus source event=11015386 TAE231=%ld region=%lu anchor=(%.4f %.4f %.4f)",(long)marker,(unsigned long)region,point.x,point.y,point.z);
            }
        }
        a.taurus_event_clip=clip.anim_id;a.taurus_event_time=clip.time;
    }
    if(a.taurus_controller.state()==AsylumDemonState::Standby && player.health()>0 && (a.taurus_attacked || taurusRegion(a,1012701,player.position()))) {
        if(a.taurus_controller.beginEntrance() && a.taurus_boss.playClip(9061,false,0)) {
            persistent.progression.setFlag(11010005);
            logf("Taurus source activation event=11015382 region=1012701 clip=9061 linear=%lu heap=%lu",(unsigned long)linearSpaceFree(),(unsigned long)mallinfo().uordblks);
        }
    }
    a.taurus_attacked=false;
    if(!persistent.progression.flag(taurus_source::kBattle) && taurusRegion(a,1012896,player.position())) {
        persistent.progression.setFlag(taurus_source::kBattle);
        logf("Taurus battle event=11015383 region=1012896");
    }
    AsylumDemonInput in;in.dt=dt;in.boss_feet=a.taurus_boss.feet();in.boss_yaw=a.taurus_boss.yaw();in.player_feet=player.position();
    in.player_alive=player.health()>0;in.player_in_arena=taurusRegion(a,1012890,in.player_feet);
    in.clip_id=clip.anim_id;in.clip_time=clip.time;in.clip_finished=clip.finished;
    in.health_ratio=a.taurus_controller.hp()/a.taurus_controller.maxHp();
    in.target_distance_known=sourceAttackDistance(in.player_feet-in.boss_feet,taurus_source::kRadius,player.settings().radius,in.target_distance);
    const auto gap=in.player_feet-in.boss_feet;
    in.target_distance_xz=std::fmax(0.f,std::sqrt(gap.x*gap.x+gap.z*gap.z)-taurus_source::kRadius-player.settings().radius);
    in.source_combo=clip.clip>=0 && sourceActionFlag(*a.taurus_boss.data(),unsigned(clip.clip),clip.time,23);
    in.attack_hit=a.taurus_hit;a.taurus_hit=false;in.movement_blocked=a.taurus_blocked;
    in.backstep_available=a.taurus_boss.hasClip(701);in.run_available=a.taurus_boss.hasClip(500);
    in.player_attacking=a.attack.swing>=0;in.player_attack_serial=a.attack.serial();in.player_using_item=playerUsingItem(rt);
    a.taurus_nav_retry=std::fmax(0.f,a.taurus_nav_retry-dt);
    Vec3 destination;
    const bool navigating=a.taurus_controller.sourceMovementTarget(in.player_feet,&destination) && a.taurus_nav_query.maxNodes();
    if(navigating && a.taurus_blocked) {
        NavFilter filter;filter.allow_drop=filter.allow_ladder=filter.allow_unknown=false;
        if(a.taurus_nav_retry<=0) {
            ++a.taurus_replans;
            a.taurus_nav_retry=1.f;NavPoint start,goal;
            a.taurus_nav_path={};a.taurus_nav_point=0;
            if(map.navmesh.nearestPoly(in.boss_feet,2,filter,&start) && map.navmesh.nearestPoly(destination,2,filter,&goal)) {
                a.taurus_nav_query.findPath(start,goal,filter,&a.taurus_nav_path,256);
                if(a.taurus_nav_path.point_count>1)a.taurus_nav_point=1;
                logf("Taurus blocked Approach path status=%s points=%lu nodes=%lu",navStatusString(a.taurus_nav_path.status),(unsigned long)a.taurus_nav_path.point_count,(unsigned long)a.taurus_nav_path.nodes);
            }
        }
        // Keep the native Approach alive only while it has an actual path alternative.
        // Collision still resolves every root displacement and remains authoritative.
        if(a.taurus_nav_point && a.taurus_nav_point<a.taurus_nav_path.point_count)in.movement_blocked=false;
    }
    a.taurus_ai.advance(dt);a.taurus_command=a.taurus_controller.update(in);
    auto& cmd=a.taurus_command;
    if(a.taurus_controller.sourceMovementTarget(in.player_feet,&destination)) {
        Vec3 heading=destination-in.boss_feet;heading.y=0;
        if(a.taurus_nav_point && a.taurus_nav_point<a.taurus_nav_path.point_count) {
            Vec3 gap=a.taurus_nav_path.points[a.taurus_nav_point]-in.boss_feet;gap.y=0;
            if(length(gap)<.7f)++a.taurus_nav_point;
            else {
                heading=gap;
                const float error=std::remainder(std::atan2(gap.x,gap.z)-in.boss_yaw,6.283185307f);
                cmd.turn=std::fmax(-taurus_source::kTurnRate*dt,std::fmin(taurus_source::kTurnRate*dt,error));
            }
        }
        // NVM waypoints describe a centre path, not clearance of the source
        // 1.5m body. Preserve the GOAL target and source turn rate, but steer
        // along an actual wall contact instead of repeatedly driving into it.
        // The capsule mover still admits/resolves every root displacement.
        const float into=dot(heading,a.taurus_wall_normal);
        if(a.taurus_blocked && into<0) {
            heading=heading-a.taurus_wall_normal*into;
            if(dot(heading,heading)>0) {
                const float error=std::remainder(std::atan2(heading.x,heading.z)-in.boss_yaw,6.283185307f);
                cmd.turn=std::clamp(error,-taurus_source::kTurnRate*dt,taurus_source::kTurnRate*dt);
            }
        }
    } else {a.taurus_nav_point=0;a.taurus_nav_path.point_count=0;}
    if(cmd.stop_attacks || cmd.interrupt!=AsylumBossInterrupt::None)a.taurus_boss.stopAttacks();
    a.taurus_boss.setAttacksEnabled(cmd.enable_attacks);a.taurus_boss.setHittable(cmd.enable_hittable || a.taurus_controller.state()==AsylumDemonState::Standby || a.taurus_controller.state()==AsylumDemonState::Entrance);
    if(cmd.play_clip) {
        const bool ok=a.taurus_boss.playClip(cmd.clip_id,cmd.loop,cmd.fade);
        logf("Taurus animation from=%lu to=%lu started=%u state=%s goal=%lu hp=%.2f linear=%lu heap=%lu",(unsigned long)clip.anim_id,(unsigned long)cmd.clip_id,unsigned(ok),asylumDemonStateName(a.taurus_controller.state()),(unsigned long)a.taurus_controller.sourceGoal(),a.taurus_controller.hp(),(unsigned long)linearSpaceFree(),(unsigned long)mallinfo().uordblks);
    }
    if(clip.anim_id==9061 && clip.finished && a.taurus_controller.state()==AsylumDemonState::Idle && !persistent.progression.flag(taurus_source::kEntranceSeen))persistent.progression.setFlag(taurus_source::kEntranceSeen);
    a.taurus_hud=a.taurus_controller.healthBarVisible() && in.player_in_arena;
    if(a.taurus_controller.state()==AsylumDemonState::Dying && clip.anim_id==2200 && clip.time>=1 && !a.taurus_death_sound) {
        // EMEVD11010901 Wait(1) / SoundType.s_SFX=5. Missing definitions stay diagnostic.
        pushSound(&a,TaeSoundCue{5,777777777},a.taurus_boss.feet(),2200,"Taurus EMEVD11010901",0);
        a.taurus_death_sound=true;
    }
    if(cmd.victory && finishTaurusEncounter(persistent.progression,a.taurus_boss.feet())) {
        // The existing victory transaction remains the only reward/save owner.
        // EMEVD11010901 disables both objects after enabling the completion flag.
        synchronizeFogBarriers(rt);
        a.taurus_hud=false;logf("Taurus victory event=11010901 GameArea=1010700 souls=%lu total=%lu; save revision=%lu",(unsigned long)taurus_source::kSouls,(unsigned long)persistent.progression.souls(),(unsigned long)persistent.progression.revision());
        if(ui_ready)ui.postMessage("VICTORY ACHIEVED",5);
    }
    if(a.taurus_ai.error() && !a.taurus_error){a.taurus_error=true;logf("Taurus unsupported source action: %s",a.taurus_ai.error());}
}
void BurgModule::updateTaurusAfter(GameRuntime& rt) {
    auto& map=session(rt);
    auto& player=playerCharacter(rt);
    auto& cfg=config(rt);
    const uint32_t frame=frameNumber(rt);
    auto& a=map.actors;if(!a.taurus_boss.active() || !a.taurus_controller.active())return;
    UprightBody body{player.position(),player.settings().radius,player.settings().height};BossMoveInput move;
    move.ground_radius=taurus_source::kRadius;
    move.clip_space_root=true;
    NavFilter walking;walking.allow_drop=walking.allow_ladder=walking.allow_unknown=false;NavPoint support;
    if(map.navmesh.nearestPoly(a.taurus_boss.feet(),2,walking,&support)) {
        move.ground_reference_known=true;move.ground_reference_y=support.pos.y;
    }
    move.bodies=&body;move.body_count=1;move.turn=a.taurus_command.turn;
    const auto clip=a.taurus_boss.clipState();
    // EMEVD's region origin is below the real floor. Resolve the source short
    // Move's initial terrain contact once, before takeoff. The remaining jump
    // uses its original vertical root track; no endpoint correction is authored.
    const bool source_anchor=a.taurus_anchor_support;
    move.follow_ground=source_anchor || (clip.anim_id!=9061 && clip.anim_id!=3008 && clip.anim_id!=3009);
    // The entrance and tower jumps retain their authored vertical tracks. The
    // ordinary body uses the existing engine gravity, not a new boss multiplier.
    move.fall_on_unsupported=a.taurus_controller.state()!=AsylumDemonState::Standby &&
        a.taurus_controller.state()!=AsylumDemonState::Entrance;
    move.fall_dt=a.taurus_dt;move.gravity=player.settings().gravity;move.terminal_speed=player.settings().terminal_speed;
    const bool was_falling=a.taurus_boss.falling();
    if(was_falling){move.root_motion=false;move.turn=0;}
    a.taurus_anchor_support=false;
    LargeBodyDiagnostics diagnostic;
    if(cfg.combat_log)move.diagnostics=&diagnostic;
    move.keep_to_floor=bossWalks(clip.anim_id);
    const Vec3 before=a.taurus_boss.feet();
    const auto result=a.taurus_boss.update(map.col_query.valid()?&map.col_query:nullptr,CollisionFilter(),move);
    a.taurus_blocked=result.move.blocked;
    a.taurus_on_ground=result.move.on_ground;
    a.taurus_wall_normal=result.move.wall_normal;
    if(cfg.combat_log && was_falling!=result.falling)
        logf("Taurus fall transition frame=%lu step=%llu falling=%u grounded=%u before=(%.7f %.7f %.7f) after=(%.7f %.7f %.7f) velocity_y=%.7f contact=%u triangle=%lu part=%u normal=(%.7f %.7f %.7f)",
             (unsigned long)frame,(unsigned long long)a.taurus_steps,unsigned(result.falling),unsigned(result.move.on_ground),
             before.x,before.y,before.z,a.taurus_boss.feet().x,a.taurus_boss.feet().y,a.taurus_boss.feet().z,
             a.taurus_boss.verticalSpeed(),unsigned(result.gravity_hit),(unsigned long)result.gravity_contact.surface.triangle,
             result.gravity_contact.surface.part,result.gravity_contact.normal.x,result.gravity_contact.normal.y,result.gravity_contact.normal.z);
    const auto lethal=map.fall_triggers.crossing(before,a.taurus_boss.feet());
    if((lethal.part>=0 || fellOutOfWorld(a.taurus_boss.fallHeight(),a.taurus_boss.fallSeconds()) || result.landed>=kFallDeadly) &&
       a.taurus_controller.killByEnvironment()) {
        a.taurus_boss.stopAttacks();a.taurus_boss.setAttacksEnabled(false);a.taurus_boss.setHittable(false);
        const bool started=a.taurus_boss.playClip(2200,false,0);
        logf("Taurus source lethal surface frame=%lu part=%s hit_filter=%u fraction=%.7f from=(%.7f %.7f %.7f) to=(%.7f %.7f %.7f) death2200=%u; rewards await original death completion",
             (unsigned long)frame,lethal.part>=0?map.coll.parts[lethal.part].name:"none",unsigned(lethal.filter),lethal.fraction,
             before.x,before.y,before.z,a.taurus_boss.feet().x,a.taurus_boss.feet().y,a.taurus_boss.feet().z,unsigned(started));
    }
    if(source_anchor)logf("Taurus source anchor terrain contact support=%u y=%.7f feet=%.7f %.7f %.7f",unsigned(result.move.on_ground),result.move.ground_height,a.taurus_boss.feet().x,a.taurus_boss.feet().y,a.taurus_boss.feet().z);
    if(cfg.combat_log) {
        TaurusMovementSample s;s.frame=frame;s.step=a.taurus_steps;s.dt=a.taurus_dt;
        s.clip=clip.anim_id;s.time=clip.time;s.before=before;s.after=a.taurus_boss.feet();
        s.yaw=a.taurus_boss.yaw();s.radius=taurus_source::kRadius;s.height=taurus_source::kHeight;
        s.state=unsigned(a.taurus_controller.state());s.goal=a.taurus_command.source_goal?a.taurus_command.source_goal:a.taurus_controller.sourceGoal();
        s.completion=unsigned(a.taurus_command.source_event);s.player=player.position();s.grounded=player.grounded();
        s.boss_grounded=result.move.on_ground;s.player_hp=player.health();s.player_sp=player.stamina();s.boss_hp=a.taurus_controller.hp();
        s.decisions=a.taurus_ai.decisions();s.model_resident=a.taurus_boss.active() && a.taurus_boss.data();
        s.linear_free=linearSpaceFree();s.heap_used=mallinfo().uordblks;
        s.root=result.root_delta;s.blocked=result.move.blocked;s.physical=diagnostic;
        s.has_destination=a.taurus_controller.sourceMovementTarget(s.player,&s.destination);
        s.nav_status=a.taurus_nav_path.status;s.path_count=a.taurus_nav_path.point_count;
        s.segment=a.taurus_nav_point;s.replans=a.taurus_replans;
        if(a.taurus_nav_path.poly_count){s.start_poly=a.taurus_nav_path.polys[0];s.end_poly=a.taurus_nav_path.polys[a.taurus_nav_path.poly_count-1];}
        for(unsigned i=0;i<std::min<uint32_t>(s.path_count,8u);++i)s.points[i]=a.taurus_nav_path.points[i];
        const uint32_t regions[]={1012740,1012741,1012742,1012743};
        for(unsigned i=0;i<4;++i){if(taurusRegion(a,regions[i],s.after))s.boss_regions|=uint8_t(1u<<i);if(taurusRegion(a,regions[i],s.player))s.player_regions|=uint8_t(1u<<i);}
        for(unsigned i=0;i<diagnostic.sweep_count;++i)if(diagnostic.sweeps[i].contact){
            const auto part=diagnostic.sweeps[i].hit.surface.part;
            if(part<map.coll.part_count)std::snprintf(s.part,sizeof(s.part),"%s",map.coll.parts[part].name);
            break;
        }
        a.taurus_trace.add(s);
    }
    if(result.attack_hits)logf("Taurus TAE contacts clip=%lu t=%.4f contacts=%lu",(unsigned long)clip.anim_id,clip.time,(unsigned long)result.attack_hits);
}
void BurgModule::flushTaurusTrace(GameRuntime& rt) {
    auto& map=session(rt);
    auto& trace=map.actors.taurus_trace;if(!trace.count())return;
    logf("Taurus movement trace count=%u events=%u overwritten=%u capacity=%u pinned_capacity=%u bytes=%lu; source_hit_filter=MSB_JOIN clearance=UNKNOWN LOS=UNKNOWN",trace.count(),trace.events(),trace.overwritten(),trace.kCapacity,trace.kMilestones,(unsigned long)sizeof(trace));
    auto emit=[&](const TaurusMovementSample& s,const char* kind) {
        logf("Taurus move kind=%s frame=%lu step=%llu dt=%.7f state=%lu goal=%lu completion=%lu clip=%lu time=%.7f yaw=%.7f radius=%.4f height=%.4f blocked=%u part=%s",kind,(unsigned long)s.frame,(unsigned long long)s.step,s.dt,(unsigned long)s.state,(unsigned long)s.goal,(unsigned long)s.completion,(unsigned long)s.clip,s.time,s.yaw,s.radius,s.height,unsigned(s.blocked),s.part);
        logf("Taurus move pose before=(%.7f %.7f %.7f) after=(%.7f %.7f %.7f) player=(%.7f %.7f %.7f) grounded=%u regions=%u/%u root=(%.7f %.7f %.7f) applied=(%.7f %.7f %.7f)",s.before.x,s.before.y,s.before.z,s.after.x,s.after.y,s.after.z,s.player.x,s.player.y,s.player.z,unsigned(s.grounded),s.boss_regions,s.player_regions,s.root.x,s.root.y,s.root.z,s.physical.applied.x,s.physical.applied.y,s.physical.applied.z);
        logf("Taurus move requested=(%.7f %.7f %.7f) after_bodies=(%.7f %.7f %.7f)",s.physical.requested.x,s.physical.requested.y,s.physical.requested.z,s.physical.after_bodies.x,s.physical.after_bodies.y,s.physical.after_bodies.z);
        const Vec3 velocity=s.dt>0?(s.after-s.before)*(1.f/s.dt):Vec3{};
        logf("Taurus move observed velocity=(%.7f %.7f %.7f) boss_grounded=%u player_HP=%.7f SP=%.7f boss_HP=%.7f Lua_decisions=%lu model_CPU_resident=%u linear_free=%lu heap_used=%lu",
            velocity.x,velocity.y,velocity.z,unsigned(s.boss_grounded),s.player_hp,s.player_sp,s.boss_hp,(unsigned long)s.decisions,unsigned(s.model_resident),(unsigned long)s.linear_free,(unsigned long)s.heap_used);
        logf("Taurus move nav status=%s polys=%ld/%ld points=%lu segment=%lu replans=%lu target=%u destination=(%.7f %.7f %.7f) support=%u y=%.7f tri=%lu part=%u normal=(%.7f %.7f %.7f)",navStatusString(s.nav_status),(long)s.start_poly,(long)s.end_poly,(unsigned long)s.path_count,(unsigned long)s.segment,(unsigned long)s.replans,unsigned(s.has_destination),s.destination.x,s.destination.y,s.destination.z,unsigned(s.physical.supported),s.physical.support.height,(unsigned long)s.physical.support.surface.triangle,s.physical.support.surface.part,s.physical.support.normal.x,s.physical.support.normal.y,s.physical.support.normal.z);
        for(unsigned i=0;i<std::min<uint32_t>(s.path_count,8u);++i)logf("Taurus move navpoint index=%u point=(%.7f %.7f %.7f)",i,s.points[i].x,s.points[i].y,s.points[i].z);
        for(unsigned i=0;i<s.physical.sweep_count;++i){const auto& c=s.physical.sweeps[i];const auto& h=c.hit;
            logf("Taurus move sweep=%u a=(%.7f %.7f %.7f) b=(%.7f %.7f %.7f) delta=(%.7f %.7f %.7f) contact=%u TOI=%.7f penetration=%.7f",i,c.a.x,c.a.y,c.a.z,c.b.x,c.b.y,c.b.z,c.delta.x,c.delta.y,c.delta.z,unsigned(c.contact),h.fraction,h.penetration);
            logf("Taurus move contact sweep=%u triangle=%lu part=%u material=%u flags=%u normal=(%.7f %.7f %.7f) point=(%.7f %.7f %.7f)",i,(unsigned long)h.surface.triangle,h.surface.part,h.surface.material,h.surface.flags,h.normal.x,h.normal.y,h.normal.z,h.point.x,h.point.y,h.point.z);
        }
    };
    if(trace.firstBlock())emit(*trace.firstBlock(),"first-block");
    const char* milestones[]={"up-start","up-air","up-landed","upper-AI","down-start","down-air","down-landed","bridge-AI"};
    for(unsigned i=0;i<trace.kMilestones;++i)if(const auto* s=trace.milestone(i))emit(*s,milestones[i]);
    for(unsigned i=0;i<trace.count();++i)emit(trace.at(i),"tail");
    trace.clear();
}
} // namespace ds::runtime
