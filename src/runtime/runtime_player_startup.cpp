#include "game_runtime.h"
#include "map_paths.h"
#include "crow_return_state.h"
#include "gameplay/progression/player_status.h"
namespace ds::runtime {
using namespace ds::app;
bool GameRuntime::initializePlayer() {
    if(world_maps::is(cfg.map,world_maps::Asylum) && !map_.actors.asylum_return_bindings_ready) {
        logf("Asylum activation rejected: required return Black Knight assets/AI/guard binding incomplete");return false;
    }
    if(world_maps::is(cfg.map,world_maps::Asylum) && !map_.actors.oscar_bindings_ready) {
        logf("Asylum activation rejected: required revisit Oscar assets/AI/equipment binding incomplete");return false;
    }
    if(world_maps::is(cfg.map,world_maps::Firelink) && !map_.actors.firelink_bindings_ready) {
        logf("Firelink activation rejected: required source encounter bindings incomplete");return false;
    }
    if(world_maps::is(cfg.map,world_maps::Burg) && !map_.actors.burg_bindings_ready) {
        logf("Burg activation rejected: required source NPC resources or Original Lua binding incomplete");return false;
    }
    cam.setStart(vec3(map_.scene.data().info->start_pos), map_.scene.data().info->start_yaw);

    // Player and follow camera collide through the engine's public Collision API (CollisionQuery,
    // BVH broad phase); player_collision=legacy restores the gameplay module's own grid loop.

    api_collision.bind(&map_.col_query);
    api_collision.setClock(ticks);
    camera_collision.bind(&map_.col_query);
    camera_collision.setSkipPartFlags(dsf::kCollPartNoCamera);
    camera_collision.setClock(ticks);  // follow-camera probes count in the frame's collision_ms
    // The body and the camera each ask a dozen small questions a frame around one place. The fullest corners of the
    // Asylum hold 380 nodes there; a box with more keeps to the whole tree.
    if(map_.col_query.broadPhase()==CollisionBroadPhase::Bvh) {
        if(map_.player_window.init(map_.coll_bvh,384))map_.col_query.setWindow(0,&map_.player_window);
        if(map_.camera_window.init(map_.coll_bvh,256))map_.col_query.setWindow(1,&map_.camera_window);
        api_collision.setWindow(&map_.player_window,.6f);
        camera_collision.setWindow(&map_.camera_window,.3f);
    }
    use_api_collision= !cfg.legacy_player_collision && api_collision.valid();
    // The legacy grid resolver owns one uint32 stamp per source triangle.
    // Burg has153343 triangles (599 KiB). It is not used by the standard
    // CollisionQuery path; allocating both adapters rejected the ten-NPC load.
    // Preserve the explicit legacy mode and its exact existing queries.
    if(use_api_collision)legacy_collision.bind(nullptr);
    else if(!legacy_collision.bind(&map_.world,&map_.col_query)) {
        logf("player collision: legacy stamp allocation failed triangles=%lu heap=%lu",
            (unsigned long)map_.coll.triangle_count,(unsigned long)mallinfo().uordblks);return false;
    }
    legacy_collision.setClock(ticks);
    const uint32_t map_id=world_maps::id(cfg.map);
    if(!(world_maps::hasModule(map_id) ? map_.player_collision_layers.bind(&map_.coll,map_id)
                                       : map_.player_collision_layers.bindSourceFilters(&map_.coll))) {
        logf("player collision: source NPC-only layers incomplete; refusing unsafe map load");return false;
    }
    CollisionFilter bullets;
    if(!world_maps::hasModule(map_id)){bullets.accept=PlayerCollisionLayers::acceptBullet;bullets.user=&map_.player_collision_layers;}
    map_.actors.projectiles.setMapFilter(bullets);
    if(map_.player_collision_layers.count()) {
        if(!api_collision.setTriangleFilter(PlayerCollisionLayers::accept,&map_.player_collision_layers) ||
           !camera_collision.setTriangleFilter(PlayerCollisionLayers::accept,&map_.player_collision_layers) ||
           (!use_api_collision && !legacy_collision.setTriangleFilter(PlayerCollisionLayers::accept,&map_.player_collision_layers))) {
            logf("player collision: source query filter unavailable");return false;
        }
        logf("player collision: %u source non-solid parts excluded from player/camera queries; NPC geometry unchanged",
             map_.player_collision_layers.count());
    }

    if(!map_module_.get().prepareCollision(*this))return false;
    if(!map_module_.get().prepareCamera(*this))return false;

    logf("player collision: %s", use_api_collision ? "engine CollisionQuery" : "legacy grid loop");
    // SceneInfo start_pos is an eye position; the MSB player start is 1.7 m below it.
    player_start= vec3(map_.scene.data().info->start_pos) - Vec3(0, 1.7f, 0);
    player_start_yaw= map_.scene.data().info->start_yaw;
    if(world_maps::is(cfg.map,world_maps::Firelink) && !sceneSpawnPoint(1022960,&player_start,&player_start_yaw)) {
        logf("Firelink source checkpoint 1022960 missing");return false;
    }
    if (cfg.has_start) {
        player_start = Vec3(cfg.start[0], cfg.start[1], cfg.start[2]);
        player_start_yaw = cfg.start[3];
        logf("player start: %.2f %.2f %.2f yaw %.3f (config)", player_start.x, player_start.y, player_start.z, player_start_yaw);
    }
    if (cfg.dev_start_cell && world_maps::is(cfg.map,world_maps::Asylum)) {
        // Region 1812011 MSB (-15.45,184.70,-46.80), yaw -125 degrees; use the converter's
        // game_point_to_runtime/game_yaw_to_runtime convention (mirror Z and yaw direction).
        player_start = msbPointToRuntime(-15.45f, 184.70f, -46.80f);
        player_start_yaw = playerHeading(msbYawToRuntime(-125.0f));
        logf("dev start: post-cutscene region 1812011; intro flag remains unset until opening playback completes");
    }
    if (cfg.dev_boss_arena && world_maps::is(cfg.map,world_maps::Asylum)) {
        // EMEVD region 1812996 center is a direct integration-test start, never a production route.
        // Its center Y (197.0) is below the intact o8510_0000 floor (about 197.62), so use a
        // grounded feet-height start while staying inside the original encounter region.
        player_start = msbPointToRuntime(3.1f, 198.0f, -23.0f);
        player_start_yaw = 0.0f;
        logf("DEV boss arena start at source region 1812996; not a full-route validation");
    }
    if ((persistent_.progression_save_loaded || persistent_.checkpoint_ready_) &&
        !std::strcmp(cfg.map,persistent_.checkpoint_map_) && persistent_.save_data.checkpoint_valid &&
        !cfg.dev_start_cell && !cfg.dev_boss_arena) {
        player_start = persistent_.save_data.checkpoint_position;
        player_start_yaw = persistent_.save_data.checkpoint_yaw;
        logf("progression save: restoring player at checkpoint entity %lu (%.2f %.2f %.2f)",
             (unsigned long)persistent_.save_data.checkpoint_entity, player_start.x, player_start.y, player_start.z);
    }
    if(persistent_.progression_save_loaded && !cfg.has_start && !cfg.dev_start_cell && !cfg.dev_boss_arena &&
       !entry_request_.spawn_entity && !entry_request_.has_position) {
        const uint32_t resume=crowReturnResumeSpawn(persistent_.progression,persistent_.save_data);
        if(resume) {
            if(!sceneSpawnPoint(resume,&player_start,&player_start_yaw))return false;
            logf("crow revisit resume: source entry=%lu; saved bonfire checkpoint=%lu retained",
                 (unsigned long)resume,(unsigned long)persistent_.save_data.checkpoint_entity);
        }
    }
    if(cfg.has_start && !persistent_.taurus_fixture_placed &&
       TaurusInputTest::fixtureSaves(unsigned(cfg.dev_burg_input),cfg.data_root,cfg.save_dir)) {
        player_start={cfg.start[0],cfg.start[1],cfg.start[2]};player_start_yaw=cfg.start[3];
        persistent_.taurus_fixture_placed=true;
        logf("DEV Taurus initial fixture spawn; loaded progression and source checkpoint retained");
    }
    if(cfg.has_start && !persistent_.merchant_fixture_placed &&
       FemaleMerchantInputTest::fixture(cfg.dev_firelink_input,cfg.data_root,cfg.save_dir)) {
        player_start={cfg.start[0],cfg.start[1],cfg.start[2]};player_start_yaw=cfg.start[3];
        persistent_.merchant_fixture_placed=true;
        logf("DEV merchant initial fixture spawn; source checkpoint and loaded progression retained");
    }
    if(cfg.has_start && !persistent_.optional_fixture_placed &&
       (BurgCombatTest::optionalFixtureSaves(unsigned(cfg.dev_burg_input),cfg.data_root,cfg.save_dir) ||
        ((BurgInputTest::combatFixture(cfg.dev_burg_input) || BurgInputTest::movesetFixture(cfg.dev_burg_input) || BurgInputTest::humanityFixture(cfg.dev_burg_input) || BurgInputTest::equipmentFixture(cfg.dev_burg_input) || BurgInputTest::worldInteractionFixture(cfg.dev_burg_input)) && BurgInputTest::isolated(cfg.data_root,cfg.save_dir)))) {
        player_start={cfg.start[0],cfg.start[1],cfg.start[2]};player_start_yaw=cfg.start[3];
        persistent_.optional_fixture_placed=true;
        logf("DEV optional encounter initial fixture spawn; source checkpoint and loaded progression retained");
    }
    if(cfg.has_start && !persistent_.crow_fixture_placed_ &&
       CrowReturnInput::fixture(cfg.dev_crow_input,cfg.data_root,cfg.save_dir)) {
        player_start={cfg.start[0],cfg.start[1],cfg.start[2]};player_start_yaw=cfg.start[3];
        persistent_.crow_fixture_placed_=true;
        logf("DEV crow initial near-nest fixture only; source flags/checkpoint retained");
    }
    if(entry_request_.spawn_entity && !sceneSpawnPoint(entry_request_.spawn_entity,&player_start,&player_start_yaw)) {
        logf("map entry rejected: missing source destination %lu",(unsigned long)entry_request_.spawn_entity);return false;
    }
    if(entry_request_.has_position) {
        player_start=entry_request_.position;player_start_yaw=entry_request_.yaw;
        SurfaceHit floor;
        if(!gameplayCollision().ground(player_start+Vec3(0,MapSeams::kAbove,0),MapSeams::kAbove+MapSeams::kBelow,&floor)) {
            logf("adjacent map anchor unsupported; rollback requested");return false;
        }
    }
    if (!(entry_request_.has_position ? persistent_.player_.arrive(player_start,player_start_yaw,gameplayCollision(),entry_request_.end_action)
                                      : persistent_.player_.place(player_start,player_start_yaw,gameplayCollision()))) {
        logf("map player spawn rejected: existing controller state or unsupported floor at %.3f %.3f %.3f",
             player_start.x,player_start.y,player_start.z);
        return false;
    }
    if(cfg.dev_pressure_npcs) {
        // Development initial placement only. start= already disables save IO.
        // The ordinary input, Lua, navigation, animation and hit paths own the fight.
        const uint32_t ids[3]={1810103,1810110,1810111};
        int indices[3]={-1,-1,-1};Vec3 places[3];bool valid=cfg.dev_pressure_npcs>0 && cfg.dev_pressure_npcs<=3 &&
            cfg.has_start && cfg.combat_pressure && cfg.original_ai && !cfg.title_screen &&
            !persistent_.progression_save_enabled && world_maps::is(cfg.map,world_maps::Asylum) && map_.navmesh.valid();
        for(int n=0;valid && n<cfg.dev_pressure_npcs;++n) {
            for(int i=0;i<map_.actors.actor_count;++i)if(uint32_t(map_.actors.actors[i].entity_id)==ids[n])indices[n]=i;
            NavPoint point;uint8_t slot=0;
            valid=indices[n]>=0 && enemyAiForActor(&map_.actors,indices[n])>=0 &&
                findHollowRangedGoal(map_.navmesh,gameplayCollision(),player.position(),player.position(),3.0f,
                                    false,0,places,n,&point,&slot);
            if(valid)places[n]=point.pos;
        }
        if(valid) {
            for(int i=0;i<map_.actors.actor_count;++i) {
                Actor& actor=map_.actors.actors[i];int selected=-1;
                for(int n=0;n<cfg.dev_pressure_npcs;++n)if(indices[n]==i)selected=n;
                if(selected<0) {
                    actor.visit_enabled=false;map_.actors.world.setVisible(actor.ch,false);
                    map_.actors.combat.setEnabled(actor.combat,false);map_.actors.anim.stop(map_.actors.world.animation(actor.ch));
                    continue;
                }
                actor.home=places[selected];actor.home_yaw=std::atan2(player.position().x-actor.home.x,player.position().z-actor.home.z);
                map_.actors.world.setPosition(actor.ch,actor.home);map_.actors.world.setYaw(actor.ch,actor.home_yaw);
                map_.actors.combat.setPosition(actor.combat,actor.home);
                map_.actors.enemy_ai[enemyAiForActor(&map_.actors,i)].controller.reset(actor.home);
                playIdle(&map_.actors,actor,0);
                logf("DEV pressure initial entity=%ld pos=(%.5f %.5f %.5f) yaw=%.5f source_HP=%.0f",(long)actor.entity_id,
                    actor.home.x,actor.home.y,actor.home.z,actor.home_yaw,actor.health);
            }
            logf("DEV pressure scene: %d original melee actors; initial placement only; saves disabled",cfg.dev_pressure_npcs);
        } else logf("DEV pressure scene rejected: requires explicit start, source AI, valid navmesh, 1..3 bound melee actors and disabled saves");
    }
    map_.starting_treasure_pos= msbPointToRuntime(-13.60f, 184.74f, -45.24f);
    map_.starting_treasure_floor_corrected= false;
    spawn_to_treasure_x= map_.starting_treasure_pos.x - player_start.x;
    spawn_to_treasure_z= map_.starting_treasure_pos.z - player_start.z;
    map_.treasure_near_start_floor=
        spawn_to_treasure_x * spawn_to_treasure_x + spawn_to_treasure_z * spawn_to_treasure_z <= 2.5f * 2.5f &&
        std::fabs(map_.starting_treasure_pos.y - player_start.y) <= 0.25f;
    if (!map_.treasure_near_start_floor) {
        logf("starting treasure 1811600 interaction height uses MSB y %.2f (spawn floor not comparable)",
             map_.starting_treasure_pos.y);
    } else {
        logf("starting treasure 1811600 interaction height awaits grounded player sample; source MSB Y %.2f",
             map_.starting_treasure_pos.y);
    }
    active_respawn_position= player_start;
    active_respawn_yaw= player_start_yaw;
    active_respawn_entity= world_maps::is(cfg.map,world_maps::Firelink) ? 1022960 :
        world_maps::is(cfg.map,world_maps::Asylum) ? 1812900 : 0;
    active_respawn_source= "initial source start";

    if (world_maps::is(cfg.map,world_maps::Asylum)) {
        Vec3 spawn;
        float yaw = 0.0f;
        if (sceneSpawnPoint(1812900, &spawn, &yaw)) {
            active_respawn_position = spawn;
            active_respawn_yaw = yaw;
            active_respawn_entity = 1812900;
            active_respawn_source = "MSB spawn point 1812900";
            logf("respawn anchor: source MSB spawn point 1812900");
        } else {
            logf("respawn anchor: MSB spawn point 1812900 unavailable; using scene start fallback");
        }
    }
    if ((persistent_.progression_save_loaded || persistent_.checkpoint_ready_) &&
        persistent_.save_data.checkpoint_valid &&
        !cfg.dev_start_cell && !cfg.dev_boss_arena) {
        active_respawn_position = persistent_.save_data.checkpoint_position;
        active_respawn_yaw = persistent_.save_data.checkpoint_yaw;
        active_respawn_entity = persistent_.save_data.checkpoint_entity;
        active_respawn_source = "progression save checkpoint";
    }

    if (persistent_.progression_save_enabled && !persistent_.worker_started_ &&
        !(persistent_.worker_started_ = persistent_.save_worker.start(persistent_.progression_save_path))) {
        persistent_.progression_save_enabled = false;
        logf("progression save: worker unavailable; automatic saving disabled");
    }
    persistent_.progression_save_attempted_revision= 0;
    persistent_.progression_save_written_revision= 0;
    persistent_.save_failures_seen= 0;
    persistent_.save_retry_after= 0;

    if (!persistent_.progression_save_enabled && persistent_.progression_save_path[0] && ui_ready)
        ui.postMessage("Save unavailable - existing files preserved",8.0f,true);

    map_.actors.player_loadout=&persistent_.progression;
    player_equipment_masks= false;

    configurePlayerItems();

    last_safe_soul_position= player.position();
    recovery_hint= false;

    follow.reset(player.position(), player.yaw(), &cameraCollision());

    traceCamera();
    avatar_ready= map_.actors.player_model >= 0 && map_.actors.scratch_model && gameplayCollision().valid();
    player_appearance_logged= false; rendered_player_human= false;
    if (avatar_ready) {
        const CharacterData& c = playerView(&map_.actors); // the packs committed at map load (loadActors)
        const char* pname = map_.actors.models[map_.actors.player_model].name;
        logf("player model: %s", pname);
        for (uint32_t id : {0u, 200u, 500u, 701u, 2000u}) {
            if (animationIndex(c, id) < 0) { logf("game: missing %s animation %lu", pname, (unsigned long)id); avatar_ready = false; }
        }
        if(!strcmp(pname,"c0000")) {
            uint64_t bits=0;for(unsigned i=0;i<c.material_count;++i)
                if(c.materials[i].reserved && c.materials[i].reserved<=64)bits|=1ull<<(c.materials[i].reserved-1);
            const uint64_t required=(c.format_version==dsf::kCharVersion || !persistent_.progression.hair()?player_body_source::kBaseBodyBits:player_body_source::kBodyBits)|15u|equipmentDisplayMask(persistent_.progression);
            if((bits&(required&~(1ull<<31)))!=(required&~(1ull<<31))){logf("player equipment required body/armor display bindings missing bits=%016llx required=%016llx",(unsigned long long)bits,(unsigned long long)required);return false;}
        }
        // Evades follow the motion recorded in the evade clips (c0000: forward, back and side rolls;
        // c2500: backstep and two sidesteps), read through the root motion the converter keeps.
        const int evades = bindPlayerEvades(&map_.actors,player,equippedActionInputs(persistent_.progression),playerRollClass());
        logf("player evades: %d clips with recorded motion%s", evades, evades ? "" : " (constant-speed roll)");
        if(!strcmp(pname,"c0000"))
            logf("player roll source: cost=%.1f admission=stamina>%.1f; native integer debit floor=-50",
                 player_source::kRollStaminaCost,player_source::kRollMinimumStamina);
        AnimationClips clips;
        if (animationIndex(c, 7060) >= 0 && animationIndex(c, 7061) >= 0 && animationIndex(c, 7062) >= 0) {
            clips.jump_start = 7060;  // c0000: take-off, in the air, landing
            clips.jump_air = 7061;
            clips.jump_land = 7062;
        }
        // walking locked on: back, left and right steps (the model's +x is its left; 202 moves along +x)
        if (animationIndex(c, 201) >= 0 && animationIndex(c, 202) >= 0 && animationIndex(c, 203) >= 0) {
            clips.walk_back = 201;
            clips.walk_left = 202;
            clips.walk_right = 203;
        }
        // Combat: reactions and the death take their clips' lengths; the guard is a layer over the upper
        // body (c0000: 100 brings the shield up, 1 holds it; 110 a broken guard). c2500 as the player:
        // 2200 is its death.
        CombatSettings combat_settings;
        auto clipSeconds = [&](uint32_t id) { const int ai = animationIndex(c, id); return ai >= 0 ? c.anims[ai].duration : 0.0f; };
        if (clipSeconds(2000) > 0) combat_settings.stagger_time = clipSeconds(2000);
        if (clipSeconds(110) > 0) {
            clips.guard_break = 110;
            combat_settings.guard_break_time = clipSeconds(110);
        }
        for (uint32_t id : {6065u, 2200u, 9000u}) {
            if (clipSeconds(id) <= 0) continue;
            clips.death = id;
            combat_settings.death_time = clipSeconds(id);
            break;
        }
        int guard_bone = -1;
        for (uint32_t b = 0; b < c.bone_count && guard_bone < 0; b++)
            if (!strncmp(c.bones[b].name, kGuardLayerBone, sizeof(c.bones[b].name))) guard_bone = int(b);
        map_.actors.guard_mask = static_cast<uint8_t*>(malloc(c.bone_count));
        map_.actors.player_pose = static_cast<LocalTq*>(malloc(2 * c.bone_count * sizeof(LocalTq)));
        if (clipSeconds(1) > 0 && map_.actors.guard_mask && boneSubtreeMask(c, guard_bone, map_.actors.guard_mask)) {
            clips.guard = 1;
            // Legacy pose fallback; source-bound blocks use the native guard-action
            // table and ESD140/141/142 + guardmotionCategory*5 through the controller.
            if(clipSeconds(140)>0) {
                clips.guard_hit=140;clips.guard_hit_seconds=clipSeconds(140);
            }
            if (clipSeconds(100) > 0) {
                clips.guard_start = 100;
                clips.guard_start_seconds = clipSeconds(100);
            }
        }
        player.setResourceMaximums(equippedMaxHealth(persistent_.progression),equippedMaxStamina(persistent_.progression));
        applyResistances(persistent_.progression,persistent_.player_.effects());
        if(!persistent_.player_.applyResumeHealth()) {
            logf("player vitals resume rejected after placement/maxima; no HP or effect reset");return false;
        }
        for(unsigned k=0;k<ailment_source::kKinds;++k) {
            const auto& a=persistent_.player_.effects().ailment(ailment_source::Kind(k));
            logf("player vitals HP=%.9f status=%u effect=%lu tolerance=%u/%u remaining=%.9f interval=%.9f carry=%.9f",
                player.health(),k,(unsigned long)a.effect,unsigned(a.tolerance),unsigned(a.capacity),a.remaining,a.tick_wait,a.carry);
        }
        applyKnightGuard(persistent_.progression.shield(),&combat_settings,persistent_.progression.stats(),false,
                         persistent_.progression.wearFactor(ItemKind::Weapon,persistent_.progression.shield()));
        applyKnightArmor(persistent_.progression,&combat_settings,player.health()/player.maxHealth());
        if(!strcmp(map_.actors.models[map_.actors.player_model].name,"c0000"))
            applyKnightResources(persistent_.progression,&combat_settings);
        logf("player source stats STR=%u DEX=%u HP=%u (HP scale 100/659) defense=%.2f/%.2f/%.2f/%.2f magic=%.2f fire=%.2f lightning=%.2f",
             unsigned(persistent_.progression.stats().get(Attribute::Strength)),unsigned(persistent_.progression.stats().get(Attribute::Dexterity)),persistent_.progression.stats().sourceHp(),
             combat_settings.source_defense[0],combat_settings.source_defense[1],combat_settings.source_defense[2],combat_settings.source_defense[3],
             combat_settings.source_defense[4],combat_settings.source_defense[5],combat_settings.source_defense[6]);
        player.setCombatSettings(combat_settings);
        if(!strcmp(map_.actors.models[map_.actors.player_model].name,"c0000"))applyPlayerBuffSettings(); // an effect outlives a map change
        logf("player native resources enabled=%u regen=%.3f load_scale=%.3f floor=%.0f poise=%.1f reset=%.6f guard_level=%u",
             unsigned(combat_settings.native_stamina),combat_settings.native_regen,combat_settings.load_regen_scale,
             combat_settings.stamina_floor,combat_settings.poise_max,combat_settings.poise_recovery,unsigned(combat_settings.source_guard_level));
        bindPlayerReactionWindows(&map_.actors,player,equippedActionInputs(persistent_.progression),persistent_.progression.shield());
        player_animation.setClips(clips);
        if(!configurePlayerHands()){logf("player moveset required source bindings unavailable");return false;}
        logf("player guard legacy fallback clip=%lu seconds=%.3f; native table selects140/141/142 with TAE gates",
             (unsigned long)clips.guard_hit,clips.guard_hit_seconds);
        logf("player combat: L guard %s, hit reaction a%05lu %.2f s, guard break a%05lu %.2f s, death a%05lu %.2f s",
             clips.guard ? (clips.guard_start ? "(clips 100 then 1, layered from Spine up)" : "(clip 1 layered from Spine up)")
                         : "(no guard clip: no layer)", (unsigned long)clips.stagger,
             combat_settings.stagger_time, (unsigned long)(clips.guard_break ? clips.guard_break : clips.stagger),
             combat_settings.guard_break_time, (unsigned long)clips.death, combat_settings.death_time);
        logf("player jump: %s", clips.jump_start ? "take-off / air / landing clips" : "run-cycle frame held in the air");
        logf("player lock-on: D-Pad up, %s", clips.walk_back ? "strafe clips 201-203" : "strafes with the walk clip");
        CharacterController::LadderClip ladder_clips[CharacterController::kLadderMoves];
        const bool climbs = ladderClips(c, ladder_clips) && player.setLadderClips(ladder_clips);
        CharacterController::LadderClip slide_clips[4];
        const bool has_slides=ladderSlideClips(c,slide_clips);
        const bool slides=player.setLadderSlideClips(has_slides?slide_clips:nullptr);
        logf("player ladder slide source7000/7001/7005/7002 ready=%u; HKX root motion; no held-B release cancel in source251..253",unsigned(slides));
        logf("player ladders: %s", climbs ? "climbs with A (clips 7010-7024)" : "no ladder clips");
        map_.actors.player_combat = map_.actors.combat.add(CombatantDesc{0.32f, 1.65f, 0}, player.position());
        map_.actors.combat_log = cfg.combat_log;
        if(cfg.combat_log)map_.actors.combat.setContactObserver([](const SweepContactWitness& c,void* user){
            auto& a=*static_cast<Actors*>(user);
            if(a.overlap_records>=128){++a.overlap_omitted;return;}++a.overlap_records;
            logf("combat overlap serial=%lu attacker=%d target=%d swing=%d part=%d substep=%u/%u blade_a=(%.9f %.9f %.9f) blade_b=(%.9f %.9f %.9f) target_a=(%.9f %.9f %.9f) target_b=(%.9f %.9f %.9f) radii=%.9f/%.9f distance_squared=%.9f origin=accepted-sweep-not-damage-result",
                (unsigned long)a.overlap_records,c.attacker,c.target,c.swing,c.part,unsigned(c.substep),unsigned(c.substeps),
                c.blade_a.x,c.blade_a.y,c.blade_a.z,c.blade_b.x,c.blade_b.y,c.blade_b.z,
                c.target_a.x,c.target_a.y,c.target_a.z,c.target_b.x,c.target_b.y,c.target_b.z,
                c.blade_radius,c.target_radius,c.distance_squared);
        },&map_.actors);
        map_.actors.combat_pressure = cfg.combat_pressure;
        logf("combat: %s, blade %s, %d targets", map_.actors.player_combat >= 0 ? "player attacks with R light / Y heavy" : "unavailable",
             c.hit_volume_count ? c.hit_volumes[0].name : "none", map_.actors.actor_count);
        logf("Broadsword source heavy: a53_3300 %s; a53_3301 full-imports the same motion/events",
             animationIndex(c,533300)>=0?"available":"not in the view (a23 pack not loaded; heavy action refused)");
        if(map_.actors.weapon_packs_active)logPlayerWeaponPacks(&map_.actors,"player-start");
    }
    game_mode= cfg.game && cfg.bench <= 0 && avatar_ready;
    if (cfg.game && !game_mode && cfg.bench <= 0)
        logf("game unavailable: run scripts/convert_gameplay_assets.sh; debug viewer remains available");
    if(cfg.game && !game_mode && world_maps::is(cfg.map,world_maps::Burg)) {
        logf("Burg gameplay load rejected: player resources unavailable");return false;
    }

    if(cfg.dev_burg_input==TaurusTowerInput::kMode &&
       (!world_maps::is(cfg.map,world_maps::Burg) || !cfg.has_start || !cfg.original_ai || cfg.dev_burg_no_npcs ||
        active_respawn_entity!=burg_source::kCheckpoint || !persistent_.progression.flag(burg_source::kBonfireFlag) ||
        persistent_.progression.flag(taurus_source::kEntranceSeen) || persistent_.progression.flag(taurus_source::kBattle) ||
        persistent_.progression.flag(taurus_source::kDefeated))) {
        logf("Taurus tower input41 rejected: requires explicit initial arena fixture, retained Burg1012962 checkpoint and unactivated living source boss");return false;
    }
    if(cfg.dev_burg_input==BurgInputTest::kWorldToTaurus || BurgInputTest::worldVictory(cfg.dev_burg_input)) {
        if(!world_maps::is(cfg.map,world_maps::Burg) || cfg.has_start || !cfg.original_ai ||
           active_respawn_entity!=burg_source::kCheckpoint || !persistent_.progression.flag(burg_source::kBonfireFlag) ||
           persistent_.progression.flag(taurus_source::kDefeated)) {
            logf("Burg world input%d rejected: requires ordinary Burg1012962 checkpoint, original AI, living Taurus and no start override",cfg.dev_burg_input);return false;
        }
        if(BurgInputTest::worldVictory(cfg.dev_burg_input)) {
            if(persistent_.progression.flag(taurus_source::kEntranceSeen) || persistent_.progression.flag(taurus_source::kBattle)) {
                logf("Burg world victory43 rejected: source entrance/battle must be unactivated at the bonfire");return false;
            }
            development_.victory_input=cfg.dev_burg_input==BurgInputTest::kTaurusDeathRetry?TaurusVictoryRun::deathRetryFromBonfire():TaurusVictoryRun::fromBonfire();
        }
        development_.burg_world_trace.reset(new(std::nothrow) BurgWorldTrace);
        if(!development_.burg_world_trace){logf("Burg world trace allocation failed bytes=%u",unsigned(sizeof(BurgWorldTrace)));return false;}
        logf("Burg world trace: owner=development bytes=%u capacity=%u standard_mode_allocation=0",unsigned(sizeof(BurgWorldTrace)),BurgWorldTrace::kCapacity);
    }
    // Entry, Continue and respawn: every residency unit near the placed player wakes before the
    // first frame, so no required actor appears late (a failed wake logs and retries in play).
    updateActorResidency(&map_.actors,&renderer,player.position(),true);
    afterActorResidency(false); // preloadMap sets the budget with the claim
    return true;
}
}
