#include "asylum_module.h"
#include "runtime/game_runtime.h"
#include "gameplay/progression/optional_encounters.h"
namespace ds::runtime {
using namespace ds::app;
void AsylumModule::prepareVisuals(GameRuntime& rt,RuntimeFrame& frame) {
    const auto gates=gameplay::asylumFogVisibility(persistentSession(rt).progression,session(rt).actors.asylum_boss.clipState().anim_id);
    frame.fog_gates={2,{{1811991,gates.boss},{1811701,gates.cp1}}};
}
void AsylumModule::beforeActorsLoad(GameRuntime& rt) {
    auto& persistent=persistentSession(rt);
    if(!restoreOscarReturnState(persistent.progression))logf("Optional Oscar: source revisit transaction rejected: flag capacity");
    if(oscarVisitState(persistent.progression)==OscarVisitState::Hollow)
        logf("Optional Oscar6024: source revisit enabled; original Lua + PC equipment adapter; no synthetic Hollow replacement");
}
void AsylumModule::actorsLoaded(GameRuntime& rt) {
    auto& map=session(rt);auto& persistent=persistentSession(rt);
    // The third body with starting equipment lies there for the hunter, sorcerer, pyromancer and cleric (EMEVD 11810400
    // slots 5 to 8); the first two are there for everybody.
    const unsigned start_class=persistent.progression.sourceClass();
    for (uint32_t i=0;i<map.scene.data().part_count;++i)
        if (!strcmp(map.scene.data().parts[i].name,"o0500_0043")) map.scene.setPartHidden(i,start_class<5 || start_class>8);
    // Oscar's talk character is the c0000 MSB entity 6023 (c0000_0002), not
    // the return-visit Hollow Oscar c0000_0003 / entity6024. c0000.dsa
    // is also the selected player model and therefore has no ordinary MSB
    // instances; instantiate this one talk NPC from its exported source entity.
    bool oscar_loaded = false;
    for (int i = 0; i < map.actors.actor_count; ++i)
        oscar_loaded |= map.actors.actors[i].entity_id == 6023;
    int oscar_model = -1;
    for (int i = 0; i < map.actors.model_count; ++i)
        if (!strcmp(map.actors.models[i].name, "c0000")) oscar_model = i;
    const dsf::Entity* oscar_entity = nullptr;
    for (uint32_t i = 0; i < map.scene.data().entity_count; ++i) {
        const dsf::Entity& entity = map.scene.data().entities[i];
        if (entity.kind == dsf::kEntCharacter && entity.entity_id == 6023 &&
            !strcmp(entity.model, "c0000")) {
            oscar_entity = &entity;
            break;
        }
    }
    if (!oscar_loaded && oscar_model >= 0 && oscar_entity && map.actors.actor_count < kMaxActors) {
        const int idle = animationIndex(map.actors.models[oscar_model].data, kOscarDefaultAnimation);
        CharTransform transform{};
        transform.position = vec3(oscar_entity->pos);
        quatFromYaw(oscar_entity->yaw, transform.rotation);
        Actor& actor = map.actors.actors[map.actors.actor_count];
        actor.ch = map.actors.world.create(map.actors.models[oscar_model].world_model, transform);
        if (actor.ch) {
            map.actors.world.setName(actor.ch, "Oscar");
            actor.model = oscar_model;
            actor.instance = -1;
            actor.entity_id = 6023;actor.progression_key=6023;
            actor.clip = idle;
            actor.until = 1.0e9f;
            actor.combat = map.actors.combat.initialized()
                               ? map.actors.combat.add(CombatantDesc{0.35f, 1.7f, 1}, transform.position)
                               : -1;
            actor.health = 355.0f;
            actor.max_health=actor.health;
            actor.home = transform.position;
            actor.home_yaw = oscar_entity->yaw;
            actor.engaged = true;
            if (idle >= 0) {
                AnimPlayParams params;
                params.loop = AnimLoop::Loop;
                map.actors.anim.play(map.actors.world.animation(actor.ch), idle, params);
            }
            ++map.actors.actor_count;
            logf("Oscar talk actor 6023 instantiated from MSB %s at %.2f %.2f %.2f (c0000 clip=%lu)",
                 oscar_entity->name, transform.position.x, transform.position.y, transform.position.z,
                 (unsigned long)kOscarDefaultAnimation);
        }
    } else if (!oscar_loaded) {
        logf("Oscar talk actor 6023 unavailable: c0000 model=%d MSB entity=%s actor capacity=%d",
             oscar_model, oscar_entity ? oscar_entity->name : "missing", map.actors.actor_count < kMaxActors);
    }
    const bool return_visit = firstAsylumJourneyCompleted(persistent.progression);
    uint32_t phase_hidden = 0;
    for (int i = 0; i < map.actors.actor_count; ++i) {
        Actor& actor = map.actors.actors[i];
        actor.visit_enabled=asylumCharacterEnabledForVisit(actor.entity_id, return_visit) &&
                            oscarActorEnabled(persistent.progression,actor.entity_id);
        if (actor.visit_enabled) continue;
        map.actors.combat.setEnabled(actor.combat,false);
        map.actors.anim.stop(map.actors.world.animation(actor.ch));
        if (map.actors.world.setVisible(actor.ch, false)) ++phase_hidden;
    }
    logf("Asylum visit phase: %s; source event 11810350 filtered %lu inactive character instances",
         return_visit ? "return" : "first", (unsigned long)phase_hidden);
}
void AsylumModule::afterFrame(GameRuntime& rt) {
    auto& persistent=persistentSession(rt);
    if(!persistent.crow_departure_attempted_ && firstAsylumDeparturePending(persistent.progression) && persistent.player_.canTravel()) {
        persistent.crow_departure_attempted_=true;
        if(!beginCrowTransfer(rt,false))
            logf("First crow departure unavailable; Asylum retained; Continue may retry");
    }
}
} // namespace ds::runtime
