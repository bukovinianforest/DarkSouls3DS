#include "game_runtime.h"
#include "gameplay/progression/optional_encounters.h"
#include "player_death.h"
namespace ds::runtime {
using namespace ds::app;
void GameRuntime::afterActorResidency(bool budget) {
    auto& R=map_.actors.residency;
    if(R.objects_placed){R.objects_placed=false;map_module_.get().residencyObjectsPlaced(*this);}
    // Only Burg's resident-source budget (preloadMap) leaves object units out.
    if(!budget || !map_.burg_ambush_ready)return;
    // The Bell Gargoyle sound bank's overlay block is claimed like an object unit while it is awake, and
    // the player's weapon pack keys with what an out-of-memory pack load still needs (weaponPackGeometryClaim).
    const uint32_t weapons=weaponPackGeometryClaim(&map_.actors);
    const uint32_t claim=residencyGeometryClaim(&map_.actors)+map_.gargoyle_sounds.claimBytes()+weapons;
    // The sealed arena returns the sleeping units' reserved linear bytes to the budget (residencySealedCredit).
    const uint32_t credit=residencySealedCredit(&map_.actors);
    if(R.sealed && !arena_sealed_)arena_budget_before_=gameplayGeometryBudget();
    if(claim!=residency_claim_ || credit!=residency_credit_) {
        // A cinematic's own budget stays until it restores the gameplay one (gameplayGeometryBudget).
        const bool gameplay=map_.scfg.geometry_budget==gameplayGeometryBudget();
        residency_claim_=claim;residency_credit_=credit;
        if(gameplay)map_.scfg.geometry_budget=gameplayGeometryBudget();
        // A streaming class pack can move the weapon part every frame: log it in 64 KiB steps and once
        // it settles; any other change (object units, sound bank, credit) as before.
        const uint32_t step=weapons>claim_logged_weapons_?weapons-claim_logged_weapons_:claim_logged_weapons_-weapons;
        const bool log=claim-weapons!=claim_logged_others_ || credit!=claim_logged_credit_ || step>=(64u<<10) ||
                       (step && !(map_.actors.weapon_packs_active && map_.actors.weapon_packs.busy()));
        if(log){claim_logged_others_=claim-weapons;claim_logged_weapons_=weapons;claim_logged_credit_=credit;}
        if(log)logf("Burg residency geometry claim=%lu KiB (weapon packs %lu KiB, out-of-memory need %lu KiB) credit=%lu KiB: budget %lu KiB (gameplay %lu KiB without objects)%s",
             (unsigned long)(claim/1024),(unsigned long)(weapons/1024),
             (unsigned long)(map_.actors.weapon_packs_active?map_.actors.weapon_packs.outOfMemoryNeed()/1024:0),
             (unsigned long)(credit/1024),(unsigned long)(map_.scfg.geometry_budget/1024),
             (unsigned long)(gameplay_geometry_budget/1024),gameplay?"":"; applied when the gameplay budget returns");
    }
    // One line when the seal begins, once the uploads of the units it put to sleep are freed (the credit then
    // holds them), and one when it ends.
    if(R.sealed!=arena_sealed_) {
        arena_sealed_=R.sealed;arena_seal_report_=R.sealed;
        if(!R.sealed) {
            logf("Burg residency arena unsealed: %u units slept during the seal (linear %lu, normal %lu B); budget %lu KiB, "
                 "credit 0; the distance rules apply again",unsigned(R.seal_sleeps),(unsigned long)R.seal_linear,
                 (unsigned long)R.seal_normal,(unsigned long)(gameplayGeometryBudget()/1024));
            R.seal_sleeps=0;R.seal_linear=R.seal_normal=0;
        }
    }
    if(arena_seal_report_ && R.pending_count==0) {
        arena_seal_report_=false;
        logf("Burg residency arena sealed: %u units put to sleep (linear %lu, normal %lu B), credit %lu B; budget %lu -> %lu KiB",
             unsigned(R.seal_sleeps),(unsigned long)R.seal_linear,(unsigned long)R.seal_normal,(unsigned long)credit,
             (unsigned long)(arena_budget_before_/1024),(unsigned long)(gameplayGeometryBudget()/1024));
    }
    // The bank reserves its block only once the gameplay budget in force has its bytes out.
    map_.gargoyle_sounds.setClaimApplied(map_.scfg.geometry_budget==gameplayGeometryBudget());
}
void GameRuntime::updateCombat(Frame& frame_state) {
    // Player, NPC animations/AI and projectiles share the bounded accepted simulation
    // duration. A long render stall must not advance enemies by .1s while the player
    // advances only four 60Hz ticks. Rendering/camera/cinematic clocks remain unchanged.
    frame_state.combat_dt=game_mode ? float(frame_state.simulation_steps)*FixedStep::kStep : frame_state.dt;
    if(game_mode && !paused) {
        auto defense=player.combatSettings();
        applyKnightArmor(persistent_.progression,&defense,player.health()/player.maxHealth());
        player.setCombatSettings(defense);
    }
    if(game_mode && !paused)
        updatePlayerBackstab(&map_.actors,player,frame_state.combat_dt,map_.col_query,gameplayCollision(),frame);
    if(game_mode && !paused)map_module_.get().beforeNpcUpdate(*this,frame_state);
    AsylumDemonCommand asylum_boss_command;
    if (game_mode && !paused) {
        updateSourceObjectAction(frame_state.combat_dt);
        updateChestEvent(frame_state.combat_dt);
        updateAiGarbageBudget(&map_.actors, frame, size_t(cfg.ai_garbage_kb) * 1024u);
        // Sleep far, quiet residency units and wake at most one near unit before the AI reads them.
        updateActorResidency(&map_.actors, &renderer, player.position(), false);
        afterActorResidency(true);
        uint64_t subsystem_start = ticks();
        updateHelpers(&map_.actors, player, gameplayCollision(), frame_state.combat_dt);
        updateHollowAi(&map_.actors, player, frame_state.combat_dt, frame, map_.navmesh, map_.nav_query, map_.col_query, gameplayCollision(),
                       estus_use.active()||soul_item_use.active()||bomb_use.active() || spell_use.active() ||effect_item_use.active());
        updateNpcAttacks(&map_.actors, player, frame_state.combat_dt, gameplayCollision());
        if(const float eye=sweepDeathsForEvilEye(&map_.actors,persistent_.progression,player.health()>0,frame_state.combat_dt);eye>0)player.heal(eye);
        for(int step=0;step<frame_state.simulation_steps;++step)burnEnemiesOnFloor();
        frame_state.ai_ms = msSince(subsystem_start);
        logSlowAiFrame(&map_.actors, frame, frame_state.ai_ms);
        if (world_maps::is(cfg.map,world_maps::Asylum) && !firstAsylumJourneyCompleted(persistent_.progression)) {
            const Vec3 p = player.position();
            // EMEVD 11810530: source regions 1812121 / 1812990 (base-anchored boxes).
            const bool oscar_death_region = insideAsylumRegion(1812121, p) || insideAsylumRegion(1812990, p);
            if (map_.oscar_controller.updateScriptedDeath(persistent_.progression, oscar_death_region)) {
                for (int i = 0; i < map_.actors.actor_count; ++i) {
                    if (map_.actors.actors[i].entity_id != 6023) continue;
                    map_.actors.actors[i].dead = true;
                    map_.actors.world.setVisible(map_.actors.actors[i].ch, false);
                    break;
                }
                logf("Oscar scripted death: event 11810530; reward flags preserved for corpse lot 6020");
                if (ui_ready) ui.postMessage("Oscar has died", 3.0f);
            }
        }
        if (map_.actors.asylum_boss_spawned && map_.actors.asylum_boss_controller.active()) {
            subsystem_start = ticks();
            const BossClipState clip = map_.actors.asylum_boss.clipState();
            AsylumDemonInput input;
            input.dt = frame_state.combat_dt;
            input.boss_feet = map_.actors.asylum_boss.feet();
            input.boss_yaw = map_.actors.asylum_boss.yaw();
            input.player_feet = player.position();
            input.health_ratio=map_.actors.asylum_boss_controller.hp()/map_.actors.asylum_boss_controller.maxHp();
            input.source_regions_valid = true;
            input.regions = asylumBossRegions(input.player_feet);
            input.balcony_clips_available = map_.actors.asylum_boss.hasClip(3020) &&
                map_.actors.asylum_boss.hasClip(3021) && map_.actors.asylum_boss.hasClip(3022) && map_.actors.asylum_boss.hasClip(3023);
            input.backstep_available = map_.actors.asylum_boss.hasClip(701);
            input.run_available = map_.actors.asylum_boss.hasClip(500);
            input.movement_blocked = map_.actors.asylum_boss_blocked;
            input.player_attacking = map_.actors.attack.swing>=0 && player.actionClipId()==map_.actors.attack.clip;
            input.player_attack_serial = map_.actors.attack.serial();
            input.player_using_item = estus_use.active() || soul_item_use.active() || bomb_use.active() || spell_use.active() || effect_item_use.active();
            const Vec3 sight_start=input.boss_feet+Vec3(0,2.5f,0);
            const Vec3 sight_delta=input.player_feet+Vec3(0,1.0f,0)-sight_start;
            const float sight_length=length(sight_delta);
            SurfaceHit sight_hit;
            input.target_visible = sight_length>0 &&
                !gameplayCollision().raycast(sight_start,sight_delta*(1.0f/sight_length),sight_length,&sight_hit);
            const CharacterData* boss_data = map_.actors.asylum_boss.data();
            if (boss_data && boss_data->combat) {
                const Vec3 delta = input.player_feet - input.boss_feet;
                // Reuse the recovered native target-point/radius query. Negative
                // overlap distances are valid; balcony height is preserved.
                input.target_distance_known=sourceAttackDistance(delta,boss_data->combat->body_radius,
                                                                 player.settings().radius,input.target_distance);
                input.target_distance_xz=std::fmax(0.0f,std::sqrt(delta.x*delta.x+delta.z*delta.z)-
                                                   boss_data->combat->body_radius-player.settings().radius);
                input.source_combo=clip.clip>=0 && sourceActionFlag(*boss_data,unsigned(clip.clip),clip.time,23);
                const PoseSource pose{&map_.actors.anim, map_.actors.asylum_boss.animation(), nullptr};
                for (uint32_t d = 0; d < boss_data->dummy_count; ++d) {
                    const int id = boss_data->dummies[d].ref_id;
                    if (id != 3 && id != 4) continue;
                    Vec3 centre;
                    if (!dummyWorldPosition(*boss_data, d, pose, map_.actors.asylum_boss.worldMatrix(), &centre)) continue;
                    const Vec3 delta = input.player_feet - centre;
                    const float radius = id == 3 ? 2.0f : 3.0f;
                    if (id == 3) input.observe_dummy3 = delta.x*delta.x+delta.y*delta.y+delta.z*delta.z <= radius*radius;
                    else input.observe_dummy4 = delta.x*delta.x+delta.y*delta.y+delta.z*delta.z <= radius*radius;
                }
            }
            input.player_alive = player.health() > 0.0f;
            input.player_in_arena = map_.asylum_events.bossEngages(player.position());
            input.clip_id = clip.anim_id;
            input.clip_time = clip.time;
            input.clip_finished = clip.finished;
            input.attack_hit=map_.actors.asylum_boss_hit_pending;map_.actors.asylum_boss_hit_pending=false;
            bool clip_started = true;
            map_.actors.original_boss.advance(frame_state.combat_dt);
            asylum_boss_command = updateAsylumDemonBeforeAnimation(map_.actors.asylum_boss_controller,
                                                                   map_.actors.asylum_boss, input, persistent_.progression,
                                                                   &clip_started);
            if(map_.actors.combat_pressure) {
                auto& p=map_.actors.boss_pressure;const auto state=map_.actors.asylum_boss_controller.state();
                p.sample(unsigned(state),frame_state.combat_dt,input.target_visible,
                    state!=AsylumDemonState::Idle,asylum_boss_command.play_clip && asylum_boss_command.clip_id>=3000 &&
                    asylum_boss_command.clip_id<3024,NpcAdmission::None,input.movement_blocked,map_.actors.original_boss.decisions());
                if(asylum_boss_command.source_event!=AsylumGoalEvent::None) {
                    p.completed(asylum_boss_command.source_event==AsylumGoalEvent::Completed?1:-1,asylum_boss_command.source_goal);
                    if(asylum_boss_command.source_event==AsylumGoalEvent::Cancelled)++p.goals_interrupted;
                }
                if(asylum_boss_command.interrupt!=AsylumBossInterrupt::None)++p.goals_interrupted;
                if(asylum_boss_command.play_clip && asylum_boss_command.clip_id>=3000 && asylum_boss_command.clip_id<3024) {
                    ++p.admissions;
                    if(clip_started)p.started(asylum_boss_command.clip_id);else ++p.animation_failures;
                }
                p.hit_windows=map_.actors.asylum_boss.attackStats().windows_opened;
                if(map_.actors.world.onScreen(map_.actors.asylum_boss.handle()))p.draw_visible_seconds+=frame_state.combat_dt;
                auto s=p.decision_input;s.seconds+=frame_state.combat_dt;p.decision_input.seconds=s.seconds;
                s.frame=frame;
                const auto& controller=map_.actors.asylum_boss_controller;
                s.goal=controller.sourceGoal();s.state=unsigned(state);s.remaining=controller.sourceRemaining();
                s.child=asylum_boss_command.play_clip?asylum_boss_command.clip_id:0;
                s.animation=asylum_boss_command.play_clip&&clip_started?asylum_boss_command.clip_id:input.clip_id;
                s.decisions=map_.actors.original_boss.decisions();s.responses=map_.actors.original_boss.interruptResponses();
                s.windows=p.hit_windows;s.distance=input.target_distance;
                s.angle=std::remainder(std::atan2(input.player_feet.x-input.boss_feet.x,input.player_feet.z-input.boss_feet.z)-input.boss_yaw,6.2831853f);
                s.los=input.target_visible;s.fov=std::fabs(s.angle)<=float(M_PI)*0.5f;
                s.completed_goal=asylum_boss_command.source_event==AsylumGoalEvent::None?0:asylum_boss_command.source_goal;
                s.result=asylum_boss_command.source_event==AsylumGoalEvent::None?0:
                    asylum_boss_command.source_event==AsylumGoalEvent::Completed?1:-1;
                s.delay=CombatDelay::EmptyGoal;
                if(!input.player_alive || !controller.healthBarVisible())s.delay=CombatDelay::Inactive;
                else if(map_.actors.original_boss.error())s.delay=CombatDelay::Unsupported;
                else if(state==AsylumDemonState::Attacking)s.delay=CombatDelay::Animation;
                else if(state==AsylumDemonState::Turning)s.delay=CombatDelay::Preparation;
                else if(state==AsylumDemonState::Recovery)s.delay=CombatDelay::Recovery;
                else if(state==AsylumDemonState::BackStepping)s.delay=CombatDelay::SourceStep;
                else if(state==AsylumDemonState::SideStepping)s.delay=CombatDelay::SourceSide;
                else if(state==AsylumDemonState::SourceAction) {
                    s.delay=controller.sourceAction()==AsylumSourceAction::Wait?CombatDelay::SourceWait:
                        controller.sourceAction()==AsylumSourceAction::Turn?CombatDelay::SourceTurn:
                        input.movement_blocked?CombatDelay::Navigation:CombatDelay::SourceMove;
                }
                logCombatDecision(map_.actors.combat_pressure,1810800,p,s,frame_state.combat_dt,map_.actors.original_boss.queuedGoals(),map_.actors.original_boss.queuedCursor());
            }
            if(map_.actors.original_boss.error() && !map_.actors.source_boss_error_logged) {
                logf("original AI boss: %s; preserving source-table fallback",map_.actors.original_boss.error());
                map_.actors.source_boss_error_logged=true;
            }
            if(asylum_boss_command.source_event!=AsylumGoalEvent::None)
                logf("Asylum Demon source goal entity=1810800 goal=%lu result=%s distance=%.2f blocked=%u clip=%lu time=%.3f frame=%lu",
                     (unsigned long)asylum_boss_command.source_goal,asylumGoalEventName(asylum_boss_command.source_event),
                     input.target_distance,unsigned(input.movement_blocked),(unsigned long)input.clip_id,input.clip_time,
                     (unsigned long)frame);
            if(asylum_boss_command.source_combo)
                logf("Asylum Demon source combo entity=1810800 reason=%s from=%lu time=%.3f to=%lu distance=%.3f frame=%lu",
                     asylum_boss_command.source_combo_hit?"confirmed-hit":"distance-angle",(unsigned long)clip.anim_id,
                     clip.time,(unsigned long)asylum_boss_command.clip_id,input.target_distance,(unsigned long)frame);
            if (asylum_boss_command.interrupt!=AsylumBossInterrupt::None)
                logf("Asylum Demon source interrupt=%u mask=%lu act=%u distance=%.2f attack_serial=%d item=%d frame=%lu",
                     unsigned(asylum_boss_command.interrupt),(unsigned long)asylum_boss_command.interrupt_mask,unsigned(asylum_boss_command.source_act),
                     input.target_distance,input.player_attack_serial,input.player_using_item?1:0,(unsigned long)frame);
            if (asylum_boss_command.play_clip && !clip_started)
                logf("Asylum Demon clip %lu unavailable; state=%s", (unsigned long)asylum_boss_command.clip_id,
                     asylumDemonStateName(map_.actors.asylum_boss_controller.state()));
            else if (asylum_boss_command.play_clip)
                logf("Asylum Demon animation transition state=%s from=%lu to=%lu loop=%d hp=%.1f frame=%lu",
                     asylumDemonStateName(map_.actors.asylum_boss_controller.state()),
                     (unsigned long)clip.anim_id, (unsigned long)asylum_boss_command.clip_id,
                     asylum_boss_command.loop ? 1 : 0, map_.actors.asylum_boss_controller.hp(),
                     (unsigned long)frame);
            if (asylum_boss_command.victory)
                logf("Asylum Demon death clip 2200 finished (frame %lu)", (unsigned long)frame);
            frame_state.boss_ms += msSince(subsystem_start);
        }
        if (world_maps::is(cfg.map,world_maps::Asylum)) {
            AsylumFrame asylum_frame;
            asylum_frame.dt = frame_state.combat_dt;
            asylum_frame.player_feet = player.position();
            asylum_frame.player_alive = player.health() > 0.0f;
            if (persistent_.progression.flag(11810315)) {
                // PlayerStandingOnCollision(1813120): the converted part of that entity is h0006B1.
                RayHit feet_hit;
                asylum_frame.on_escape_collision =
                    map_.world.raycastDown(asylum_frame.player_feet + Vec3(0, 1.7f, 0), 2.5f, &feet_hit) &&
                    feet_hit.part < map_.coll.part_count && !strncmp(map_.coll.parts[feet_hit.part].name, "h0006B1", 32);
            }
            if (map_.actors.asylum_boss_spawned) {
                const AsylumDemonState st = map_.actors.asylum_boss_controller.state();
                asylum_frame.boss_hp_zero = st == AsylumDemonState::Dying || st == AsylumDemonState::Defeated;
                // CharacterDead: the controller reaches Defeated when death clip 2200 has finished.
                asylum_frame.boss_dead = st == AsylumDemonState::Defeated;
            }
            map_.asylum_events.update(asylum_frame, persistent_.progression);
            applyAsylumEffects();
        }
    }
    if (!diagnostic_mode) {
        const uint64_t subsystem_start = ticks();
        updateActors(&map_.actors, paused ? 0.0f : frame_state.combat_dt, frame_state.vp, cfg);
        updateAsylumRollingBall(&map_.actors, &persistent_.progression, &player, &map_.world, map_.oscar_wall_collision_part,
                               paused ? 0.0f : frame_state.combat_dt,
                               game_mode && !paused && !diagnostic_mode &&
                                   world_maps::is(cfg.map,world_maps::Asylum));
        frame_state.character_ms += msSince(subsystem_start);
    }
    if (map_.actors.asylum_boss_spawned && map_.actors.asylum_boss_controller.active() && !paused) {
        const uint64_t subsystem_start = ticks();
        UprightBody player_body{player.position(), 0.32f, 1.65f};
        BossMoveInput boss_move;
        if (game_mode) {
            boss_move.bodies = &player_body;
            boss_move.body_count = 1;
            boss_move.turn = asylum_boss_command.turn;
            boss_move.follow_ground = map_.actors.asylum_boss_controller.state() != AsylumDemonState::Entrance;
        } else {
            boss_move.root_motion = false;
        }
        const CollisionQuery* boss_query = map_.col_query.valid() ? &map_.col_query : nullptr;
        const BossFrameResult boss_result = updateAsylumDemonAfterAnimation(map_.actors.asylum_boss, boss_query, boss_move);
        map_.actors.asylum_boss_blocked = boss_result.move.blocked;
        if (cfg.combat_log && boss_result.move.blocked && frame % 30 == 0)
            logf("Asylum Demon collision blocked at %.2f %.2f %.2f normal %.2f %.2f %.2f",
                 map_.actors.asylum_boss.feet().x, map_.actors.asylum_boss.feet().y, map_.actors.asylum_boss.feet().z,
                 boss_result.move.wall_normal.x, boss_result.move.wall_normal.y, boss_result.move.wall_normal.z);
        frame_state.boss_ms += msSince(subsystem_start);
    }
    if(game_mode && !paused)map_module_.get().afterBossUpdate(*this,frame_state);
    if (game_mode) {
        const uint64_t subsystem_start = ticks();
        updatePlayerPose(&map_.actors, player_animation.request(), player_animation.layer());
        frame_state.character_ms += msSince(subsystem_start);
    }
    if (game_mode && !paused) {
        const uint64_t subsystem_start = ticks();
        queuePlayerSounds(&map_.actors, player.position());
        map_.actors.combat.setPosition(map_.actors.player_combat, player.position());
        updateNpcAttackMotion(&map_.actors,player,map_.navmesh,map_.col_query,frame_state.combat_dt);
        // Restore the display/attachment pose only when contact sampling
        // borrowed the existing scratch; no extra work outside active windows.
        // A swing meets the ordinary parts of the map, as the player's body does (layer 23 of the matrix at RVA 0x29D990:
        // 27 and 28, no water and no planes that bound a zone). A prop that breaks gives way to the weapon instead.
        CollisionFilter walls;walls.non_walkable_only=true;walls.skip_part_flags=dsf::kCollPartBreakable;
        if(map_.player_collision_layers.count()){walls.accept=PlayerCollisionLayers::accept;walls.user=&map_.player_collision_layers;}
        if(updatePlayerAttack(&map_.actors, player, &map_.col_query, walls))
            updatePlayerPose(&map_.actors, player_animation.request(), player_animation.layer());
        updateNpcSwings(&map_.actors);
        const Vec3 precision_eye=bow_aim.eye();
        emitPlayerArrow(&map_.actors,bow_use,player,persistent_.progression,map_.col_query,bow_aim.active() || lock.locked(),
                        bow_aim.active()?bow_aim.target():lock.targetFeet()+Vec3(0,0.9f,0),
                        bow_aim.active()?&precision_eye:nullptr);
        emitPlayerBomb(&map_.actors,bomb_use,player,persistent_.progression,map_.col_query,lock.locked(),lock.targetFeet()+Vec3(0,.9f,0),lock.target(),&persistent_.player_.effects());
        if(emitPlayerSpell(&map_.actors,spell_use,player,persistent_.progression,persistent_.player_.effects(),map_.col_query,
                           lock.locked(),lock.targetFeet()+Vec3(0,.9f,0),lock.target()))spell_return_=kSpellReturn;
        emitPlayerBullet(&map_.actors,player,map_.col_query);
        updateSoulMasses(&map_.actors,player,map_.col_query,frame_state.combat_dt);
        updateNpcProjectiles(&map_.actors,player,map_.col_query,frame_state.combat_dt);
        const uint32_t hits_before=map_.actors.hits_taken;
        if(updatePlayerParry(&map_.actors,player,gameplayCollision()))
            updatePlayerPose(&map_.actors,player_animation.request(),player_animation.layer());
        applyHits(&map_.actors, &player, persistent_.progression, gameplayCollision(), frame, &combat_log,&persistent_.player_.effects());
        if(bouncePlayerOffWall(&map_.actors,&player,persistent_.progression))combat_input.clear();
        applyWear();
        bindPlayerReaction(&map_.actors,player,equippedActionInputs(persistent_.progression),persistent_.player_.effects().petrified());
        if(const float power=persistent_.player_.effects().retort(map_.actors.hits_taken-hits_before,frame_state.combat_dt);power>0)
            emitRetort(&map_.actors,player,power);
        synchronizePlayerPassage(); // separation/rollback precedes the single death receipt
        if(player.state()==CharacterState::Dead ||
           (map_.actors.hits_taken!=hits_before && player.state()==CharacterState::Staggered))combat_input.clear();
        // death: the clip plays, a moment's hold, a fade to black, then the respawn and a fade back in
        if (player.state() == CharacterState::Dead) {
            if (dead_time < 0) {
                map_.actors.deaths++;
                estus_use.cancel();
                soul_item_use.cancel();
                bomb_use.cancel();
                spell_use.cancel();
                bow_use.cancel();
                effect_item_use.cancel();
                const uint32_t lost = persistent_.progression.souls();
                const uint32_t lost_humanity=persistent_.progression.humanity();
                const uint32_t prior_souls=persistent_.progression.recovery().souls;
                const uint32_t prior_humanity=persistent_.progression.recovery().humanity;
                const uint32_t prior_map=persistent_.progression.recoveryMap();
                ProgressionState::DeathResult death_result;
                const bool petrified=persistent_.player_.effects().petrified();
                beginPlayerDeath(persistent_.progression,last_safe_soul_position,dead_time,&death_result,petrified);
                persistent_.player_.effects().reset();
                const bool protected_death=death_result==ProgressionState::DeathResult::Sacrifice;
                death_presentation.begin(protected_death);
                persistent_.finite_audio.stop();
                map_.merchant.close();
                if(ui_ready){ui.clearDialogue();ui.closeMenu();ui.setDeathPresentation(true,0,protected_death);}
                if(protected_death && ui_ready)
                    ui.postMessage("Ring broke. Death penalty avoided.",6.0f);
                combat_log.add("death transaction result=%u petrified=%u cursed=%u ring126_remaining=%lu revision=%lu",
                    unsigned(death_result),unsigned(petrified),unsigned(persistent_.progression.flag(bonfire_source::kCurseFlag)),(unsigned long)persistent_.progression.quantity(ItemKind::Accessory,126),
                    (unsigned long)persistent_.progression.revision());
                combat_log.add("bloodstain %s old_map=%lu old_souls=%lu old_Humanity=%lu new_map=%lu new_souls=%lu new_Humanity=%lu human=%u revision=%lu",
                    protected_death?"retained":death_result==ProgressionState::DeathResult::Bloodstain?"replaced":"rejected",
                    (unsigned long)prior_map,(unsigned long)prior_souls,(unsigned long)prior_humanity,
                    (unsigned long)persistent_.progression.recoveryMap(),(unsigned long)persistent_.progression.recovery().souls,
                    (unsigned long)persistent_.progression.recovery().humanity,unsigned(persistent_.progression.human()),
                    (unsigned long)persistent_.progression.revision());
                combat_log.add("souls reason=player_death lost=%lu recovery=%.3f %.3f %.3f total=%lu",
                               (unsigned long)(lost-persistent_.progression.souls()), last_safe_soul_position.x, last_safe_soul_position.y,
                               last_safe_soul_position.z, (unsigned long)persistent_.progression.souls());
                combat_log.add("Humanity reason=player_death lost=%lu recoverable=%lu total=%lu",
                               (unsigned long)(lost_humanity-persistent_.progression.humanity()),(unsigned long)persistent_.progression.recovery().humanity,
                               (unsigned long)persistent_.progression.humanity());
                combat_log.add("player died at %.2f %.2f %.2f (frame %lu; hits %lu, blocked %lu, dodged %lu)",
                               player.position().x, player.position().y, player.position().z, (unsigned long)frame,
                               (unsigned long)map_.actors.hits_taken, (unsigned long)map_.actors.blocked,
                               (unsigned long)map_.actors.dodged);
                combat_log.add("combat event attacker=unknown victim=player event=death result=dead frame=%lu",
                               (unsigned long)frame);
            }
            dead_time += frame_state.dt;
            if(death_presentation.requestSound(dead_time)) {
                const bool queued=persistent_.finite_audio.playDeath();
                logf("death presentation text=%u cue=s000007800 queued=%u age=%.3f",
                     death_presentation.sacrifice?10:2,unsigned(queued),dead_time);
            }
            if(ui_ready)ui.setDeathPresentation(true,death_presentation.opacity(dead_time),death_presentation.sacrifice);
            if (dead_time >= player.combatSettings().death_time + kDeathHold + kDeathFade + kBlackHold) {
                respawn("death");
                fade_in = kFadeIn;
            }
        } else if (fade_in > 0) {
            fade_in = std::fmax(0.0f, fade_in - frame_state.dt);
        }
        frame_state.combat_ms = msSince(subsystem_start);
    }
    // Breakable props after every hit source of the frame (melee was sampled in updatePlayerAttack;
    // the player skin is this frame's display pose again here).
    if (game_mode && !paused) {
        const uint64_t breakables_start = ticks();
        updateBreakables(frame_state.combat_dt);
        frame_state.debris_ms = msSince(breakables_start);
    }
}
}
