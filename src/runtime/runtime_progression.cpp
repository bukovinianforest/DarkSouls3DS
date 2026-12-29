#include "game_runtime.h"
#include "map_paths.h"
namespace ds::runtime {
using namespace ds::app;
bool GameRuntime::sceneSpawnPoint(uint32_t entity_id, Vec3* position, float* yaw) {
    return findMapSpawn(map_.scene.data(),entity_id,position,yaw);
}

void GameRuntime::saveProgression(bool force) {
    if(const uint32_t forgotten=persistent_.progression.takeForgottenDefeat())
        logf("progression: %u kills since the last rest, the oldest (%lu) gave way and stands again on its map's next load",
             unsigned(ProgressionState::kMaxDefeatedEnemies),(unsigned long)forgotten);
    if(const auto lost=persistent_.progression.takeLostDrop();lost.entity)
        logf("progression: the ground holds no more than %u drops, one was lost: entity=%lu lot=%lu key=%lu count=%lu",
             unsigned(ProgressionState::kMaxEnemyLoot),(unsigned long)lost.entity,(unsigned long)lost.lot,(unsigned long)lost.key,(unsigned long)lost.count);
    // A failed cinematic map activation must not persist initialization effects
    // from the rejected map. The old map was submitted before the transport.
    if(persistent_.crow_return_arrival_ || persistent_.homeward_arrival_)return;
    const uint32_t revision = persistent_.progression.revision();
    const uint32_t written = persistent_.save_worker.writtenRevision();
    if (written != persistent_.progression_save_written_revision) {
        persistent_.progression_save_written_revision = written;
        logf("progression save: wrote revision %lu", (unsigned long)written);
    }
    if (persistent_.save_worker.failures() != persistent_.save_failures_seen) {
        persistent_.save_failures_seen = persistent_.save_worker.failures();
        persistent_.progression_save_attempted_revision = 0;
        persistent_.save_retry_after = osGetTime() + 5000;
        logf("progression save: failure count=%lu stage=%s errno=%d; retry delayed",
             (unsigned long)persistent_.save_failures_seen, AsylumSaveCodec::stageName(persistent_.save_worker.lastStage()), persistent_.save_worker.lastError());
        if (ui_ready) ui.postMessage("Save failed - retrying",3.0f,true);
    }
    if (!persistent_.progression_save_enabled || persistent_.progression_save_path[0] == '\0' ||
        (!force && (revision == persistent_.progression_save_attempted_revision || osGetTime() < persistent_.save_retry_after))) return;
    persistent_.save_data.progression = persistent_.progression.snapshot();
    persistent_.save_data.player_effects = persistent_.player_.effects().snapshot();
    persistent_.save_data.player_health = player.health();
    persistent_.save_data.checkpoint_valid = active_respawn_entity &&
        (persistent_.progression.currentMap()!=world_maps::Asylum || persistent_.progression.flag(11810002));
    persistent_.save_data.checkpoint_entity = active_respawn_entity;
    persistent_.save_data.checkpoint_position = active_respawn_position;
    persistent_.save_data.checkpoint_yaw = active_respawn_yaw;
    persistent_.checkpoint_ready_ = persistent_.save_data.checkpoint_valid;
    const char* checkpoint_map=persistent_.mapName(world_maps::checkpointMap(active_respawn_entity));
    if(checkpoint_map)std::snprintf(persistent_.checkpoint_map_,sizeof(persistent_.checkpoint_map_),"%s",checkpoint_map);
    if (persistent_.save_worker.submit(persistent_.save_data,revision)) persistent_.progression_save_attempted_revision = revision;
}

void GameRuntime::applyAsylumEffects() {
    for (uint8_t i = 0; i < map_.asylum_events.effectCount(); ++i) {
        const AsylumEffect& e = map_.asylum_events.effect(i);
        switch (e.kind) {
            case AsylumEffectKind::DoorState: {
                const int door = asylumDoorIndex(map_.actors, e.a);
                const bool open_now = door >= 0 && map_.actors.doors.state(door) != DoorState::Closed;
                bool changed = false;
                if (door >= 0 && e.b && !open_now) changed = map_.actors.doors.open(door, e.c != 0);
                else if (door >= 0 && !e.b && open_now) changed = map_.actors.doors.close(door);
                if (changed || (!e.c && door < 0))
                    logf("Asylum event: door %lu %s %s (%s)", (unsigned long)e.a, e.b ? "open" : "closed",
                         door < 0 ? "unavailable" : changed ? "applied" : "unchanged",
                         e.c ? "map load state" : "event animation; closing is instant");
                break;
            }
            case AsylumEffectKind::BossEntrance: {
                const bool started = map_.actors.asylum_boss_spawned &&
                    enterAsylumDemonEncounter(map_.actors.asylum_boss_controller, map_.actors.asylum_boss, map_.actors.world);
                logf("EMEVD 11810310: Asylum Demon entrance from standby 1812305, clip 9060 to nest 1812300 %s",
                     started ? "started" : "unavailable");
                break;
            }
            case AsylumEffectKind::BossAiEnabled:
                logf("EMEVD 11815392: Asylum Demon AI enabled");
                break;
            case AsylumEffectKind::BattleStart:
                logf("EMEVD 11815393: boss battle start");
                break;
            case AsylumEffectKind::BossMove: {
                Vec3 position;
                float yaw = 0.0f;
                const AsylumDemonState st = map_.actors.asylum_boss_controller.state();
                const bool moved = map_.actors.asylum_boss_spawned && st != AsylumDemonState::Standby &&
                                   st != AsylumDemonState::Entrance && map_.actors.asylum_boss_controller.active() &&
                                   asylumRegionAnchor(e.a, &position, &yaw) &&
                                   map_.actors.asylum_boss.setPlacement(position, yaw);
                logf("EMEVD 11815390: Asylum Demon short move to region %lu %s", (unsigned long)e.a,
                     moved ? "applied" : "skipped");
                break;
            }
            case AsylumEffectKind::PlayerFace: {
                Vec3 target;
                asylum_face_valid = asylumRegionAnchor(e.a, &target, nullptr);
                if (asylum_face_valid)
                    asylum_face_yaw = std::atan2(-(target.x - player.position().x), -(target.z - player.position().z));
                break;
            }
            case AsylumEffectKind::PlayerAnimation: {
                CharacterController::ActionClip clip;
                const float yaw = asylum_face_valid ? asylum_face_yaw : player.yaw();
                // The fog interaction starts its player action before queuing side effects.
                // Do not rewind that clip when this effect is drained after player.update().
                const bool already_started = player.actionClipId() == e.a;
                const bool started = already_started || (map_.actors.player_model >= 0 &&
                    actionClip(playerView(&map_.actors), e.a, &clip) &&
                    player.startAction(clip, player.position(), yaw));
                logf("Asylum event: player animation %lu %s", (unsigned long)e.a, started ? "started" : "unavailable");
                asylum_face_valid = false;
                break;
            }
            case AsylumEffectKind::RespawnPoint: {
                const bool has_spawn = sceneSpawnPoint(e.a, &active_respawn_position, &active_respawn_yaw);
                active_respawn_entity = e.a;
                if (!has_spawn && e.a == 1812961) {
                    // Compatibility fallback for older bundles without SpawnPointEvents.
                    active_respawn_position = Vec3(33.34f, 193.65f, 26.47f);
                    active_respawn_yaw = player.yaw();
                }
                active_respawn_source = has_spawn ? "MSB spawn point (event)" : "inferred east bonfire placement";
                logf("Asylum event: respawn point %lu %s at %.2f %.2f %.2f", (unsigned long)e.a,
                     has_spawn ? "MSB" : "fallback", active_respawn_position.x, active_respawn_position.y,
                     active_respawn_position.z);
                break;
            }
            case AsylumEffectKind::Save:
                saveProgression(true);
                break;
            case AsylumEffectKind::LotAwarded: {
                const auto result = ProgressionState::LotResult(e.b);
                logf("Asylum event: lot %lu result=%u; goods 2011=%lu, weapon 852000=%lu, humanity 500=%lu",
                     (unsigned long)e.a, unsigned(e.b), (unsigned long)persistent_.progression.quantity(2011),
                     (unsigned long)persistent_.progression.quantity(ItemKind::Weapon, 852000),
                     (unsigned long)persistent_.progression.quantity(500));
                if (result == ProgressionState::LotResult::Awarded && ui_ready) {
                    // 11810300 enables lot row 2660's get-item flag for an early kill,
                    // leaving the chained 2661 hammer row due. The normal route does
                    // the inverse and awards goods 2011 from row 2660.
                    if (e.a == 2660 && persistent_.progression.flag(50001660) &&
                        persistent_.progression.quantity(ItemKind::Weapon, 852000))
                        ui.postMessage("Demon's Great Hammer acquired", 3.0f);
                    else if (e.a == 2660 && persistent_.progression.has(2011))
                        ui.postMessage("Big Pilgrim's Key acquired", 3.0f);
                    else if (e.a == 9000)
                        ui.postMessage("Humanity acquired", 2.0f);
                }
                break;
            }
            case AsylumEffectKind::Escaped:
                logf("EMEVD 11810312: escaped the first encounter on collision 1813120; respawn 1812961");
                if (ui_ready) ui.postMessage("You escaped the Asylum Demon", 3.0f);
                break;
            case AsylumEffectKind::BossDefeated:
                logf("EMEVD 11810001: Asylum Demon dead; flag 16, fog 1811990 off, front gate open%s",
                     persistent_.progression.flag(11810312) ? ", side door open" : "");
                break;
            case AsylumEffectKind::LevelComplete:
                logf("EMEVD 11810000: region 1812000 complete; Firelink transition requested at source checkpoint 1022960 (arrival region 1022100)");
                if (ui_ready) ui.postMessage("Travelling to Firelink Shrine", 6.0f);
                break;
            case AsylumEffectKind::Dialog:
                logf("Asylum event: dialog Event_text %lu (text not bundled)", (unsigned long)e.a);
                break;
        }
    }
    if (map_.asylum_events.droppedEffects())
        logf("Asylum event queue overflow: %lu effects dropped", (unsigned long)map_.asylum_events.droppedEffects());
    map_.asylum_events.clearEffects();

}

void GameRuntime::respawn(const char* why) {
    const uint64_t respawn_started=ticks();
    if(map_.merchant.active()){map_.merchant.close();persistent_.finite_audio.stop();ui.clearDialogue();}
    // Death reloads the map in the original: the event constructor runs again.
    if (world_maps::is(cfg.map,world_maps::Asylum)) map_.asylum_events.onMapLoad(persistent_.progression, false);
    releaseLock(LockLoss::Reset);
    map_.actors.combat.endSwing(map_.actors.attack.swing);
    map_.actors.attack = PlayerAttack();
    estus_use.cancel();
    soul_item_use.cancel();
    effect_item_use.cancel();looking_=false;asked_goods_=0;asked_started_=false;
    bomb_use.cancel();
    spell_use.cancel();
    bow_use.cancel();
    map_.actors.map_treasure_hint = -1;
    persistent_.progression.refillEstus(true);
    persistent_.progression.refillSpells(); // death respawns at the last bonfire: uses refill as at rest
    persistent_.player_.effects().reset();
    if(map_.bonfire_menu.active()){map_.bonfire_menu.interrupt(player);ui.clearDialogue();ui.setLevelUp({});}
    const uint32_t checkpoint_map=persistent_.mapNow(world_maps::checkpointMap(active_respawn_entity));
    if(checkpoint_map && checkpoint_map!=world_maps::id(cfg.map) && maps_) {
        // Death before resting in Burg returns to the prior map's checkpoint.
        // The new map places the reset controller; no transient cross-map teleport.
        if(maps_->request(world_maps::name(checkpoint_map),active_respawn_entity)) {
            persistent_.player_.requestRespawn();persistent_.progression.resetEnemyDefeats();
            saveProgression(true);
            logf("cross-map respawn: map=%lu checkpoint=%lu",(unsigned long)checkpoint_map,(unsigned long)active_respawn_entity);
        }
        return;
    }
    const float cleanup_wall_ms=msSince(respawn_started);
    uint64_t stage_started=ticks();
    player.setStart(active_respawn_position, active_respawn_yaw, &gameplayCollision());
    const float placement_wall_ms=msSince(stage_started);
    stage_started=ticks();
    last_safe_soul_position = player.position();
    player_animation.reset();
    follow.reset(player.position(), player.yaw(), &cameraCollision());
    fixed_clock.reset();
    pending_roll = pending_jump = b_jump_press = b_tracking = false;
    combat_input.clear();combat_chords.reset();left_chord.reset();persistent_.player_.hands().cancel();
    combat_stamina_spent=combat_stamina_regenerated=0;
    persistent_.progression.resetEnemyDefeats();
    const float presentation_wall_ms=msSince(stage_started);
    stage_started=ticks();
    respawnActors(&map_.actors, &persistent_.progression);
    map_module_.get().playerRespawned(*this);
    const float actors_wall_ms=msSince(stage_started);
    stage_started=ticks();
            logBurgActorMemory(map_.actors,"respawn");
    applyAsylumEffects();
    if (map_.actors.asylum_boss_spawned) {
        const bool first_encounter_pending = !persistent_.progression.flag(11810314) && !persistent_.progression.flag(16);
        if (resetAsylumDemonAfterPlayerDeath(map_.actors.asylum_boss_controller, map_.actors.asylum_boss, map_.actors.world,
                                             map_.actors.asylum_boss_home, map_.actors.asylum_boss_home_yaw,
                                             first_encounter_pending, map_.actors.asylum_boss_standby)) {
            if (first_encounter_pending)
                combat_log.add("Asylum Demon reset to source standby region 1812305, HP %.0f",
                               map_.actors.asylum_boss_controller.hp());
            else
                combat_log.add("Asylum Demon reset for retry at original MSB home, HP %.0f",
                               map_.actors.asylum_boss_controller.hp());
        }
    }
    map_.actors.combat.setPosition(map_.actors.player_combat, player.position());
    dead_time = -1.0f;
    death_presentation.clear();
    // Clear only the overlay. The finite cue owns its DSP drain through EOF.
    if(ui_ready)ui.setDeathPresentation(false,0,false);
    combat_log.add("respawn (%s) at %.2f %.2f %.2f, %d actors restored (frame %lu)", why, player.position().x,
                   player.position().y, player.position().z, map_.actors.actor_count, (unsigned long)frame);
    combat_log.add("respawn anchor: %s at %.2f %.2f %.2f yaw %.3f", active_respawn_source,
                   active_respawn_position.x, active_respawn_position.y, active_respawn_position.z,
                   active_respawn_yaw);
    combat_log.add("respawn anchor: %s at %.2f %.2f %.2f yaw %.3f",
                   active_respawn_source, active_respawn_position.x,
                   active_respawn_position.y, active_respawn_position.z, active_respawn_yaw);
    combat_log.add("combat event attacker=system victim=player event=respawn result=restored frame=%lu",
                   (unsigned long)frame);
    combat_log.add("respawn state: souls=%lu recoverable=%lu Estus=%lu/%lu checkpoint=%lu boss_hp=%.0f defeated=%u",
                   (unsigned long)persistent_.progression.souls(),(unsigned long)persistent_.progression.recovery().souls,
                   (unsigned long)persistent_.progression.quantity(201),(unsigned long)persistent_.progression.estusCapacity(),
                   (unsigned long)active_respawn_entity,map_.actors.asylum_boss_controller.hp(),
                   unsigned(persistent_.progression.flag(16)));
    combat_log.add("respawn Humanity: active=%lu recoverable=%lu",
                   (unsigned long)persistent_.progression.humanity(),(unsigned long)persistent_.progression.recovery().humanity);
    combat_log.add("respawn timing frame=%lu cleanup_wall_ms=%.3f placement_wall_ms=%.3f presentation_wall_ms=%.3f "
                   "actors_wall_ms=%.3f finish_wall_ms=%.3f total_wall_ms=%.3f cpu_time=UNKNOWN",
                   (unsigned long)frame,cleanup_wall_ms,placement_wall_ms,presentation_wall_ms,
                   actors_wall_ms,msSince(stage_started),msSince(respawn_started));

}
}
