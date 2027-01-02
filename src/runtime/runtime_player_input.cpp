#include "bonfire_ui.h"
#include "game_runtime.h"
#include "source_boss.h"
#include "gameplay/combat/context_source_tables.h"
#include "gameplay/combat/fall_damage.h"
#include "runtime/homeward_return.h"
#include "gameplay/boss/bell_gargoyle_fog_source.h"
namespace ds::runtime {
using namespace ds::app;
void GameRuntime::decodeEvadeInput(u32 down,u32 held,u32 up,float dt) {
    // Source ladder ESD owns movement and InterruptAttack. B cannot leave a
    // deferred roll/jump edge that fires when the actor exits the ladder.
    if(player.state()==CharacterState::Climbing) {
        b_tracking=b_jump_press=pending_roll=pending_jump=false;b_held_time=0;return;
    }
    if (down & KEY_B) {
        b_jump_press = since_run_input <= 0.35f;
        if (b_jump_press) pending_jump = true;
        b_tracking = true;
        b_held_time = b_jump_press ? 0.20f : 0.0f;
    }
    if (b_tracking && (held & KEY_B)) b_held_time += dt;
    if (b_tracking && (up & KEY_B)) {
        if (b_held_time < 0.20f && !b_jump_press) pending_roll = true;
        b_tracking = b_jump_press = false;
    }
}
void GameRuntime::synchronizePlayerPassage() {
    const auto result=map_.player_passage.synchronize(player,gameplayCollision());
    if(result==GroundedActionPassage::End::None)return;
    // Ruling R12: the Bell Gargoyle entry fog walk (11015390, clip 7410) that ends with the living player on the
    // arena side of wall 1011990 (its source line; the face point lies beyond it) marks this life's walk. Finished
    // or Recovered: the walk may leave the capsule just past the landing and return it to its last supported point.
    // Compared by entity: each translation unit has its own copy of the constexpr source.
    const auto* walked=map_.player_passage.source();
    if(walked && walked->entity==bell_gargoyle_source::kEntry.entity && player.health()>0 &&
       (result==GroundedActionPassage::End::Finished || result==GroundedActionPassage::End::Recovered)) {
        const float ex=walked->line_b[0]-walked->line_a[0],ez=walked->line_b[2]-walked->line_a[2];
        const Vec3 at=player.position();
        const float side=ex*(at.z-walked->line_a[2])-ez*(at.x-walked->line_a[0]);
        const float face=ex*(walked->face[2]-walked->line_a[2])-ez*(walked->face[0]-walked->line_a[0]);
        if(side*face>0)map_.actors.gargoyle_walked_this_life=true;
        logf("Bell Gargoyle entry fog walk end=%u arena_side=%u: walked this life=%u",unsigned(result),unsigned(side*face>0),
             unsigned(map_.actors.gargoyle_walked_this_life));
    }
    if(result!=GroundedActionPassage::End::RecoveryFailed && result!=GroundedActionPassage::End::PlacementChanged && player.grounded())
        last_safe_soul_position=player.position();
    logf("player passage end=%u clip=%lu serial=%lu grounded=%u HP=%.9f feet=%.7f %.7f %.7f exemption=%u",
        unsigned(result),(unsigned long)player.actionClipId(),(unsigned long)player.actionSerial(),unsigned(player.grounded()),
        player.health(),player.position().x,player.position().y,player.position().z,unsigned(map_.player_passage.exempt()));
}
// dev_tour: the player is healed every frame so that enemies stay a load and not an end; a killing blow is reported
// and the ordinary respawn runs before the next point.
bool GameRuntime::updateTour(float dt) {
    if (player.health() <= 0) {
        if (!tour_died_) logf("map tour: point %lu player died", (unsigned long)tour_.number());
        tour_died_ = true;
        return true;
    }
    tour_died_ = false;
    player.heal(player.maxHealth());
    switch (tour_.update(dt, map_.sstats.loading)) {
        case MapTour::Step::None: break;
        case MapTour::Step::Place:
            releaseLock(LockLoss::Reset);
            player.setStart(tour_.point(), 0, &gameplayCollision());
            player_animation.reset();
            follow.reset(player.position(), player.yaw(), &cameraCollision());
            fixed_clock.reset();
            last_safe_soul_position = player.position();
            break;
        case MapTour::Step::Measure: {
            const Vec3 feet = player.position();
            logf("map tour: point %lu/%lu measuring at=%.2f,%.2f,%.2f moved=%.2f grounded=%u settle_s=%.1f linear_free=%lu "
                 "heap_used=%lu", (unsigned long)tour_.number(), (unsigned long)tour_.count(), feet.x, feet.y, feet.z,
                 length(feet - tour_.point()), unsigned(player.grounded()), tour_.settleSeconds(),
                 (unsigned long)linearSpaceFree(), (unsigned long)mallinfo().uordblks);
            break;
        }
        case MapTour::Step::Finished:
            logf("map tour: finished %lu points", (unsigned long)tour_.count());
            return false;
    }
    return true;
}
bool GameRuntime::updatePlayer(Frame& frame_state) {
    // A paused game reads no combat input: a left attack waiting for Y must not fire after it (the
    // input barrier in handleInput resets it too; this keeps updatePlayer correct on its own).
    if(paused)left_chord.reset();
    if (bench.active) {
        // Scripted camera: settle (streaming idle for 1 s, at most 15 s), then a 360 degree turn.
        bench.phase_time += frame_state.dt;
        if (bench.phase == 1) {
            bench.settled_time = map_.sstats.loading ? 0.0f : bench.settled_time + frame_state.dt;
            if (bench.settled_time > 1.0f || bench.phase_time > 15.0f) {
                bench.phase = 2;
                bench.phase_time = 0;
                bench.base_yaw = cam.yaw();
                bench.cur = Benchmark::PointStats();
            }
        } else if (bench.phase_time >= cfg.bench) {
            const char* name = bench.point < 0 ? "start" : map_.scene.data().entities[bench.point].name;
            Benchmark::writeRow(bench.out, bench.point, name, bench.cur);
            bench.point++;
            if (bench.point >= int(map_.scene.data().entity_count)) {
                Benchmark::writeRow(bench.out, -2, "total", bench.total);
                logf("benchmark finished: %lu frames, mean %.2f ms, max %.2f ms, %lu over 34 ms",
                     (unsigned long)bench.total.frames, bench.total.frame_ms / (bench.total.frames ? bench.total.frames : 1),
                     bench.total.max_frame_ms, (unsigned long)bench.total.over_budget);
                return false;
            }
            placeAtEntity(&cam, map_.scene.data().entities[bench.point]);
            bench.phase = 1;
            bench.phase_time = bench.settled_time = 0;
        }
        if (bench.phase == 2)
            cam.teleport(cam.position(), bench.base_yaw + 6.2831853f * (bench.phase_time / cfg.bench), cam.pitch());
    } else if (game_mode && !paused) {
        if (tour_.count() && !updateTour(frame_state.dt)) return false;
        decodeEvadeInput(frame_state.down,frame_state.held,frame_state.up,frame_state.dt);
        if(!ui.menuOpen() && !ui.dialogueActive() && !heldBow(persistent_.progression.weapon())){
            // The Remastered layout has a button for each: ZR takes the heavy attack's part in the chords, L none.
            const auto decoded=combat_chords.decode(frame_state.down,frame_state.held,frame_state.up,remastered_layout_?
                CombatChords::Keys{KEY_A,KEY_R,KEY_ZR,0,KEY_ZL}:CombatChords::Keys{KEY_A,KEY_R,KEY_Y,KEY_L,KEY_ZL});
            // Left-hand weapon bindings (task 9): L press and the L+Y parry chord follow the left
            // item's enableGuard/enableParry (leftHandCommand); a shield keeps the old bindings.
            // With a parry-capable left weapon, L's attack waits for Y (LeftHandChord::kWindow).
            auto chord=decoded;
            const bool l_down=(frame_state.down&KEY_L)!=0,both=persistent_.player_.hands().mode()==HumanoidWeaponMode::RightTwoHand;
            const auto left_rules=leftHandRules(persistent_.progression.shield());
            chord.command=remastered_layout_?leftHandCommand(decoded.command,l_down,left_rules,both):
                left_chord.update(decoded.command,l_down,((frame_state.held|frame_state.down)&KEY_L)!=0,frame_state.dt,left_rules,both);
            if(chord.command!=CombatInputBuffer::Command::None){combat_input.submit(chord.command);
                logf("player combat chord command=%u consumed=%lx raw=%lx/%lx/%lx",unsigned(chord.command),(unsigned long)chord.consumed,
                    (unsigned long)frame_state.down,(unsigned long)frame_state.held,(unsigned long)frame_state.up);}
            frame_state.down&=~chord.consumed;frame_state.held&=~chord.consumed;frame_state.up&=~chord.consumed;
        } else left_chord.reset();
        updateLockAndInteractions(frame_state);
        const bool autoplay_run = applyDevelopmentInput(frame_state) || (cfg.dev_crow_input==6 && development_.crow_input.run);
        const bool lens=updateBinoculars(frame_state);
        // R: light attack, Y: heavy attack; a press is kept 0.4 s so it can chain into the combo
        if((frame_state.down&KEY_X) && !ui.menuOpen() && !ui.dialogueActive() && player.health()>0 && !opening_handoff) {
            if(persistent_.progression.cycleQuickSlot())logf("quick item cycled slot=%u goods=%lu",
                unsigned(persistent_.progression.activeQuickSlot()),(unsigned long)persistent_.progression.consumable());
        }
        if((frame_state.down&(kActSpell|kActLeftHand|kActRightHand)) && !ui.menuOpen() && !ui.dialogueActive() && player.health()>0 && !opening_handoff) {
            if((frame_state.down&kActSpell) && !spell_use.active())cyclePlayerSpell();
            if(frame_state.down&(kActLeftHand|kActRightHand))swapPlayerHand((frame_state.down&kActLeftHand)!=0);
        }
        if (frame_state.down & KEY_DDOWN) combat_input.submit(CombatInputBuffer::Command::Item,persistent_.progression.consumable());
        const bool bow_equipped=heldBow(persistent_.progression.weapon());
        const bool precision_safe=map_.bow_camera && bow_equipped && !opening_handoff &&
            (!map_.cameras.active() || map_.cameras.active()==map_.bow_camera) &&
            !estus_use.active() && !soul_item_use.active() && !bomb_use.active() && !spell_use.active() && !effect_item_use.active() && !ui.menuOpen() && !ui.dialogueActive() &&
            player.health()>0 && player.state()!=CharacterState::Staggered && player.state()!=CharacterState::Climbing &&
            player.state()!=CharacterState::Rolling && player.state()!=CharacterState::Jumping;
        const bool was_aiming=bow_aim.active();
        bow_aim.settings=lens?lensView():BowAim::Settings{};
        if(bow_aim.update(lens || (frame_state.held&KEY_L)!=0,lens || precision_safe,player.position(),follow.yaw(),follow.pitch(),
                          frame_state.camera_stick.x!=0?frame_state.camera_stick.x:frame_state.in.move_x,
                          frame_state.camera_stick.y!=0?frame_state.camera_stick.y:frame_state.in.move_z,frame_state.dt,map_.col_query)) {
            if(lock.locked())releaseLock(LockLoss::Manual);
            frame_state.in.move_x=frame_state.in.move_z=0;
        }
        if(was_aiming!=bow_aim.active() || ((frame_state.down&KEY_L) && !bow_aim.active()))
            logf("player precision aim active=%u permitted=%u state=%u bow=%u collision=%u camera=%lu yaw=%.3f pitch=%.3f",
                 unsigned(bow_aim.active()),unsigned(precision_safe),unsigned(player.state()),unsigned(bow_equipped),
                 unsigned(map_.col_query.valid()),(unsigned long)map_.cameras.active().id,bow_aim.yaw(),bow_aim.pitch());
        // A launcher fires from its own hand: R the right one, L a crossbow in the left. It has no melee attacks. Both hands
        // on a crossbow: L fires it too (ESD chr/c0000 1:0, conditions 31.6/31.7). The left item rests while they hold the right one.
        const bool both_hands=persistent_.player_.hands().mode()==HumanoidWeaponMode::RightTwoHand;
        const auto* right_launcher=rangedWeapon(persistent_.progression.weapon());
        const bool left_crossbow=!bow_equipped && !both_hands && rangedWeapon(persistent_.progression.shield());
        if(right_launcher) {
            using Command=CombatInputBuffer::Command;
            const auto queued=combat_input.command();
            if(queued==Command::Light || queued==Command::Heavy || queued==Command::Kick || queued==Command::JumpAttack)combat_input.clear();
            // L aims a bow, and the arrows change while it does; with a crossbow L is the left hand's and L+Y its parry.
            if((frame_state.down&(remastered_layout_?KEY_ZR:KEY_Y)) && (right_launcher->bow || !(frame_state.held&KEY_L)) && !bow_use.active() && (player.state()==CharacterState::Idle || player.moving())) {
                if(persistent_.progression.cycleAmmo(right_launcher->ammo)) {
                    if(ui_ready)ui.postItemMessage({ds::ui::ItemSpace::Weapon,persistent_.progression.ammo()}," selected",1.5f);
                    logf("player ammo cycled id=%lu",(unsigned long)persistent_.progression.ammo());
                } else if(ui_ready)ui.postMessage(right_launcher->bow?"No other arrows for this bow":"No other bolts",1.5f,true);
            }
        }
        if(left_crossbow && combat_input.command()==CombatInputBuffer::Command::Parry)combat_input.clear();
        const bool fire_right=right_launcher && (frame_state.down&(both_hands && !right_launcher->bow?KEY_R|KEY_L:KEY_R));
        const bool fire_left=left_crossbow && (frame_state.down&KEY_L);
        if((fire_right || fire_left) && !ui.menuOpen() && !ui.dialogueActive() && !bow_use.active() && !estus_use.active() &&
           !soul_item_use.active() && !bomb_use.active() && !spell_use.active() && !effect_item_use.active()) {
            float yaw=player.yaw();const Vec3 gap=lock.targetFeet()-player.position();
            if(bow_aim.active())yaw=bow_aim.yaw();
            else if(lock.locked() && gap.x*gap.x+gap.z*gap.z>0.01f)yaw=std::atan2(-gap.x,-gap.z);
            drawLauncher(!fire_right,yaw);
        }
        // A catalyst casts the selected spell from its hand: R for the right hand, L for the left
        // (the original's R1/L1 with a catalyst; no left cast while both hands hold the right weapon, RVA 0x397260).
        // No melee command is queued for a catalyst hand.
        const bool right_catalyst=magic_source::catalyst(persistent_.progression.weapon())!=nullptr;
        const bool left_catalyst=!both_hands && magic_source::catalyst(persistent_.progression.shield())!=nullptr;
        if(((frame_state.down&KEY_R) && right_catalyst) || ((frame_state.down&KEY_L) && left_catalyst && !(frame_state.down&KEY_R))) {
            beginSpellCast((frame_state.down&KEY_R) && right_catalyst ? 1 : 0);
            frame_state.down&=~(KEY_R|KEY_L);frame_state.held&=~KEY_L;
        }
        // ZR is the original's R2 (heavy attack) where the console has it; Y keeps heavy for the Old 3DS.
        if (!right_launcher && !right_catalyst && (frame_state.down & (KEY_R | KEY_Y | KEY_ZR)) && persistent_.progression.weapon())
            combat_input.submit((frame_state.down&KEY_R)?CombatInputBuffer::Command::Light:
                ((frame_state.down&KEY_Y) && (frame_state.held&KEY_L))?leftHandCommand(CombatInputBuffer::Command::Parry,false,leftHandRules(persistent_.progression.shield()),
                    persistent_.player_.hands().mode()==HumanoidWeaponMode::RightTwoHand):CombatInputBuffer::Command::Heavy);
        if(pending_roll)combat_input.submit(CombatInputBuffer::Command::Roll);
        if(pending_jump)combat_input.submit(CombatInputBuffer::Command::Jump);
        pending_roll=pending_jump=false;
        if(player.health()<=0 || player.state()==CharacterState::Climbing || ui.menuOpen() || ui.dialogueActive())
            combat_input.clear();
        if(map_.crow_nest.busy() || map_.crow_nest.departureReady()) {
            frame_state.in.move_x=frame_state.in.move_z=0;frame_state.held&=~(KEY_L|KEY_R|KEY_B);
            combat_input.clear();b_tracking=b_jump_press=false;pending_jump=pending_roll=false;
        }
        PlayerInput pi;
        pi.move_x = frame_state.in.move_x;
        pi.move_z = frame_state.in.move_z;
        pi.run = autoplay_run || (b_tracking && b_held_time >= 0.20f);
        pi.ladder_slide=player.state()==CharacterState::Climbing && (frame_state.down&KEY_B);
        pi.lock_on = bow_aim.active() || lock.locked();
        pi.lock_target = bow_aim.active()?bow_aim.facing(player.position()):lock.targetFeet();
        if(bow_aim.active())pi.run=false;
        // A left item without enableGuard never guards: a weapon attacks on L instead (leftHandCommand), a catalyst casts.
        // In both hands the right weapon guards, and the left item does not count.
        const auto* left_item=supportedEquipment(persistent_.progression.shield());
        const bool can_guard=both_hands?twoHandGuard(supportedEquipment(persistent_.progression.weapon())):
            left_item && left_item->can_guard;
        pi.guard = (frame_state.held & KEY_L) != 0 && can_guard && !bow_equipped && !left_crossbow;
        // the live actors near the player are bodies it cannot walk through
        Body bodies[kMaxActors+1];
        int body_count = 0;
        const auto& pair=map_.actors.critical;
        const bool paired_body_disabled=pair.active() && player.actionClipId()==pair.motion->clip &&
            sourceActionFlag(playerView(&map_.actors),unsigned(pair.attacker_anim),
                             player.actionClipTime()*pair.clock.attacker_end,50);
        for (int i = 0; i < map_.actors.actor_count; i++) {
            const Actor& a = map_.actors.actors[i];
            if (!a.aliveForGameplay() || paired_body_disabled || a.combat < 0) continue;
            if(a.critical_reserved) {
                const auto& data=map_.actors.models[a.model].data;
                if(sourceActionFlag(data,unsigned(pair.victim_anim),pair.clock.time,39) ||
                   sourceActionFlag(data,unsigned(pair.victim_anim),pair.clock.time,50))continue;
            }
            CharTransform at;
            map_.actors.world.getTransform(a.ch, &at);
            const Vec3 f = at.position, d = f - player.position();
            if (d.x * d.x + d.z * d.z > 4.0f * 4.0f) continue;
            bodies[body_count].feet = f;
            bodies[body_count].radius = 0.35f;  // as its CombatWorld capsule
            bodies[body_count].height = 1.7f;
            body_count++;
        }
        // The rim of the Firelink well. The game walks characters on the l collision bank, where the rim is 0.2 m higher (top y -58.12)
        // than in the h bank this map is converted from (-58.32, in reach of a runner over the rubble, who then falls in):
        // m10_02_00_00 h0008B2/l0008B2. Nobody gets in from above either: once the feet are below the top, the body is moved
        // out sideways in one tick, 1.37 m from the well's axis, and stands on the ground outside.
        if(world_maps::is(cfg.map,world_maps::Firelink) && body_count<kMaxActors+1)
            bodies[body_count++]={Vec3(-40.38f,-60.f,-53.08f),1.05f,1.88f};
        if(map_.actors.taurus_boss.active() && map_.actors.taurus_controller.hp()>0 && body_count<kMaxActors+1) {
            bodies[body_count++]={map_.actors.taurus_boss.feet(),taurus_source::kRadius,taurus_source::kHeight};
        }
        for(const auto& g:map_.actors.gargoyles)
            if(g.boss.active() && map_.actors.world.visible(g.boss.handle()) && g.controller.hp()>0 && body_count<kMaxActors+1)
                bodies[body_count++]={g.boss.feet(),bell_gargoyle_source::kRadius,bell_gargoyle_source::kHeight};
        for(int b=0;b<map_.actors.boss_count;++b)
            body_count+=sourceBossBodies(map_.actors.bosses[b],player.position(),bodies+body_count,uint32_t(kMaxActors+1-body_count));
        if(map_.actors.hellkite_boss.active() && map_.actors.hellkite_battle.ground() && map_.actors.hellkite_battle.alive() && body_count<kMaxActors+1)
            bodies[body_count++]={map_.actors.hellkite_boss.feet(),hellkite_source::kBodyRadius,hellkite_source::kBodyHeight};
        pi.bodies = bodies;
        pi.body_count = body_count;
        if(cfg.dev_crow_input!=6)since_run_input = pi.run ? 0.0f : since_run_input + frame_state.dt;
        frame_state.simulation_steps = fixed_clock.advance(double(frame_state.frame_ms) / 1000.0);
        if(game_mode && !paused)map_module_.get().beforePlayerSteps(*this,frame_state,float(frame_state.simulation_steps)*FixedStep::kStep);
        uint64_t t_controller = ticks();
        const Vec3 collision_probe = player.position();
        const bool rubble_support = persistent_.progression.flag(11810201) && collision_probe.x >= -11.5f &&
            collision_probe.x <= -7.0f && collision_probe.y >= 200.5f && collision_probe.y <= 206.5f &&
            collision_probe.z >= -19.5f && collision_probe.z <= -15.0f;
        api_collision.setRubbleFootprintSupport(rubble_support);
        legacy_collision.setRubbleFootprintSupport(rubble_support);
        for (int step = 0; step < frame_state.simulation_steps; step++) {
            if(BurgInputTest::worldInteractionFixture(cfg.dev_burg_input)) {
                auto& d=development_;WorldInteractionInput::View v;
                v.feet=player.position();v.hp=player.health();v.grounded=player.grounded();
                v.climbing=player.state()==CharacterState::Climbing;v.acting=player.state()==CharacterState::Acting;
                v.clip=v.climbing?player.climbClipId():player.actionClipId();
                v.shortcut_hint=map_.source_object_hint;v.shortcut_complete=map_.source_object_action.complete();
                if(d.world_ladder<0 && map_.ladders.count()) {
                    float best=1e30f;for(uint32_t i=0;i<map_.ladders.count();++i){const auto& l=map_.ladders.ladder(i);
                        const float dist=length(l.foot-v.feet);if(dist<best){best=dist;d.world_ladder=int(i);}}
                }
                if(d.world_ladder>=0){const auto& l=map_.ladders.ladder(uint32_t(d.world_ladder));v.foot=l.foot;v.top=l.top;v.facing=l.facing;
                    v.ladder_hint=map_.actors.ladder_hint==d.world_ladder;}
                if(d.world_door<0){float best=1e30f;for(uint32_t i=0;i<map_.actors.doors.count();++i){DoorAction a;
                    if(map_.actors.doors.action(int(i),&a)){const float dist=length(a.stand-v.feet);if(dist<best){best=dist;d.world_door=int(i);}}}}
                if(d.world_door>=0){DoorAction a;if(map_.actors.doors.action(d.world_door,&a)){v.stand=a.stand;v.push=a.facing;}
                    v.door_hint=map_.actors.door_hint==d.world_door;v.door_open=map_.actors.doors.state(d.world_door)==DoorState::Open;
                    const auto* o=WorldObjectPolicy::object(world_maps::id(cfg.map),map_.actors.world.name(map_.actors.doors.handle(d.world_door)));
                    const auto* c=o?ChestLifecycle::source(o->map,o->entity):nullptr;
                    if(c){v.entity=c->entity;v.chest_opened=persistent_.progression.flag(c->opened_flag);v.chest_loot_hint=map_.chest_loot_hint==d.world_door;
                        for(const auto& lot:world_source::kChestLotRows)if(lot.lot==c->lot)v.chest_collected=persistent_.progression.flag(lot.flag);}}
                v.key_owned=persistent_.progression.has(kDungeonCellKey);
                v.locked=lock.locked();
                v.talking=map_.firelink_events.talking();
                if(cfg.dev_burg_input>=100 && cfg.dev_burg_input<=106) {
                    v.npc_hostile=persistent_.progression.flag(neutral_source::kHostile);
                    v.npc_dead=persistent_.progression.flag(neutral_source::kDead);
                    for(int n=0;n<map_.actors.actor_count;++n) {
                        const auto& actor=map_.actors.actors[n];if(actor.progression_key!=neutral_source::kEntity)continue;
                        v.npc_present=actor.aliveForGameplay() && map_.actors.world.visible(actor.ch);
                        v.npc_hp=actor.health;v.npc_feet=actorFeet(&map_.actors,n);
                        const auto h=map_.actors.world.animation(actor.ch);const int clip=map_.actors.anim.clip(h);
                        if(clip>=0)v.npc_clip=map_.actors.models[actor.model].data.anims[clip].id;
                    }
                }
                v.key_hint=length(v.feet-map_.starting_treasure_pos)<1.15f && !persistent_.progression.flag(kStartingTreasureFlag);
                const auto before=d.world_input.phase();const auto input=d.world_input.tick(FixedStep::kStep,v,cfg.dev_burg_input);
                const auto forward=forwardFromAngles(follow.orbitYaw(),0);
                pi.move_x=dot(input.direction,cross(forward,Vec3(0,1,0)));pi.move_z=dot(input.direction,forward);
                if(input.ladder){pi.move_x=0;pi.move_z=float(input.ladder);}
                d.world_pending_a|=input.a;d.world_pending_b|=input.b;d.world_exit|=input.exit;++d.world_steps;d.world_log_time+=FixedStep::kStep;
                if(input.heavy)d.world_pending_key=KEY_Y;else if(input.light)d.world_pending_key=KEY_R;else if(input.lock)d.world_pending_key=KEY_DUP;
                d.world_guard=input.guard;
                if(cfg.dev_burg_input>=100 && cfg.dev_burg_input<=106 && (input.heavy || before!=d.world_input.phase() || d.world_log_time>=1))
                    logf("neutral NPC HID view frame=%lu phase=%u HP=%.6f source_NPC_HP=%.6f clip=%lu present=%u hostile=%u dead=%u requestY=%u guard=%u",
                        (unsigned long)frame,d.world_input.phase(),v.hp,v.npc_hp,(unsigned long)v.npc_clip,unsigned(v.npc_present),unsigned(v.npc_hostile),unsigned(v.npc_dead),unsigned(input.heavy),unsigned(input.guard));
                if(((cfg.dev_burg_input>=96 && cfg.dev_burg_input<=98) || cfg.dev_burg_input==107) &&
                   (before!=d.world_input.phase() || input.a || input.exit || d.world_log_time>=1 ||
                    (d.world_input.phase()==3 && d.world_steps%6==0)))
                    logf("world chest view frame=%lu step=%lu entity=%lu anchor=(%.7f %.7f %.7f) facing=(%.7f %.7f) opened=%u collected=%u loot_hint=%u acting=%u grounded=%u direction=(%.7f %.7f) requestA=%u",
                        (unsigned long)frame,(unsigned long)d.world_steps,(unsigned long)v.entity,v.stand.x,v.stand.y,v.stand.z,v.push.x,v.push.z,
                        unsigned(v.chest_opened),unsigned(v.chest_collected),unsigned(v.chest_loot_hint),unsigned(v.acting),unsigned(v.grounded),input.direction.x,input.direction.z,unsigned(input.a));
                if(before!=d.world_input.phase() || d.world_log_time>=1 || input.a || input.exit) {
                    d.world_log_time=0;
                    logf("world fixed frame=%lu step=%lu mode=%d phase=%u->%u t=%.4f feet=(%.7f %.7f %.7f) yaw=%.7f grounded=%u state=%u clip=%lu HP=%.6f SP=%.6f direction=(%.6f %.6f) ladder=%d hint=%u/%u door=%d open=%u key=%u requestA=%u complete=%u failed=%u reason=%s",
                        (unsigned long)frame,(unsigned long)d.world_steps,cfg.dev_burg_input,before,d.world_input.phase(),d.world_input.seconds(),v.feet.x,v.feet.y,v.feet.z,player.yaw(),unsigned(v.grounded),unsigned(player.state()),(unsigned long)v.clip,
                        v.hp,player.stamina(),input.direction.x,input.direction.z,input.ladder,unsigned(v.ladder_hint),unsigned(v.door_hint),d.world_door,unsigned(v.door_open),unsigned(v.key_owned),unsigned(input.a),unsigned(d.world_input.complete()),unsigned(d.world_input.failed()),d.world_input.reason());
                }
            }
            if(BurgInputTest::equipmentFixture(cfg.dev_burg_input)) {
                auto& d=development_;const auto before=d.equipment_input.stage();
                Vec3 bonfire_position{};const uint32_t fire=persistent_.progression.restedBonfire();
                for(const auto& b:world_maps::bonfires)if(b.object==fire)bonfire_position={b.x,b.y,b.z};
                const auto in=d.equipment_input.tick(unsigned(cfg.dev_burg_input),FixedStep::kStep,ui.model(),persistent_.progression,
                    player.health()>0 && player.grounded() && (player.state()==CharacterState::Idle || player.moving()),
                    &map_.bonfire_menu,player.position(),map_.actors.bonfire_hint==int(fire),bonfire_position);
                const auto forward=forwardFromAngles(follow.orbitYaw(),0);
                pi.move_x=dot(in.direction,cross(forward,Vec3(0,1,0)));pi.move_z=dot(in.direction,forward);
                if(in.key)d.equipment_pending=in.key;d.equipment_exit|=in.exit;++d.equipment_steps;
                if(before!=d.equipment_input.stage() || in.key || in.exit)logf("equipment fixed frame=%lu step=%lu mode=%d stage=%u->%u screen=%u popup=%u cursor=%d/%d requested=%lx weapon=%lu shield=%lu weight=%.3f maxload=%.3f roll=%u HP=%.6f/%.6f SP=%.6f maxSP=%.6f defense=%.3f poise=%.3f complete=%u failed=%u reason=%s",
                    (unsigned long)frame,(unsigned long)d.equipment_steps,cfg.dev_burg_input,before,d.equipment_input.stage(),unsigned(ui.model().screen),unsigned(ui.model().popup),ui.model().equip_cursor,ui.model().popup_cursor,(unsigned long)in.key,
                    (unsigned long)persistent_.progression.weapon(),(unsigned long)persistent_.progression.shield(),equippedWeight(persistent_.progression),equippedMaxLoad(persistent_.progression),equippedWeightClass(persistent_.progression),player.health(),player.maxHealth(),player.stamina(),player.maxStamina(),player.combatSettings().source_defense[0],player.combatSettings().poise_max,unsigned(d.equipment_input.complete()),unsigned(d.equipment_input.failed()),d.equipment_input.reason());
            }
            if(BurgInputTest::humanityFixture(cfg.dev_burg_input) && !BurgInputTest::deathHumanityFixture(cfg.dev_burg_input)) {
                const auto& p=persistent_.progression;auto& d=development_;HumanityInput::View v;
                v.menu=map_.bonfire_menu.stage();v.result=map_.bonfire_menu.result();v.selected=ui.model().dialogue.selected_choice;
                if(v.menu==BonfireMenu::Stage::Actions) {   // the choice under the list's cursor
                    BonfireMenu::Entry rows[BonfireMenu::kMaxEntries];
                    const unsigned count=BonfireMenu::entries(p,rows,map_.bonfire_menu.bonfire()),row=map_.bonfire_menu.cursor();
                    v.selected=uint8_t(row<count?rows[row]:BonfireMenu::Entry::Leave);
                }
                v.humanity=p.humanity();v.hard=p.quantity(p.consumable());v.estus=p.quantity(201);v.human=p.human();v.rite=p.flag(bonfire_source::kRiteFlag);
                v.bonfire=map_.bonfire_menu.active()?map_.bonfire_menu.bonfire():p.restedBonfire();v.level=p.bonfireLevel(v.bonfire);
                v.feet=player.position();v.bonfire_hint=map_.actors.bonfire_hint==int(v.bonfire);
                for(const auto& b:world_maps::bonfires)if(b.object==v.bonfire)v.bonfire_position={b.x,b.y,b.z};
                v.alive=player.health()>0;v.grounded=player.grounded();v.acting=player.state()==CharacterState::Acting;
                const unsigned before=d.humanity_input.phase();const auto in=d.humanity_input.tick(unsigned(cfg.dev_burg_input),FixedStep::kStep,v);
                if(in.key)d.humanity_pending=uint8_t(in.key);d.humanity_exit|=in.exit;++d.humanity_steps;d.humanity_log_time+=FixedStep::kStep;
                const Vec3 humanity_forward=forwardFromAngles(follow.orbitYaw(),0);
                pi.move_x=dot(in.direction,cross(humanity_forward,Vec3(0,1,0)));pi.move_z=dot(in.direction,humanity_forward);
                if(before!=d.humanity_input.phase()||d.humanity_log_time>.5f||in.exit) {
                    d.humanity_log_time=0;
                    if(d.humanity_records++<384)logf("humanity fixed frame=%lu step=%lu mode=%d phase=%u->%u menu=%u result=%u selected=%u key=%u souls=%lu Humanity=%lu hard=%lu human=%u rite=%u bonfire=%lu level=%u Estus=%lu/%lu levels=%u/%u/%u/%u checkpoint=%lu map=%lu HP=%.3f SP=%.3f clip=%lu grounded=%u pos=(%.5f %.5f %.5f) complete=%u failed=%u reason=%s",
                        (unsigned long)frame,(unsigned long)d.humanity_steps,cfg.dev_burg_input,before,d.humanity_input.phase(),unsigned(v.menu),unsigned(v.result),unsigned(v.selected),unsigned(in.key),
                        (unsigned long)p.souls(),(unsigned long)v.humanity,(unsigned long)v.hard,unsigned(v.human),unsigned(v.rite),(unsigned long)v.bonfire,unsigned(v.level),
                        (unsigned long)v.estus,(unsigned long)p.estusCapacity(),unsigned(p.bonfireLevel(1811960)),unsigned(p.bonfireLevel(1811961)),unsigned(p.bonfireLevel(1021960)),unsigned(p.bonfireLevel(1011962)),
                        (unsigned long)active_respawn_entity,(unsigned long)p.currentMap(),player.health(),player.stamina(),(unsigned long)player.actionClipId(),unsigned(v.grounded),player.position().x,player.position().y,player.position().z,
                        unsigned(d.humanity_input.complete()),unsigned(d.humanity_input.failed()),d.humanity_input.reason());
                }
            }
            if(BurgInputTest::deathHumanityFixture(cfg.dev_burg_input)) {
                const auto& p=persistent_.progression;auto& d=development_;DeathHumanityInput::View v;
                auto& a=v.world;a.feet=player.position();a.map=p.currentMap();a.checkpoint=active_respawn_entity;a.souls=p.souls();
                a.recovery=p.recovery().position;a.recovery_souls=p.recovery().souls;a.recovery_map=p.recoveryMap();
                a.alive=player.health()>0;a.grounded=player.grounded();a.hp=player.health();
                v.humanity=p.humanity();v.recovery_humanity=p.recovery().humanity;v.human=p.human();v.hard=p.quantity(500);v.recover_ready=recovery_hint;
                const auto before=persistent_.death_humanity_input_.phase();const auto in=persistent_.death_humanity_input_.tick(unsigned(cfg.dev_burg_input),FixedStep::kStep,v);
                if(in.key)d.humanity_pending=uint8_t(in.key);d.humanity_exit|=in.exit;++d.humanity_steps;d.humanity_log_time+=FixedStep::kStep;
                const Vec3 f=forwardFromAngles(follow.orbitYaw(),0);pi.move_x=dot(in.direction,cross(f,Vec3(0,1,0)));pi.move_z=dot(in.direction,f);
                if(before!=persistent_.death_humanity_input_.phase()||d.humanity_log_time>.5f||in.exit){
                    d.humanity_log_time=0;
                    if(d.humanity_records++<512)logf("death input fixed frame=%lu step=%lu mode=%d phase=%u->%u map=%lu checkpoint=%lu souls=%lu Humanity=%lu human=%u hard=%lu recovery=%lu/%lu/%lu position=(%.5f %.5f %.5f) stain=(%.5f %.5f %.5f) HP=%.3f SP=%.3f grounded=%u ready=%u key=%u complete=%u failed=%u reason=%s",
                        (unsigned long)frame,(unsigned long)d.humanity_steps,cfg.dev_burg_input,before,persistent_.death_humanity_input_.phase(),(unsigned long)a.map,(unsigned long)a.checkpoint,(unsigned long)a.souls,(unsigned long)v.humanity,unsigned(v.human),(unsigned long)v.hard,
                        (unsigned long)a.recovery_map,(unsigned long)a.recovery_souls,(unsigned long)v.recovery_humanity,a.feet.x,a.feet.y,a.feet.z,a.recovery.x,a.recovery.y,a.recovery.z,a.hp,player.stamina(),unsigned(a.grounded),unsigned(v.recover_ready),unsigned(in.key),
                        unsigned(persistent_.death_humanity_input_.complete()),unsigned(persistent_.death_humanity_input_.failed()),persistent_.death_humanity_input_.reason());
                }
            }
            using Command=CombatInputBuffer::Command;
            u32 step_down=step==0?frame_state.down&KEY_B:0;
            u32 step_held=frame_state.held&KEY_B;
            u32 step_up=step==0?frame_state.up&KEY_B:0;
            if(TaurusTowerInput::enabled(cfg.dev_burg_input)) {
                const auto& a=map_.actors;TaurusTowerInput::View view;
                auto& v=view.actor;v.player=player.position();v.boss=a.taurus_boss.feet();v.hp=player.health();
                v.boss_hp=a.taurus_controller.hp();v.stamina=player.stamina();v.grounded=player.grounded();v.locked=lock.locked();
                v.climbing=player.state()==CharacterState::Climbing;
                const auto state=a.taurus_controller.state();v.defeated=state==AsylumDemonState::Defeated;
                v.active=state!=AsylumDemonState::Standby && state!=AsylumDemonState::Entrance && a.taurus_boss.active();
                const auto clip=a.taurus_boss.clipState();v.clip=clip.anim_id;v.clip_time=clip.time;
                if(a.original_ai.data()) {
                    a.original_ai.data()->contains(1012743,v.player,view.player_upper);
                    a.original_ai.data()->contains(1012743,v.boss,view.boss_upper);
                    a.original_ai.data()->contains(1012742,v.boss,view.boss_bridge);
                }
                view.boss_grounded=a.taurus_on_ground;view.decisions=a.taurus_ai.decisions();view.lua_error=a.taurus_ai.error()!=nullptr;
                view.player_state=player.state();view.player_action=player.actionClipId();view.fog_prompt=a.taurus_fog_hint;
                view.activated=persistent_.progression.flag(11010005);view.battle_started=persistent_.progression.flag(taurus_source::kBattle);
                const auto before=development_.tower_input.phase();
                if(clip.clip>=0 && a.taurus_boss.data()){
                    const auto& data=*a.taurus_boss.data();const auto& anim=data.anims[clip.clip];
                    const dsf::TaeEvent* events=characterClipEvents(data,uint32_t(clip.clip));
                    for(unsigned k=0;events && k<anim.event_count;++k){const auto& e=events[k];if(e.type!=1)continue;
                        if(v.first_window<0 || e.start<v.first_window)v.first_window=e.start;v.last_window=std::max(v.last_window,e.end);}}
                const bool mobile=view.player_state==CharacterState::Idle || view.player_state==CharacterState::Moving || view.player_state==CharacterState::Running;
                view.items={view.player_state==CharacterState::Acting,mobile || player.canTransition(CharacterController::ActionClip::Item),estus_use.active(),persistent_.progression.quantity(201),frame_state.dt};
                auto input=development_.tower_input.tick(FixedStep::kStep,view,cfg.dev_burg_input!=BurgInputTest::kTowerPursuit,
                    cfg.dev_burg_input==BurgInputTest::kPlungeMissFixture,cfg.dev_burg_input==BurgInputTest::kPlungeVictoryFixture);
                if(development_.tower_input.phase()==TaurusTowerInput::Phase::PlungeCombat){
                    if(input.roll)development_.tower_roll_direction=input.direction;
                    if(!((frame_state.raw_down|frame_state.raw_held|frame_state.raw_up)&KEY_B) &&
                       (input.roll || development_.tower_pending_b || ((frame_state.down|frame_state.held|frame_state.up)&KEY_B)))input.direction=development_.tower_roll_direction;}
                development_.tower_intent=input;development_.tower_pending_item|=input.item;
                development_.tower_pending_a|=input.a;development_.tower_pending_r|=input.attack;
                development_.tower_pending_b|=input.roll;development_.tower_pending_lock|=input.lock;development_.tower_pending_exit|=input.exit;
                const Vec3 forward=forwardFromAngles(follow.orbitYaw(),0);
                pi.move_x=dot(input.direction,cross(forward,Vec3(0,1,0)));pi.move_z=dot(input.direction,forward);
                if(input.ladder){pi.move_x=0;pi.move_z=float(input.ladder);}
                ++development_.tower_step;development_.tower_log_time+=FixedStep::kStep;
                if(before!=development_.tower_input.phase() || development_.tower_log_time>=1 || input.exit) {
                    development_.tower_log_time=0;
                    logf("Taurus tower fixed HID frame=%lu step=%llu index=%d/%d ms=%.6f phase=%u t=%.4f player=(%.7f %.7f %.7f) grounded=%u state=%u HP=%.6f SP=%.6f boss=(%.7f %.7f %.7f) boss_HP=%.6f clip=%lu time=%.6f boss_grounded=%u regions=%u/%u/%u Lua=%lu bytes=%lu direction=(%.6f %.6f) ladder=%d run_request=%u guard_request=%u actual_run=%u actual_guard=%u reason=%s",
                        (unsigned long)frame,(unsigned long long)development_.tower_step,step,frame_state.simulation_steps,frame_state.frame_ms,
                        unsigned(development_.tower_input.phase()),development_.tower_input.seconds(),v.player.x,v.player.y,v.player.z,unsigned(v.grounded),unsigned(player.state()),v.hp,v.stamina,
                        v.boss.x,v.boss.y,v.boss.z,v.boss_hp,(unsigned long)clip.anim_id,clip.time,unsigned(view.boss_grounded),unsigned(view.player_upper),unsigned(view.boss_upper),unsigned(view.boss_bridge),
                        (unsigned long)view.decisions,(unsigned long)a.original_ai.memoryBytes(),input.direction.x,input.direction.z,int(input.ladder),unsigned(input.run),unsigned(input.guard),unsigned(pi.run),unsigned(pi.guard),development_.tower_input.reason());
                    CollisionFilter filter;filter.accept=PlayerCollisionLayers::accept;filter.user=&map_.player_collision_layers;
                    GroundHit ground;CollisionHit hit;NavPoint nav;
                    const bool supported=map_.col_query.groundQuery(v.player,.4f,1,player.settings().radius,filter,&ground);
                    filter.non_walkable_only=true;const float radius=player.settings().radius;
                    const bool wall=length(input.direction)>.001f && map_.col_query.sweepCapsule(v.player+Vec3(0,radius,0),v.player+Vec3(0,player.settings().height-radius,0),radius,input.direction*.12f,filter,&hit);
                    const bool poly=map_.navmesh.nearestPoly(v.player,2,NavFilter(),&nav);
                    logf("Taurus tower player read-only probe frame=%lu step=%llu yaw=%.7f camera_yaw=%.7f support=%u ground_y=%.7f part=%u tri=%lu normal=(%.7f %.7f %.7f) nav=%ld sweep=%u wall_part=%u wall_tri=%lu TOI=%.7f penetration=%.7f wall_normal=(%.7f %.7f %.7f)",
                        (unsigned long)frame,(unsigned long long)development_.tower_step,player.yaw(),follow.orbitYaw(),unsigned(supported),ground.height,ground.surface.part,(unsigned long)ground.surface.triangle,ground.normal.x,ground.normal.y,ground.normal.z,long(poly?nav.poly:-1),unsigned(wall),hit.surface.part,(unsigned long)hit.surface.triangle,hit.fraction,hit.penetration,hit.normal.x,hit.normal.y,hit.normal.z);
                }
            }
            if(BurgInputTest::victory(cfg.dev_burg_input)) {
                const auto& a=map_.actors;TaurusVictoryRun::View view;auto& v=view.actor;
                v.player=player.position();v.boss=a.taurus_boss.feet();v.hp=player.health();
                v.boss_hp=a.taurus_controller.hp();v.stamina=player.stamina();v.grounded=player.grounded();v.locked=lock.locked();
                v.climbing=player.state()==CharacterState::Climbing;
                const auto state=a.taurus_controller.state();v.defeated=state==AsylumDemonState::Defeated;
                v.active=state!=AsylumDemonState::Standby && state!=AsylumDemonState::Entrance && a.taurus_boss.active();
                const auto clip=a.taurus_boss.clipState();v.clip=clip.anim_id;v.clip_time=clip.time;
                if(clip.clip>=0 && a.taurus_boss.data()) {
                    const auto& data=*a.taurus_boss.data();const auto& anim=data.anims[clip.clip];
                    const dsf::TaeEvent* events=characterClipEvents(data,uint32_t(clip.clip));
                    for(unsigned k=0;events && k<anim.event_count;++k) {
                        const auto& e=events[k];if(e.type!=1)continue;
                        if(v.first_window<0 || e.start<v.first_window)v.first_window=e.start;
                        v.last_window=std::max(v.last_window,e.end);
                    }
                }
                view.player_state=player.state();view.player_action=player.actionClipId();
                const bool mobile=view.player_state==CharacterState::Idle || view.player_state==CharacterState::Moving || view.player_state==CharacterState::Running;
                view.items={view.player_state==CharacterState::Acting,mobile || player.canTransition(CharacterController::ActionClip::Item),
                    estus_use.active(),persistent_.progression.quantity(201),frame_state.dt};
                view.decisions=a.taurus_ai.decisions();view.lua_error=a.taurus_ai.error()!=nullptr;
                view.fog_prompt=a.taurus_fog_hint;view.activated=persistent_.progression.flag(11010005);
                view.battle_started=persistent_.progression.flag(taurus_source::kBattle);
                view.recovery_prompt=recovery_hint;
                view.recovery_valid=persistent_.progression.recoveryOnCurrentMap() && persistent_.progression.hasRecovery();
                view.recovery=persistent_.progression.recovery().position;
                const auto before=development_.victory_input.phase();
                const auto waypoint_before=development_.victory_input.entryWaypoint();
                auto input=development_.victory_input.tick(FixedStep::kStep,view);
                if(input.roll)development_.victory_roll_direction=input.direction;
                // A roll is admitted on B release. Keep the requested stick on
                // both queued polls; neutral release correctly means backstep.
                // Physical input still owns its event frame.
                if(!((frame_state.raw_down|frame_state.raw_held|frame_state.raw_up)&KEY_B) &&
                   (input.roll || development_.victory_pending_roll ||
                    ((frame_state.down|frame_state.held|frame_state.up)&KEY_B)))
                    input.direction=development_.victory_roll_direction;
                development_.victory_intent=input;
                development_.victory_pending_a|=input.a;development_.victory_pending_r|=input.attack;
                development_.victory_pending_lock|=input.lock;development_.victory_pending_item|=input.item;
                development_.victory_pending_roll|=input.roll;development_.victory_pending_exit|=input.exit;
                const Vec3 forward=forwardFromAngles(follow.orbitYaw(),0);
                pi.move_x=dot(input.direction,cross(forward,Vec3(0,1,0)));pi.move_z=dot(input.direction,forward);
                ++development_.victory_step;development_.victory_log_time+=FixedStep::kStep;
                if(before!=development_.victory_input.phase() || waypoint_before!=development_.victory_input.entryWaypoint() || development_.victory_log_time>=1 || input.exit) {
                    development_.victory_log_time=0;
                    if(waypoint_before!=development_.victory_input.entryWaypoint())
                        logf("Taurus victory route mode=%d frame=%lu step=%llu waypoint=%u->%u/%u source_action=%lu HP=%.6f SP=%.6f",
                            cfg.dev_burg_input,(unsigned long)frame,(unsigned long long)development_.victory_step,waypoint_before,
                            development_.victory_input.entryWaypoint(),BurgTaurusWorldInput::kCount,(unsigned long)view.player_action,v.hp,v.stamina);
                    logf("Taurus victory fixed HID frame=%lu step=%llu index=%d/%d ms=%.6f phase=%u t=%.4f player=(%.7f %.7f %.7f) grounded=%u state=%u HP=%.6f SP=%.6f boss=(%.7f %.7f %.7f) boss_HP=%.6f clip=%lu time=%.6f Lua=%lu bytes=%lu direction=(%.6f %.6f) R=%u roll=%u item=%u guard_request=%u actual_guard=%u estus=%lu souls=%lu defeat=%u reason=%s",
                        (unsigned long)frame,(unsigned long long)development_.victory_step,step,frame_state.simulation_steps,frame_state.frame_ms,
                        unsigned(development_.victory_input.phase()),development_.victory_input.seconds(),v.player.x,v.player.y,v.player.z,unsigned(v.grounded),unsigned(view.player_state),v.hp,v.stamina,
                        v.boss.x,v.boss.y,v.boss.z,v.boss_hp,(unsigned long)clip.anim_id,clip.time,(unsigned long)view.decisions,(unsigned long)a.original_ai.memoryBytes(),
                        input.direction.x,input.direction.z,unsigned(input.attack),unsigned(input.roll),unsigned(input.item),unsigned(input.guard),unsigned(pi.guard),
                        (unsigned long)view.items.estus,(unsigned long)persistent_.progression.souls(),unsigned(persistent_.progression.flag(taurus_source::kDefeated)),development_.victory_input.reason());
                }
            }
            if(cfg.dev_burg_input==40) {
                const auto& a=map_.actors;
                BurgTaurusWorldInput::View view{player.position(),player.state(),player.actionClipId(),a.taurus_ai.decisions(),
                    player.health()>0,player.grounded(),a.taurus_fog_hint,persistent_.progression.flag(11010005)};
                const auto input=development_.burg_world_input.tick(FixedStep::kStep,view);
                development_.burg_world_direction=input.direction;
                development_.burg_world_pending_a|=input.a;development_.burg_world_pending_exit|=input.exit;
                const Vec3 forward=forwardFromAngles(follow.orbitYaw(),0);
                pi.move_x=dot(input.direction,cross(forward,Vec3(0,1,0)));pi.move_z=dot(input.direction,forward);
                const auto& driver=development_.burg_world_input;
                ++development_.burg_world_step;
                if(driver.waypoint()!=development_.burg_world_last_waypoint || driver.phase()!=development_.burg_world_last_phase || input.exit) {
                    logf("Burg world HID frame=%lu step=%llu index=%d/%d ms=%.3f waypoint=%u/%u phase=%u pos=(%.7f %.7f %.7f) grounded=%u HP=%.4f SP=%.4f A=%u activated=%u boss_decisions=%lu reason=%s",
                        (unsigned long)frame,(unsigned long long)development_.burg_world_step,step,frame_state.simulation_steps,frame_state.frame_ms,
                        driver.waypoint(),BurgTaurusWorldInput::kCount,unsigned(driver.phase()),view.feet.x,view.feet.y,view.feet.z,
                        unsigned(view.grounded),player.health(),player.stamina(),unsigned(input.a),unsigned(view.activated),
                        (unsigned long)view.boss_decisions,driver.reason());
                    development_.burg_world_last_waypoint=driver.waypoint();development_.burg_world_last_phase=driver.phase();
                }
            }
            if(cfg.dev_crow_input==6) {
                CrowReturnInput::View view{player.position(),world_maps::id(cfg.map),player.health()>0,player.grounded(),
                    map_.crow_nest.available(world_maps::place(world_maps::id(cfg.map)),persistent_.progression,player),map_.crow_nest.phase(),player.state()};
                const auto input=persistent_.crow_return_input_.tick(FixedStep::kStep,view,6);
                development_.crow_input=input;
                development_.crow_pending_a|=input.a;development_.crow_pending_exit|=input.exit;
                const bool physical_b=((frame_state.raw_down|frame_state.raw_held|frame_state.raw_up)&KEY_B)!=0;
                const auto edge=development_.crow_jump_tap.tick(input.jump,physical_b);
                const u32 down=edge.down?KEY_B:0,held=edge.held?KEY_B:0,up=edge.up?KEY_B:0;
                // Same tap lifecycle and ordinary B decoder as physical HID.
                // Physical edges were decoded once at the render poll above.
                decodeEvadeInput(down,held,up,FixedStep::kStep);
                step_down|=down;step_held=(frame_state.raw_held&KEY_B)|held;step_up|=up;
                if(pending_jump)combat_input.submit(Command::Jump);
                if(pending_roll)combat_input.submit(Command::Roll);
                pending_jump=pending_roll=false;
                const Vec3 forward=forwardFromAngles(follow.orbitYaw(),0);
                pi.move_x=dot(input.direction,cross(forward,Vec3(0,1,0)));pi.move_z=dot(input.direction,forward);
                pi.run=input.run || (b_tracking && b_held_time>=.20f);
                if(map_.crow_nest.busy() || map_.crow_nest.departureReady() || ui.menuOpen() || ui.dialogueActive()) {
                    pi.move_x=pi.move_z=0;pi.run=false;combat_input.clear();
                }
                since_run_input=pi.run?0:since_run_input+FixedStep::kStep;
            }
            if(BurgInputTest::movesetFixture(cfg.dev_burg_input)){
                PlayerMovesetInput::View view;view.feet=player.position();view.hp=player.health();view.sp=player.stamina();
                view.state=player.state();view.clip=player.actionClipId();view.time=view.state==CharacterState::Acting?player.actionClipTime():0;
                view.hands=persistent_.player_.hands().mode();view.hand_busy=persistent_.player_.hands().running();
                view.grounded=player.grounded();view.locked=lock.locked();view.guard=player.guardUp();view.can_attack=player.canTransition(CharacterController::ActionClip::Attack);
                view.blocked_serial=player.blockedHitSerial();float distance=0;const int target=nearestTarget(&map_.actors,player.position(),&distance);
                if(target>=0){const auto& actor=map_.actors.actors[target];view.target=actorFeet(&map_.actors,target);view.target_hp=actor.health;view.target_alive=actor.aliveForGameplay();
                    const int ai=enemyAiForActor(&map_.actors,target);if(ai>=0){view.target_guard=map_.actors.enemy_ai[ai].guard.active();view.target_guard_hits=map_.actors.enemy_ai[ai].guard.impactSerial();}
                    const auto h=map_.actors.world.animation(actor.ch);const int clip=map_.actors.anim.clip(h);
                    if(clip>=0){const auto& data=map_.actors.models[actor.model].data;view.enemy_clip=data.anims[clip].id;view.enemy_time=map_.actors.anim.time(h);
                        const dsf::TaeEvent* events=characterClipEvents(data,uint32_t(clip));
                        for(unsigned i=0;events && i<data.anims[clip].event_count;++i){const auto& e=events[i];if(e.type==1 && (view.enemy_hit_start<0||e.start<view.enemy_hit_start))view.enemy_hit_start=e.start;}}
                }
                const auto phase=development_.moveset_input.phase();const auto in=development_.moveset_input.tick(cfg.dev_burg_input,FixedStep::kStep,view);
                development_.moveset_intent=in;development_.moveset_pending_r|=in.r;development_.moveset_pending_y|=in.y;development_.moveset_pending_b|=in.roll;
                development_.moveset_pending_lock|=in.lock;development_.moveset_pending_item|=in.item;development_.moveset_exit|=in.exit;
                if(in.chord)development_.moveset_pending_chord=in.chord;
                const Vec3 forward=forwardFromAngles(follow.orbitYaw(),0);
                pi.move_x=dot(in.direction,cross(forward,Vec3(0,1,0)));pi.move_z=dot(in.direction,forward);
                ++development_.moveset_frames;development_.moveset_log_time+=FixedStep::kStep;
                if(phase!=development_.moveset_input.phase() || development_.moveset_log_time>=.25f || in.exit || in.roll){
                    development_.moveset_log_time=0;
                    if(cfg.dev_burg_input==63 && development_.moveset_trace_records<64){
                        CollisionFilter filter;filter.accept=PlayerCollisionLayers::accept;filter.user=&map_.player_collision_layers;
                        CollisionHit ray,sweep;const Vec3 direction=forwardFromAngles(player.yaw(),0);
                        const bool hit=map_.col_query.raycast(view.feet+Vec3(0,1,0),direction,3.5f,filter,&ray);
                        const bool swept=map_.col_query.sweepCapsule(view.feet+Vec3(0,player.settings().radius,0),view.feet+Vec3(0,player.settings().height-player.settings().radius,0),player.settings().radius,direction*3.5f,filter,&sweep);
                        logf("moveset wall diagnostic frame=%lu step=%lu query=read-only-not-response feet=(%.7f %.7f %.7f) yaw=%.7f clip=%lu t=%.6f grounded=%u ray=%u part=%s ray_triangle=%lu distance=%.7f point=(%.7f %.7f %.7f) normal=(%.7f %.7f %.7f) sweep=%u sweep_triangle=%lu fraction=%.9f penetration=%.7f",
                            (unsigned long)frame,(unsigned long)development_.moveset_frames,view.feet.x,view.feet.y,view.feet.z,player.yaw(),(unsigned long)view.clip,view.time,unsigned(view.grounded),unsigned(hit),hit?map_.coll.parts[ray.surface.part].name:"none",(unsigned long)(hit?ray.surface.triangle:0),ray.distance,ray.point.x,ray.point.y,ray.point.z,ray.normal.x,ray.normal.y,ray.normal.z,unsigned(swept),(unsigned long)(swept?sweep.surface.triangle:0),sweep.fraction,sweep.penetration);
                    }
                    if(development_.moveset_trace_records++<512)logf("moveset fixed frame=%lu step=%lu mode=%d phase=%u->%u t=%.6f state=%u clip=%lu action_time=%.6f hand=%u busy=%u grounded=%u iframe=%u HP=%.6f SP=%.6f player=(%.6f %.6f %.6f) yaw=%.6f target=(%.6f %.6f %.6f) target_HP=%.6f enemy_clip=%lu enemy_time=%.6f enemy_guard=%u requests=R%u/Y%u/chord%u/B%u/lock%u/L%u command=%u complete=%u failed=%u reason=%s",
                        (unsigned long)frame,(unsigned long)development_.moveset_frames,cfg.dev_burg_input,phase,development_.moveset_input.phase(),development_.moveset_input.seconds(),
                        unsigned(view.state),(unsigned long)view.clip,view.time,unsigned(view.hands),unsigned(view.hand_busy),unsigned(view.grounded),unsigned(player.invulnerable()),view.hp,view.sp,
                        view.feet.x,view.feet.y,view.feet.z,player.yaw(),view.target.x,view.target.y,view.target.z,view.target_hp,(unsigned long)view.enemy_clip,view.enemy_time,unsigned(view.target_guard),
                        unsigned(in.r),unsigned(in.y),unsigned(in.chord),unsigned(in.roll),unsigned(in.lock),unsigned(in.guard),unsigned(combat_input.command()),
                        unsigned(development_.moveset_input.complete()),unsigned(development_.moveset_input.failed()),development_.moveset_input.reason());
                }
            }
            const float tick_stamina=player.stamina();
            const auto command=combat_input.command();
            const auto hands_before_command=persistent_.player_.hands().mode();
            if(command==Command::Light || command==Command::Heavy || command==Command::Kick || command==Command::JumpAttack ||
               command==Command::LeftLight) {
                const bool left_attack=command==Command::LeftLight;
                if((frame_state.down&KEY_R) && !player.grounded() && step==0 && map_.actors.combat_log && map_.actors.falling_admission_records<32)
                    logf("falling HID R1 frame=%lu fixed_step=%llu state=%u clip=%lu grounded=%u vy=%.7f SP=%.7f down=%lu held=%lu up=%lu",
                        (unsigned long)frame,(unsigned long long)development_.tower_step,unsigned(player.state()),
                        (unsigned long)player.actionClipId(),unsigned(player.grounded()),player.verticalVelocity(),player.stamina(),
                        (unsigned long)frame_state.down,(unsigned long)frame_state.held,(unsigned long)frame_state.up);
                float yaw=player.yaw();
                const Vec3 gap=pi.lock_target-player.position();
                if(pi.lock_on && gap.x*gap.x+gap.z*gap.z>0.01f)yaw=std::atan2(-gap.x,-gap.z);
                else if(pi.move_x*pi.move_x+pi.move_z*pi.move_z>0.0025f) {
                    const Vec3 f=forwardFromAngles(follow.orbitYaw(),0);
                    const Vec3 wish=f*pi.move_z+cross(f,Vec3(0,1,0))*pi.move_x;
                    yaw=std::atan2(-wish.x,-wish.z);
                }
                const bool critical=command==Command::Light && !player.running() &&
                    (startPlayerRiposte(&map_.actors,player,persistent_.progression.weapon(),persistent_.progression.shield(),
                                        persistent_.progression.stats(),map_.col_query,gameplayCollision()) || startPlayerBackstab(&map_.actors,player,persistent_.progression.weapon(),persistent_.progression.shield(),
                                        persistent_.progression.stats(),map_.col_query,gameplayCollision()));
                if(critical || (left_attack ?
                    startPlayerLeftAttack(&map_.actors,&player,persistent_.progression.shield(),persistent_.progression.weapon(),yaw,persistent_.progression.stats()) :
                    startPlayerAttack(&map_.actors,&player,persistent_.progression.weapon(),command==Command::Heavy,yaw,persistent_.progression.shield(),persistent_.progression.stats(),command==Command::Kick?3100u:command==Command::JumpAttack?3600u:0u)))combat_input.clear();
                const char* refused=critical?nullptr:map_.actors.player_admission;
                const bool pack_refusal=weaponPackRefusal(refused);
                // An unsupported left pair is logged once per equip and never retried.
                if(left_attack && refused && !std::strcmp(refused,"left-hand-unsupported"))combat_input.clear();
                const uint32_t attacker=left_attack?persistent_.progression.shield():persistent_.progression.weapon();
                const char* message=pack_refusal?weaponPackRefusalMessage(refused):nullptr;
                if(message && (!weapon_refusal_message || std::strcmp(message,weapon_refusal_message))) {
                    // Once per refusal message: the queued command retries every step until it expires,
                    // and a load that fails out of memory turns "Weapon not ready" into "Not enough memory".
                    logf("player attack refused reason=%s weapon=%lu group=%u",refused,
                         (unsigned long)attacker,unsigned(weaponPackGroup(attacker)));
                    if(ui_ready)ui.postMessage(message,1.5f,true);
                }
                weapon_refusal_message=message;
            } else if(command==Command::WeaponSwitch) {
                if(startPlayerHandSwitch())combat_input.clear();
            } else if(command==Command::Parry) {
                if(startPlayerParry(&map_.actors,player,persistent_.progression.weapon(),persistent_.progression.shield(),persistent_.progression.stats())) {
                    combat_input.clear();weapon_refusal_message=nullptr;
                } else if(weaponPackRefusal(map_.actors.player_admission)) {
                    const char* message=weaponPackRefusalMessage(map_.actors.player_admission);
                    if(!weapon_refusal_message || std::strcmp(message,weapon_refusal_message)) {
                        logf("player parry refused reason=%s item=%lu group=%u",map_.actors.player_admission,
                             (unsigned long)persistent_.progression.shield(),unsigned(weaponPackGroup(persistent_.progression.shield())));
                        if(ui_ready)ui.postMessage(message,1.5f,true);
                    }
                    weapon_refusal_message=message;
                }
            } else if(command==Command::Item && beginConsumable(combat_input.item()))combat_input.clear();
            if(hands_before_command!=persistent_.player_.hands().mode())applyPlayerHandMode();
            const bool neutral=pi.move_x*pi.move_x+pi.move_z*pi.move_z<.0025f;
            const bool source_step=map_.actors.player_model>=0 && !std::strcmp(map_.actors.models[map_.actors.player_model].name,"c0000");
            const bool backstepped=command==Command::Roll && neutral && source_step &&
                startPlayerBackstep(&map_.actors,player,persistent_.progression.weapon(),persistent_.progression.shield(),persistent_.progression.stats());
            if(backstepped)combat_input.clear();
            pi.roll=command==Command::Roll && (!neutral || !source_step);pi.jump=command==Command::Jump;
            pi.attack=combat_input.command()==Command::Light || combat_input.command()==Command::Heavy ||
                      combat_input.command()==Command::LeftLight;
            const auto previous_state=player.state();const float previous_time=player.stateTime();
            const float stamina_before=player.stamina();
            const bool grounded_before=player.grounded();
            const bool estus_before=estus_use.active();
            const Vec3 previous_feet=player.position();
            // Evaluate at the current fixed-step action, including an R1 just
            // admitted above. A render-poll snapshot would keep repulsion for
            // the first multi-step frame and eject a descending player before
            // the original TAE hit window. Static collision remains in move().
            bool falling_body_disabled=false;
            if(player.fallingAction() && map_.actors.player_model>=0){
                const auto& data=playerView(&map_.actors);
                for(uint32_t i=0;i<data.anim_count;++i)if(data.anims[i].id==player.actionClipId()){
                    falling_body_disabled=sourceFallingBodySeparationDisabled(data,player.actionClipId(),
                        player.actionClipTime()*data.anims[i].duration);break;}
            }
            synchronizePlayerPassage();
            pi.body_count=(falling_body_disabled || map_.player_passage.ignoresBodies())?0:body_count;
            if(map_.actors.combat_log && falling_body_disabled!=map_.actors.falling_body_was_disabled)
                logf("falling source50 body separation frame=%lu step=%d disabled=%u clip=%lu t=%.7f bodies=%d world_collision=active hurt_detection=active",
                    (unsigned long)frame,step,unsigned(falling_body_disabled),(unsigned long)player.actionClipId(),player.actionClipTime(),pi.body_count);
            map_.actors.falling_body_was_disabled=falling_body_disabled;
            const uint32_t hands_previous_clip=player.actionClipId();const float hands_previous_time=player.actionClipTime();
            const bool hands_source_cancel=(pi.roll||pi.jump)?player.canTransition(CharacterController::ActionClip::Evade):
                pi.guard?player.canTransition(CharacterController::ActionClip::Guard):
                (pi.move_x*pi.move_x+pi.move_z*pi.move_z>.0025f && player.canTransition(CharacterController::ActionClip::Move));
            const auto old_ladder_clip=player.climbClipId();
            player.update(pi, follow.orbitYaw(), FixedStep::kStep, &playerMotionCollision());
            synchronizePlayerPassage();
            if(BurgInputTest::worldInteractionFixture(cfg.dev_burg_input) && old_ladder_clip!=player.climbClipId())
                logf("ladder motion frame=%lu from=%lu to=%lu sliding=%u feet=(%.7f %.7f %.7f) grounded=%u HP=%.6f",
                    (unsigned long)frame,(unsigned long)old_ladder_clip,(unsigned long)player.climbClipId(),unsigned(player.ladderSliding()),
                    player.position().x,player.position().y,player.position().z,unsigned(player.grounded()),player.health());
            advancePlayerHands(FixedStep::kStep,hands_previous_clip,hands_previous_time,hands_source_cancel);
            if(cfg.dev_burg_input==BurgInputTest::kCriticalFixture) {
                development_.critical_seconds+=FixedStep::kStep;
                if(!persistent_.critical_input_sent && development_.critical_seconds>=.25f) {
                    persistent_.critical_input_sent=true;development_.critical_pending_r=true;
                }
            }
            if(BurgInputTest::combatFixture(cfg.dev_burg_input) && cfg.dev_burg_input!=BurgInputTest::kCriticalFixture) {
                auto& d=development_;d.critical_seconds+=FixedStep::kStep;
                const int mode=cfg.dev_burg_input;
                if((mode==45 || mode==46) && d.critical_phase==0 && !persistent_.critical_input_sent) {
                    float distance=0;const int target=nearestTarget(&map_.actors,player.position(),&distance);
                    if(target>=0 && distance<2) {
                        const auto& actor=map_.actors.actors[target];const auto h=map_.actors.world.animation(actor.ch);
                        const int ai=map_.actors.anim.clip(h);const auto& data=map_.actors.models[actor.model].data;
                        if(ai>=0) {
                            const auto& clip=data.anims[ai];const float now=map_.actors.anim.time(h);
                            const dsf::TaeEvent* events=characterClipEvents(data,uint32_t(ai));
                            for(unsigned k=0;events && k<clip.event_count;++k) {
                                const auto& e=events[k];int32_t flag=-1;
                                if(e.type!=0 || e.param_size<4)continue;std::memcpy(&flag,e.params,4);
                                const float remaining=e.start-now;
                                if(flag==5 && remaining>=0 && remaining<=(mode==45?.12f:.65f)) {
                                    d.critical_pending_parry=true;d.critical_phase=1;persistent_.critical_input_sent=true;
                                    logf("combat fixture request parry mode=%d entity=%ld clip=%lu enemy_time=%.6f remaining=%.6f",mode,
                                        long(actor.progression_key),(unsigned long)clip.id,now,remaining);break;
                                }
                            }
                        }
                    }
                }
                if(mode==45 && d.critical_phase==1 && player.canTransition(CharacterController::ActionClip::Attack)) {
                    for(int k=0;k<map_.actors.actor_count;++k)if(map_.actors.actors[k].parried_clip) {
                        d.critical_pending_r=true;d.critical_phase=2;break;
                    }
                }
                if((mode==48 || mode==49 || mode==50) && !d.critical_lock_sent && d.critical_seconds>=.1f) {
                    d.critical_lock_sent=true;d.critical_pending_lock=true;
                }
                if((mode==47 || mode==48 || mode==50) && d.critical_phase==0 && d.critical_seconds>=.3f && !persistent_.critical_input_sent) {
                    float distance=0;const int target=nearestTarget(&map_.actors,player.position(),&distance);
                    bool evade=target<0 || distance>4;
                    if(target>=0 && distance<=4) {
                        const auto& actor=map_.actors.actors[target];const auto h=map_.actors.world.animation(actor.ch);
                        const int ai=map_.actors.anim.clip(h);const auto& data=map_.actors.models[actor.model].data;
                        if(ai>=0) {
                            const auto& clip=data.anims[ai];const float now=map_.actors.anim.time(h);
                            const dsf::TaeEvent* events=characterClipEvents(data,uint32_t(ai));
                            for(unsigned k=0;events && k<clip.event_count;++k) {
                                const auto& e=events[k];
                                if(e.type==1 && e.start-now>=0 && e.start-now<=.08f)evade=true;
                            }
                        }
                    }
                    if(evade) {
                        d.critical_pending_b=true;d.critical_phase=1;persistent_.critical_input_sent=true;
                        if(mode==48)d.critical_direction=forwardFromAngles(player.yaw(),0);
                    }
                }
                // Releasing the stick after roll admission preserves the source
                // roll clock through its recovery. Keeping it held would take
                // the movement cancel at the same boundary as the RH gate.
                if(mode==48 && d.critical_phase==1 && player.state()==CharacterState::Rolling)d.critical_direction={};
                if((mode==47 || mode==48 || mode==50) && d.critical_phase==1 && player.canTransition(CharacterController::ActionClip::Attack)) {
                    bool step=false;for(uint32_t id:context_source::kBacksteps)step|=player.actionClipId()==id;
                    if(((mode==47 || mode==50) && step) || (mode==48 && player.state()==CharacterState::Rolling)) {
                        d.critical_pending_r=true;d.critical_phase=2;d.critical_direction={};
                    }
                }
                if(mode==49 && !persistent_.critical_input_sent && d.critical_seconds>=.3f) {
                    d.critical_run=true;d.critical_direction=forwardFromAngles(player.yaw(),0);
                    float distance=0;nearestTarget(&map_.actors,player.position(),&distance);
                    if(player.running() && distance<=2.4f) {
                        d.critical_pending_r=true;d.critical_run=false;d.critical_direction={};persistent_.critical_input_sent=true;
                    }
                }
            }
            if(cfg.dev_crow_input==6) {
                auto& trace=development_.crow_steps[development_.crow_step_count++];
                trace.id=development_.crow_step_id++;trace.frame=frame;
                trace.index=step;trace.count=frame_state.simulation_steps;trace.frame_ms=frame_state.frame_ms;
                const auto& world=persistent_.crow_return_input_.world();
                trace.waypoint=world.waypoint();trace.phase=unsigned(world.phase());trace.phase_seconds=world.phaseSeconds();
                trace.down=step_down;trace.held=step_held;trace.up=step_up;
                trace.before=previous_feet;trace.after=player.position();trace.velocity=(trace.after-trace.before)*(1.f/FixedStep::kStep);
                trace.movement={pi.move_x,0,pi.move_z};trace.requested_run=development_.crow_input.run;trace.run=pi.run;trace.jump=pi.jump;
                trace.sp_before=stamina_before;trace.sp_after=player.stamina();
                trace.state_before=previous_state;trace.state_after=player.state();
                trace.grounded_before=grounded_before;trace.grounded_after=player.grounded();
                trace.admitted=pi.jump && previous_state!=CharacterState::Jumping && player.state()==CharacterState::Jumping;
                if(trace.down || trace.up || persistent_.crow_return_input_.failed())
                    logf("crow fixed HID frame=%lu step=%llu index=%d/%d ms=%.3f waypoint=%lu phase=%lu time=%.5f grounded=%u/%u B=%lx/%lx/%lx run=%u jump=%u admitted=%u SP=%.2f/%.2f pos=(%.5f %.5f %.5f) velocity=(%.4f %.4f %.4f) move=(%.4f %.4f)",
                        (unsigned long)frame,(unsigned long long)trace.id,step,frame_state.simulation_steps,frame_state.frame_ms,
                        (unsigned long)trace.waypoint,(unsigned long)trace.phase,trace.phase_seconds,unsigned(trace.grounded_before),unsigned(trace.grounded_after),
                        (unsigned long)trace.down,(unsigned long)trace.held,(unsigned long)trace.up,unsigned(trace.run),unsigned(trace.jump),unsigned(trace.admitted),
                        trace.sp_before,trace.sp_after,trace.after.x,trace.after.y,trace.after.z,trace.velocity.x,trace.velocity.y,trace.velocity.z,pi.move_x,pi.move_z);
            }
            if(player.health()>0 && map_.fall_triggers.triangleCount()) {
                const auto hit=map_.fall_triggers.crossing(previous_feet,player.position());
                if(hit.part>=0 && player.kill()) {
                    combat_input.clear();
                    logf("source lethal surface: map=%s part=%s hit_filter=%u from=(%.3f %.3f %.3f) to=(%.3f %.3f %.3f)",
                         cfg.map,map_.coll.parts[hit.part].name,unsigned(hit.filter),previous_feet.x,previous_feet.y,
                         previous_feet.z,player.position().x,player.position().y,player.position().z);
                }
            }
            // Port safety net, not a source rule: a geometry hole must not leave the player falling (or
            // hanging unsupported) forever. A fall 10 m past the source lethal height with no floor under it, or 8 s
            // without support, kills through the ordinary death path. Over a floor the landing decides: 110 m down
            // into the Abyss a script saves who wears ring 138.
            if(player.health()>0) {
                constexpr float kSafetyDepth=fall_source::kLethalHeight+10.f,kSafetySeconds=8.f,kSafetyFloor=200.f;
                const bool supported=player.grounded() || player.state()==CharacterState::Climbing ||
                    map_.player_passage.active() || map_.crow_transfer.active();
                airborne_seconds_=supported?0.f:airborne_seconds_+FixedStep::kStep;
                const float depth=player.fallDepth();
                SurfaceHit floor;
                const bool bottomless=depth>=kSafetyDepth && (player.throughMap() ||
                    !gameplayCollision().ground(player.position()+Vec3(0,.5f,0),kSafetyFloor,&floor));
                if((bottomless || airborne_seconds_>=kSafetySeconds) && player.kill()) {
                    combat_input.clear();
                    logf("fall safety net: depth=%.3f airborne=%.3f feet=(%.3f %.3f %.3f) map=%s frame=%lu",depth,airborne_seconds_,
                         player.position().x,player.position().y,player.position().z,cfg.map,(unsigned long)frame);
                    airborne_seconds_=0;
                }
            } else airborne_seconds_=0;
            const float landed_height=player.takeLandedHeight();
            if(landed_height>=fall_source::kSafeHeight && player.health()>0) {
                // Fall Control: native 0x2DD9B0 takes the weight's factor away, so that a fall below the lethal height is
                // free. That the player's own damage goes through it is a HYPOTHESIS (0x2DD8A0 does not ask).
                const bool feather=persistent_.player_.effects().has(effect_source::kStateFeather) && landed_height<fall_source::kLethalHeight;
                const float weight=equippedWeight(persistent_.progression),before=player.health();
                const bool protected_action=player.invulnerable(); // native TAE8 also suppresses fall loss
                const unsigned source_maximum=equippedSourceMaxHealth(persistent_.progression);
                const unsigned loss=protected_action || feather?0:sourceFallHpLoss(landed_height,weight,source_maximum);
                // Native rate1 removes the entire integer source HP maximum.
                // Runtime maxima can retain fractional ring HP; do not leave
                // that conversion remainder alive after a source lethal fall.
                if(loss && landed_height>=fall_source::kLethalHeight)player.kill();
                else if(loss)player.drainHealth(float(loss)*kNpcPhysicalScale);
                logf("source fall landing height=%.9f weight=%.9f source_max_HP=%u loss=%u TAE8=%u HP=%.9f/%.9f frame=%lu",
                    landed_height,weight,source_maximum,loss,unsigned(protected_action),before,player.health(),(unsigned long)frame);
            }
            landPlayer(landed_height);
            if((pi.roll && player.state()==CharacterState::Rolling &&
                (previous_state!=CharacterState::Rolling || player.stateTime()<previous_time)) ||
               (pi.jump && ((player.state()==CharacterState::Jumping && previous_state!=CharacterState::Jumping) ||
                            (player.leaping() && player.stateTime()<=FixedStep::kStep)))) {
                combat_input.clear();
                if(map_.actors.combat_log)logf("combat action=%s clip=%lu stamina_spent=%.2f remaining=%.2f iframes=%u",
                    pi.roll?"roll":"jump",(unsigned long)player.evadeClipId(),stamina_before-player.stamina(),
                    player.stamina(),unsigned(player.invulnerable()));
            }
            combat_input.advance(FixedStep::kStep,keepsPress(player,combat_input.command()));
            if(persistent_.player_.effects().synchronizeCoating(persistent_.progression.weapon(),persistent_.progression.activeHand(false)))
                logf("weapon coating cleared by identity synchronization frame=%lu",(unsigned long)frame);
            if(persistent_.player_.effects().synchronizeWard(persistent_.progression.shield()))
                logf("magic shield ends: the left hand holds something else frame=%lu",(unsigned long)frame);
            if(persistent_.player_.effects().disguised()) {
                const auto& view=playerView(&map_.actors);const uint32_t clip=player_animation.request().id;
                if((player.guardUp() || player.health()<=0 || !holdsDisguise(view,animationIndex(view,clip))) &&
                   persistent_.player_.effects().endDisguise())
                    logf("player disguise ends clip=%lu guard=%u frame=%lu",(unsigned long)clip,unsigned(player.guardUp()),(unsigned long)frame);
            }
            if(player.health()>0) {
                auto& effects=persistent_.player_.effects();
                const int floor=playerFloor();
                effects.stand(floor<0?nullptr:ailment_source::floor(unsigned(floor)));
                if(map_.floor_burns)burnOnFloor(floor,FixedStep::kStep);
                if(effects.movement()!=player_movement_)bindPlayerLocomotion();
                const auto step=effects.advance(FixedStep::kStep);
                if(step.floor_effect) {
                    const auto* e=ailment_source::effect(step.floor_effect);
                    const auto status=effects.contact(e,true,1,0);
                    if(status!=PlayerEffects::Contact::Rejected)persistent_.progression.markPlayerStateChanged();
                    if(status==PlayerEffects::Contact::Activated)logf("status from the floor kind=%u effect=%lu HP=%.9f frame=%lu",
                        unsigned(e->kind),(unsigned long)e->id,player.health(),(unsigned long)frame);
                }
                if(step.source_hp_loss || step.loss_rate>0) {
                    const float before=player.health();
                    player.drainHealth(float(step.source_hp_loss)*kNpcPhysicalScale+player.maxHealth()*step.loss_rate*.01f);
                    logf("status tick source_HP=%d rate=%.1f HP=%.9f/%.9f frame=%lu",
                        step.source_hp_loss,step.loss_rate,before,player.health(),(unsigned long)frame);
                }
                if(step.expired) {
                    persistent_.progression.markPlayerStateChanged();
                    logf("status expired kinds=%u HP=%.9f frame=%lu",unsigned(step.expired),player.health(),(unsigned long)frame);
                }
                if(step.source_hp || step.hp_rate!=0) {
                    // The timed effect of a good or a spell: + heals, - takes (SpEffectParam.changeHpPoint/Rate).
                    const float change=float(step.source_hp)*kNpcPhysicalScale+player.maxHealth()*step.hp_rate*.01f;
                    if(change>0)player.heal(change);else player.drainHealth(-change);
                }
                if(step.light_expired)logf("player light expired frame=%lu",(unsigned long)frame);
                if(step.buff_expired)logf("player effect expired HP=%.9f frame=%lu",player.health(),(unsigned long)frame);
                if(step.ward_expired)logf("magic shield expired frame=%lu",(unsigned long)frame);
                if(step.coating_expired)logf("weapon coating expired frame=%lu",(unsigned long)frame);
            }
            if(persistent_.player_.effects().buffSerial()!=player_buff_serial_)applyPlayerBuffSettings();
            synchronizePlayerPassage(); // periodic HP loss may interrupt an invulnerable action
            advanceEnemyAilments(&map_.actors,persistent_.progression,gameplayCollision(),FixedStep::kStep);
            advanceRevivals(&map_.actors,persistent_.progression,gameplayCollision(),FixedStep::kStep);
            advanceEnemyFalls(&map_.actors,persistent_.progression,gameplayCollision(),map_.col_query,map_.fall_triggers,FixedStep::kStep);
            effect_item_use.update(FixedStep::kStep,player);
            const auto effect_commit=effect_item_use.takeCommit();
            if(effect_commit.goods==homeward_source::kGoods || effect_commit.goods==darksign_source::kGoods) {
                if(commitHomeward(effect_commit.target,effect_commit.goods))return true;
                logf("Homeward commit rejected: count unchanged; no transfer");
                if(ui_ready)ui.postMessage("Cannot return now",2.0f,true);
            } else if(guide_items::guide(effect_commit.goods)) {
                useGuideItem(effect_commit.goods);
            } else if(effect_commit.goods) {
                const uint32_t effect_goods=effect_commit.goods,effect_target=effect_commit.target;
                const uint32_t before=persistent_.progression.quantity(effect_goods);
                const auto status=persistent_.player_.effects().ailment(ailment_source::kPoison);
                const bool resin=coating_source::resin(effect_goods)!=nullptr;
                const bool powder=effect_goods==durability::kPowder;
                const bool consumed=powder?persistent_.progression.weapon()==effect_target && persistent_.progression.consume(effect_goods):resin?
                    consumeWeaponResin(persistent_.progression,persistent_.player_.effects(),effect_goods,effect_target,effect_commit.target_slot):
                    effect_source::goods(effect_goods)?
                    consumeEffectGoods(persistent_.progression,persistent_.player_.effects(),player,effect_goods):
                    consumePurpleMoss(persistent_.progression,persistent_.player_.effects(),effect_goods);
                if(powder && consumed) {
                    persistent_.progression.changeEquipmentWear(durability::kPowderChange,true);
                    refreshPlayerStats();
                }
                logf("effect item TAE65 goods=%lu target=%lu consumed=%u count=%lu/%lu poison=%lu/%lu tolerance=%u/%u HP=%.9f frame=%lu",
                    (unsigned long)effect_goods,(unsigned long)effect_target,unsigned(consumed),(unsigned long)before,
                    (unsigned long)persistent_.progression.quantity(effect_goods),(unsigned long)status.effect,
                    (unsigned long)persistent_.player_.effects().ailment(ailment_source::kPoison).effect,unsigned(status.tolerance),
                    unsigned(persistent_.player_.effects().ailment(ailment_source::kPoison).tolerance),player.health(),(unsigned long)frame);
                if(resin)logf("weapon coating commit goods=%lu target=%lu slot=%u accepted=%u count=%lu/%lu remaining=%.9f frame=%lu",
                    (unsigned long)effect_goods,(unsigned long)effect_target,unsigned(effect_commit.target_slot),unsigned(consumed),
                    (unsigned long)before,(unsigned long)persistent_.progression.quantity(effect_goods),
                    persistent_.player_.effects().coating().remaining,(unsigned long)frame);
                if(consumed && ui_ready)ui.postItemMessage(ds::ui::goods(effect_goods)," used");
            }
            bow_use.update(FixedStep::kStep,(frame_state.held&KEY_R)!=0,player,persistent_.progression);
            const float healed = estus_use.update(FixedStep::kStep, player, persistent_.progression);
            if (healed > 0) {
                logf("Estus TAE65: healed=%.1f hp=%.1f charges=%lu", healed, player.health(),
                     (unsigned long)persistent_.progression.quantity(201));
                if (ui_ready) ui.postMessage("Estus Flask used", 1.5f);
            }
            if(map_.actors.combat_log && estus_before && !estus_use.active())
                logf("combat Estus end outcome=%s state=%u clip=%lu hp=%.1f charges=%lu",
                     estus_use.outcome()==EstusUse::End::Completed?"completed":"interrupted",unsigned(player.state()),
                     (unsigned long)player.actionClipId(),player.health(),(unsigned long)persistent_.progression.quantity(201));
            bomb_use.update(FixedStep::kStep,player);
            spell_use.update(FixedStep::kStep,player,(frame_state.held&(spell_use.hand()?KEY_R:KEY_L))!=0);
            if(spell_return_>0 && (spell_return_-=FixedStep::kStep)<=0) {
                spell_return_=0;
                const uint32_t miracle=persistent_.progression.selectedSpell();
                if(player.health()>0 && commitHomeward(homewardDestination(persistent_.progression),miracle))return true;
                logf("Homeward miracle %lu rejected: use retained; no transfer",(unsigned long)miracle);
            }
            const auto used=soul_item_use.updateItem(FixedStep::kStep,player,persistent_.progression);
            if (used.consumed) {
                if(used.souls)
                    logf("soul item TAE65: goods=%lu gained=%lu total=%lu remaining=%lu",
                         (unsigned long)used.goods,(unsigned long)used.souls,
                         (unsigned long)persistent_.progression.souls(),(unsigned long)persistent_.progression.quantity(used.goods));
                logf("resource item TAE65: goods=%lu souls_added=%lu souls=%lu humanity_added=%lu humanity=%lu healed=%.1f hp=%.1f remaining=%lu",
                     (unsigned long)used.goods,(unsigned long)used.souls,(unsigned long)persistent_.progression.souls(),
                     (unsigned long)used.humanity,(unsigned long)persistent_.progression.humanity(),used.healed,player.health(),
                     (unsigned long)persistent_.progression.quantity(used.goods));
                if (ui_ready) ui.postItemMessage(ds::ui::goods(used.goods)," used");
            }
            {
                updateListedItem(FixedStep::kStep);
                bool powder=asked_goods_==durability::kPowder,stone=asked_goods_==guide_items::kPrismStone,lens=asked_goods_==guide_items::kBinoculars;
                for(unsigned q=0;q<ProgressionState::kQuickSlots;++q) {
                    const uint32_t slotted=persistent_.progression.quickItem(q);
                    powder|=slotted==durability::kPowder;stone|=slotted==guide_items::kPrismStone;lens|=slotted==guide_items::kBinoculars;
                }
                requestPlayerSparePack(&map_.actors,powder || map_.bonfire_menu.wantsWarpClip(),stone,lens || looking_);
            }
            CharacterController::ActionClip leave;
            if(map_.bonfire_menu.stage()==BonfireMenu::Stage::PlaceConfirm && map_.actors.player_model>=0 &&
               actionClip(playerView(&map_.actors),warp_source::kClip,&leave))map_.bonfire_menu.configureWarp(leave);
            const uint32_t before_menu=persistent_.progression.revision();
            const bool menu_changed=map_.bonfire_menu.update(FixedStep::kStep,player,persistent_.progression);
            if(persistent_.progression.revision()!=before_menu)saveProgression(false); // a place the player can warp to
            if(const uint32_t to=map_.bonfire_menu.takeWarp();to && !commitWarp(to))map_.bonfire_menu.interrupt(player);
            if(menu_changed) {
                if(ui_ready)showBonfireMenu(ui,map_.bonfire_menu,persistent_.progression);
                logf("bonfire ritual stage=%u result=%u human=%u humanity=%lu clip=%lu",
                     unsigned(map_.bonfire_menu.stage()),unsigned(map_.bonfire_menu.result()),unsigned(persistent_.progression.human()),
                     (unsigned long)persistent_.progression.humanity(),(unsigned long)player.actionClipId());
            }
            if(!player.grounded())bindFallClips();
            player_animation.update(player, FixedStep::kStep);
            if(cfg.dev_crow_input==6)persistent_.crow_return_input_.simulated(FixedStep::kStep);
            if(map_.actors.combat_log) {
                const float change=player.stamina()-tick_stamina;
                combat_stamina_spent+=std::fmax(0.0f,-change);
                combat_stamina_regenerated+=std::fmax(0.0f,change);
                if(combat_stamina_spent>=5 || combat_stamina_regenerated>=5) {
                    logf("combat stamina spent=%.2f regenerated=%.2f remaining=%.2f state=%u",
                         combat_stamina_spent,combat_stamina_regenerated,player.stamina(),unsigned(player.state()));
                    combat_stamina_spent=combat_stamina_regenerated=0;
                }
            }
        }
        if(development_.burg_world_trace && (cfg.dev_burg_input==BurgInputTest::kWorldToTaurus || BurgInputTest::worldVictory(cfg.dev_burg_input))) {
            const Vec3 feet=player.position();
            if(feet.x>49 && feet.x<66 && feet.y>0.2f && feet.y<18.3f && feet.z>110 && feet.z<125) {
                const bool victory=BurgInputTest::worldVictory(cfg.dev_burg_input);
                BurgWorldTrace::Sample t;t.frame=frame;t.step=victory?development_.victory_step:development_.burg_world_step;t.steps=frame_state.simulation_steps;
                t.ms=frame_state.frame_ms;t.before=collision_probe;t.after=feet;t.direction=victory?development_.victory_intent.direction:development_.burg_world_direction;
                t.yaw=follow.orbitYaw();t.hp=player.health();t.sp=player.stamina();t.grounded=player.grounded();
                t.waypoint=victory?development_.victory_input.entryWaypoint():development_.burg_world_input.waypoint();t.down=frame_state.down;t.held=frame_state.held;t.up=frame_state.up;
                CollisionFilter filter;filter.accept=PlayerCollisionLayers::accept;filter.user=&map_.player_collision_layers;
                GroundHit ground;t.ground_hit=map_.col_query.groundQuery(feet,.4f,1,player.settings().radius,filter,&ground);
                if(t.ground_hit){t.ground=ground.surface;t.ground_y=ground.height;}
                CollisionHit hit;filter.non_walkable_only=true;const float radius=player.settings().radius;
                t.sweep_hit=length(t.direction)>.001f && map_.col_query.sweepCapsule(feet+Vec3(0,radius,0),feet+Vec3(0,player.settings().height-radius,0),radius,t.direction*.12f,filter,&hit);
                if(t.sweep_hit){t.sweep=hit.surface;t.normal=hit.normal;t.penetrating=hit.start_penetrating;}
                NavPoint nav;if(map_.navmesh.nearestPoly(feet,2,NavFilter(),&nav))t.nav=nav.poly;
                development_.burg_world_trace->add(t);
            }
        }
        if (!map_.starting_treasure_floor_corrected && map_.treasure_near_start_floor && frame_state.simulation_steps > 0 &&
            player.grounded()) {
            const float dx = player.position().x - player_start.x;
            const float dz = player.position().z - player_start.z;
            const float correction = player.position().y - player_start.y;
            if (dx * dx + dz * dz <= 0.25f * 0.25f && std::isfinite(correction) && std::fabs(correction) <= 2.5f) {
                map_.starting_treasure_pos.y += correction;
                map_.starting_treasure_floor_corrected = true;
                logf("starting treasure 1811600 interaction height follows settled grounded spawn correction %.2f m "
                     "(MSB Y %.2f)", correction, map_.starting_treasure_pos.y - correction);
            }
        }
        if(cfg.dev_crow_input==6 && (((frame_state.down|frame_state.up)&KEY_B) ||
                                   development_.crow_requested_run!=development_.crow_input.run)) {
            logf("crow B lifecycle frame=%lu physical=%lx/%lx/%lx merged=%lx/%lx/%lx tracking=%u jump_press=%u hold=%.4f requested_run=%u effective_run=%u actual_state=%u steps=%d stamina=%.3f rejected=%lu",
                (unsigned long)frame,(unsigned long)frame_state.raw_down,(unsigned long)frame_state.raw_held,
                (unsigned long)frame_state.raw_up,(unsigned long)frame_state.down,(unsigned long)frame_state.held,
                (unsigned long)frame_state.up,unsigned(b_tracking),unsigned(b_jump_press),b_held_time,
                unsigned(development_.crow_input.run),unsigned(pi.run),unsigned(player.state()),frame_state.simulation_steps,
                player.stamina(),(unsigned long)development_.crow_jump_tap.rejected());
        }
        development_.crow_requested_run=development_.crow_input.run;
        frame_state.controller_ms = msSince(t_controller);
        if (player.grounded() && player.health() > 0 && player.state() != CharacterState::Climbing && !map_.player_passage.active()) {
            SurfaceHit support;
            if (gameplayCollision().ground(player.position() + Vec3(0,0.15f,0), 0.5f, &support) && support.normal.y >= 0.65f)
                last_safe_soul_position = support.point;
        }
        // Horizontal input selects a target while locked; it must not also orbit
        // away from the target selected above. Free camera and precision aim retain their axes.
        OrbitInput orbit;
        orbit.turn = (frame_state.held & KEY_DLEFT ? 1.0f : 0.0f) - (frame_state.held & KEY_DRIGHT ? 1.0f : 0.0f);
        // System > Camera speed scales the right stick's orbit rate (D-pad turning is unchanged).
        const float camera_speed=ds::ui::cameraSpeedScale(ds::ui::cameraSpeedStep(cfg.camera_sensitivity));
        const ds::app::Stick camera_orbit{frame_state.camera_stick.x*camera_speed,frame_state.camera_stick.y*camera_speed};
        const auto axes=ds::app::orbitAxes(camera_orbit,orbit.turn,bow_aim.active());
        orbit.turn=lock.locked()?0.0f:axes.x;orbit.look=axes.y;
        if(tour_.active())orbit.turn=tour_.turn(follow.settings().manual_turn_rate);
        const CharacterState ps = player.state();
        CameraSubject subject;
        subject.feet = player.position();
        subject.yaw = player.yaw();
        subject.moving = ps == CharacterState::Moving || ps == CharacterState::Running || ps == CharacterState::Climbing;
        subject.hold = ps == CharacterState::Rolling || ps == CharacterState::Acting || ps == CharacterState::Jumping ||
                       ps == CharacterState::Staggered || ps == CharacterState::Dead;
        if (lock.locked()) follow.setLockTarget(lock.targetPoint());
        uint64_t t_camera = ticks();
        follow.update(subject, orbit, frame_state.dt, &cameraCollision());
        traceCamera();
        frame_state.camera_ms = msSince(t_camera) + frame_state.lock_ms;
    } else if (!game_mode && !diagnostic_mode) {
        cam.update(frame_state.in, frame_state.dt, &map_.world);
    }
    return true;
}
}
