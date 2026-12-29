#include "game_runtime.h"
#include "gameplay/progression/optional_encounters.h"
#include "gameplay/progression/world_object_policy.h"
namespace ds::runtime {
using namespace ds::app;
void GameRuntime::initializeActors() {
    map_module_.bind(world_maps::id(cfg.map));
    map_module_.get().beforeActorsLoad(*this);
    map_.actors_acquired_ = true;
    map_.actors.player_hair=persistent_.progression.hair();
    map_.actors.player_face=persistent_.progression.face();
    loadActors(&map_.actors, &renderer, map_.map_dir, cfg, cerr == LoadError::None ? &map_.world : nullptr, &persistent_.progression);
    for(int i=0;i<map_.actors.actor_count;++i) {
        Actor& a=map_.actors.actors[i];
        if(!persistent_.progression.enemyDefeated(a.progression_key))continue;
        a.dead=true;a.health=0;
        map_.actors.combat.setEnabled(a.combat,false);
        map_.actors.world.setVisible(a.ch,false);
        const int ai=enemyAiForActor(&map_.actors,i);
        if(ai>=0)map_.actors.enemy_ai[ai].controller.markDead();
        logf("enemy entity=%ld remains defeated after save/reload",(long)a.progression_key);
    }
    map_.actors.asylum_boss_damage_scale = std::isfinite(cfg.boss_damage_scale) && cfg.boss_damage_scale > 0.0f
                                         ? cfg.boss_damage_scale : kNpcPhysicalScale;
    if (map_.actors.asylum_boss_spawned && !map_.actors.asylum_boss.hasClip(9000))
        logf("boss integration disabled: converted c2232 is missing source clip 9000");
    map_module_.get().actorsLoaded(*this);
    map_.source_object_action.load(persistent_.progression.flag(11010100));
    // What neither an ObjAct nor an action button of the source names answers nobody: the shutters of the lower Burg
    // (EMEVD 11010130 breaks them, on m10_03), o1290.
    if (!world_maps::is(cfg.map,world_maps::Asylum))
        for (uint32_t i=0;i<map_.actors.doors.count();++i)
            if (!WorldObjectPolicy::object(world_maps::id(cfg.map),map_.actors.world.name(map_.actors.doors.handle(int(i)))))
                map_.actors.doors.claimForEvent(int(i));
    for (uint32_t i=0;i<map_.actors.doors.count();++i) {
        const char* name=map_.actors.world.name(map_.actors.doors.handle(int(i)));
        const auto* binding=WorldObjectPolicy::object(world_maps::id(cfg.map),name);
        if (const auto* pull=binding && binding->kind==world_source::ObjectKind::Door?WorldObjectPolicy::pullSide(*binding):nullptr)
            map_.actors.doors.setPullSide(int(i),Vec3(pull->stand[0],pull->stand[1],pull->stand[2]),binding->player_clip+2);
        if (!binding || (binding->kind!=world_source::ObjectKind::Door &&
                         !ChestLifecycle::source(binding->map,binding->entity)) ||
            !WorldObjectPolicy::opened(*binding,persistent_.progression)) continue;
        const bool restored=map_.actors.doors.open(int(i),true);
        logf("world door restore map=%lu part=%s entity=%lu flag=%lu restored=%u collision_part=%d state=%u",
             (unsigned long)binding->map,name,(unsigned long)binding->entity,
             (unsigned long)binding->opened_flag,unsigned(restored),map_.actors.doors.collisionPart(int(i)),
             unsigned(map_.actors.doors.state(int(i))));
    }
    map_module_.get().worldObjectsRestored(*this);
    map_.actors.asylum_boss_controller.reset(persistent_.progression.flag(16));
    if(map_.actors.asylum_boss_spawned)
        logf("Asylum Demon locomotion: walk200=%u run500=%u; original root motion, speed=1; %s",
             unsigned(map_.actors.asylum_boss.hasClip(200)),unsigned(map_.actors.asylum_boss.hasClip(500)),
             map_.actors.asylum_boss.hasClip(500)?"source bWalk=false selects 500":"older assets: run requests retain walk fallback");
    if(map_.actors.asylum_boss_spawned && map_.actors.original_ai.records() && map_.actors.original_boss.attach(map_.actors.original_ai,map_.actors.asylum_boss_controller))
        logf("original AI: entity=1810800 goal=223200 original-script provider enabled");
    if (persistent_.progression.flag(16) && map_.actors.asylum_boss_spawned) {
        map_.actors.world.setVisible(map_.actors.asylum_boss.handle(), false);
        map_.actors.asylum_boss.setHittable(false);
        map_.actors.asylum_boss.setAttacksEnabled(false);
    } else if (map_.actors.asylum_boss_spawned && map_.actors.asylum_boss.hasClip(9000) && persistent_.progression.flag(11810314)) {
        // After the escape the constructor keeps 11810314: no entrance, the Demon waits on its nest.
        const bool prepared = map_.actors.asylum_boss_controller.enterEncounter() &&
                              resetAsylumDemonAfterPlayerDeath(map_.actors.asylum_boss_controller, map_.actors.asylum_boss,
                                                               map_.actors.world, map_.actors.asylum_boss_home,
                                                               map_.actors.asylum_boss_home_yaw, false,
                                                               map_.actors.asylum_boss_standby);
        logf("Asylum Demon after escape 11810312: %s at its MSB home",
             prepared ? "waiting" : "setup failed");
        if (!prepared) map_.actors.asylum_boss_controller.reset(false);
    } else if (map_.actors.asylum_boss_spawned && map_.actors.asylum_boss.hasClip(9000)) {
        // EMEVD 11810310 places the Demon at region 1812305 and loops 9000 while waiting
        // for region 1812996. Keep the source standby active from map entry; the ground
        // encounter trigger below starts 9060, with no guessed 2.5-second gameplay timer.
        const bool prepared = map_.actors.asylum_boss_controller.enterEncounter() &&
                              map_.actors.asylum_boss.setPlacement(map_.actors.asylum_boss_standby,
                                                              map_.actors.asylum_boss_home_yaw);
        if (prepared) {
            map_.actors.world.setVisible(map_.actors.asylum_boss.handle(), true);
            map_.actors.asylum_boss.playClip(9000, true, 0.0f);
            logf("Asylum Demon standby: entity 1810800 at source region 1812305, clip 9000; waiting for 1812996");
        } else {
            map_.actors.asylum_boss_controller.reset(false);
            logf("Asylum Demon standby setup failed; encounter remains unavailable");
        }
    }

}
}
