#include "bonfire_ui.h"
#include "game_runtime.h"
#include "lot_award.h"
#include "gameplay/progression/optional_encounters.h"
#include "gameplay/progression/world_object_policy.h"
#include "gameplay/progression/neutral_npc_state.h"
#include "gameplay/progression/chest_loot_interaction.h"
#include "gameplay/progression/solaire_loot_source.h"
#include "gameplay/boss/taurus_passage_source.h"
#include "gameplay/boss/bell_gargoyle_fog_source.h"
namespace ds::runtime {
using namespace ds::app;
bool GameRuntime::nearBonfire(uint32_t entity) const {
    if(world_maps::is(cfg.map,world_maps::Asylum))return nearAsylumBonfire(entity,player.position());
    for(const auto& b:world_maps::bonfires)if(b.object==entity && b.map==world_maps::place(world_maps::id(cfg.map))) {
        const Vec3 delta=player.position()-Vec3(b.x,b.y,b.z);
        return delta.x*delta.x+delta.z*delta.z<=2.25f && std::fabs(delta.y)<=1.75f;
    }
    return false;
}
void GameRuntime::updateChestEvent(float dt) {
    auto& e=map_.chest_event;
    if(!e.active())return;
    const auto source=*e.binding();const int door=e.door();
    const auto h=map_.actors.doors.handle(door);
    const auto* o=WorldObjectPolicy::object(world_maps::id(cfg.map),map_.actors.world.name(h));
    const bool valid=map_.actors.world.valid(h) && o && o->entity==source.entity && o->map==source.map;
    const auto result=e.tick(dt,valid,persistent_.progression);
    if(result==ChestLifecycle::Tick::None)return;
    logf("chest event map=%lu entity=%lu flag=%lu treasure_enabled=%u lot=%lu collision_part=%d collision_enabled=%u",
         (unsigned long)source.map,(unsigned long)source.entity,(unsigned long)source.opened_flag,
         unsigned(result==ChestLifecycle::Tick::Enabled),(unsigned long)source.lot,
         map_.actors.doors.collisionPart(door),unsigned(map_.actors.doors.collisionPart(door)>=0 &&
         map_.world.partEnabled(uint32_t(map_.actors.doors.collisionPart(door)))));
    if(result==ChestLifecycle::Tick::Failed && valid) {
        map_.actors.doors.close(door);
        player.cancelAction(o->player_clip);
    }
    if(result==ChestLifecycle::Tick::Enabled)saveProgression(false);
}
void GameRuntime::updateSourceObjectAction(float dt) {
    if(!world_maps::is(cfg.map,world_maps::Burg) || !map_.source_object_action.active())return;
    auto& a=map_.actors;const auto h=a.source_shortcut_ladder;const auto ah=a.world.animation(h);
    const auto before=map_.source_object_action.phase();const auto& source=world_source::kBurgShortcut;
    const bool playing=before!=WorldObjectAction::Phase::Playing ||
        ((a.anim.state(ah)==AnimState::Playing || a.anim.state(ah)==AnimState::Finished) &&
         a.anim.clip(ah)==a.anim.findClip(a.anim.modelOf(ah),source.object_clip));
    if(map_.source_object_action.tick(dt,source.delay,a.world.valid(h)&&a.anim.valid(ah)&&playing,a.anim.finished(ah))) {
        const int clip=a.anim.findClip(a.anim.modelOf(ah),source.object_clip);AnimPlayParams p;p.loop=AnimLoop::Once;
        if(clip<0 || !a.anim.play(ah,clip,p))map_.source_object_action.fail();
        logf("world object event=%lu entity=%lu object_clip=%lu start=%u phase=%u",(unsigned long)source.event,(unsigned long)source.entity,
            (unsigned long)source.object_clip,unsigned(map_.source_object_action.phase()==WorldObjectAction::Phase::Playing),unsigned(map_.source_object_action.phase()));
    }
    if(before!=map_.source_object_action.phase())logf("world object lifecycle event=%lu phase=%u->%u time=%.6f actual_finished=%u ladder_registered=%u",
        (unsigned long)source.event,unsigned(before),unsigned(map_.source_object_action.phase()),a.anim.time(ah),unsigned(a.anim.finished(ah)),unsigned(map_.source_object_action.complete()));
}
void GameRuntime::updateLockAndInteractions(Frame& frame_state) {
    // D-Pad up: lock on (the best target in view) or release; with no target the camera turns
    // behind the character. Candidates are gathered and ray-tested only on the press.
    const uint64_t t_lock = ticks();
    const bool had_lock=lock.locked();
    const bool lock_controls=!paused && !ui.menuOpen() && !ui.dialogueActive() && player.health()>0 &&
        !opening_handoff && !map_.crow_nest.busy() && !map_.crow_nest.departureReady() &&
        (!map_.cameras.active() || map_.cameras.active()==map_.bow_camera) &&
        !bow_aim.active() && !(heldBow(persistent_.progression.weapon()) && (frame_state.held&KEY_L));
    if ((frame_state.down & KEY_DUP) && lock_controls) {
        if (lock.locked()) {
            releaseLock(LockLoss::Manual);
        } else {
            LockCandidate cands[TargetLock::kMaxCandidates];
            const uint32_t n = lockCandidates(&map_.actors, cands, TargetLock::kMaxCandidates);
            const int t = lock.acquire(cands, n, player.position(), follow.position(),
                                       forwardFromAngles(follow.yaw(), follow.pitch()), &gameplayCollision());
            frame_state.lock_rays += lock.raysLastCall();
            if (t >= 0) {
                follow.setLockTarget(lock.targetPoint());
                lock_log.add("lock-on: %s at %.1f m (%lu candidates, %lu rays, frame %lu)",
                             targetName(&map_.actors, t), lock.distance(), (unsigned long)n,
                             (unsigned long)lock.raysLastCall(), (unsigned long)frame);
            } else {
                follow.recenter();
                lock_log.add("lock-on: no target (%lu candidates, %lu rays), camera recentred (frame %lu)",
                             (unsigned long)n, (unsigned long)lock.raysLastCall(), (unsigned long)frame);
            }
        }
    }
    if (player.state() == CharacterState::Dead) releaseLock(LockLoss::Reset);
    if (lock.locked()) {
        const int t = lock.target();
        const bool kept = lock.update(lockState(&map_.actors, t), actorGround(&map_.actors, t), player.position(), frame_state.dt,
                                      &gameplayCollision(),lockIdentity(&map_.actors,t));
        frame_state.lock_rays += lock.raysLastCall();
        if (!kept) {
            follow.clearLockTarget();
            lock_log.add("lock-on: lost %s (%s, frame %lu)", targetName(&map_.actors, t),
                         lockLossName(lock.lastLoss()), (unsigned long)frame);
        }
    }
    const int direction=lock_switch_input.sample(lock_controls && had_lock && lock.locked() &&
        !(frame_state.down&KEY_DUP),frame_state.camera_stick.x,
        (frame_state.down&KEY_DLEFT)!=0,(frame_state.down&KEY_DRIGHT)!=0);
    if(direction) {
        LockCandidate candidates[TargetLock::kMaxCandidates];
        const uint32_t count=lockCandidates(&map_.actors,candidates,TargetLock::kMaxCandidates);
        const int previous=lock.target();
        const int selected=lock.switchTarget(direction,candidates,count,player.position(),follow.position(),
            forwardFromAngles(follow.yaw(),follow.pitch()),&gameplayCollision());
        frame_state.lock_rays+=lock.raysLastCall();
        if(selected>=0) {
            follow.setLockTarget(lock.targetPoint());
            lock_log.add("lock-on: switch %s -> %s direction=%d candidates=%lu rays=%lu frame=%lu",
                targetName(&map_.actors,previous),targetName(&map_.actors,selected),direction,
                (unsigned long)count,(unsigned long)lock.raysLastCall(),(unsigned long)frame);
        }
    }
    frame_state.lock_ms = msSince(t_lock);
    updateCrowNest(frame_state);
    // Source eligibility is separate from DoorSystem animation/collision ownership.
    const Vec3 facing(-std::sin(player.yaw()), 0.0f, -std::cos(player.yaw()));
    const auto state=player.state();
    bool busy = map_.crow_nest.busy() || ui.menuOpen() || ui.dialogueActive() ||
        !player.grounded() || player.health()<=0 ||
        (state!=CharacterState::Idle && state!=CharacterState::Moving && state!=CharacterState::Running);
    const auto consume_action = [&]() {
        frame_state.down&=~(KEY_A|KEY_R|KEY_Y|KEY_B);
        combat_input.clear();
        pending_roll=pending_jump=b_jump_press=b_tracking=false;
        b_held_time=0;
    };
    map_.chest_loot_hint=-1;
    for(uint32_t i=0;!busy && i<map_.actors.doors.count();++i) {
        const auto h=map_.actors.doors.handle(int(i));
        const auto* o=WorldObjectPolicy::object(world_maps::id(cfg.map),map_.actors.world.name(h));
        const auto* c=o?ChestLifecycle::source(o->map,o->entity):nullptr;
        if(!c || !persistent_.progression.flag(c->opened_flag))continue;
        bool collected=true;
        for(const auto& lot:world_source::kChestLotRows)
            if(lot.lot==c->lot)collected=persistent_.progression.flag(lot.flag);
        DoorAction action;
        if(collected || !map_.actors.doors.action(int(i),&action) ||
           !canCollectChestAt(player,map_.col_query,map_.coll,map_.player_collision_layers,*c,
                              map_.actors.doors.collisionPart(int(i)),action.stand))continue;
        map_.chest_loot_hint=int(i);
        if(frame_state.down&KEY_A) {
            const auto result=ChestLifecycle::collect(*c,persistent_.progression);
            logf("chest loot map=%lu entity=%lu lot=%lu result=%u revision=%lu visibility_owner_part=%d",
                 (unsigned long)c->map,(unsigned long)c->entity,(unsigned long)c->lot,unsigned(result),
                 (unsigned long)persistent_.progression.revision(),map_.actors.doors.collisionPart(int(i)));
            if(result==ProgressionState::LotResult::Awarded && ui_ready) {
                uint32_t lot=c->lot;
                for(unsigned chain=0;lot && chain<sizeof(world_source::kChestLotRows)/sizeof(world_source::kChestLotRows[0]);++chain) {
                    const asylum_source::LotRow* found=nullptr;
                    for(const auto& row:world_source::kChestLotRows)if(row.lot==lot){found=&row;break;}
                    if(!found)break; // awardLot already validated and committed the entire source chain
                    const auto& row=*found;
                    for(unsigned k=0;k<row.item_count;++k) {
                        const auto& item=world_source::kChestLotItems[row.first_item+k];
                        const ds::ui::ItemSpace spaces[]={ds::ui::ItemSpace::Weapon,ds::ui::ItemSpace::Armor,ds::ui::ItemSpace::Ring,ds::ui::ItemSpace::Goods};
                        ui.postItemNotice({spaces[unsigned(item.category)],item.item},item.count,3.0f);
                        logf("chest item entity=%lu row=%lu flag=%lu category=%u item=%lu count=%u quantity=%lu",
                             (unsigned long)c->entity,(unsigned long)row.lot,(unsigned long)row.flag,unsigned(item.category),
                             (unsigned long)item.item,unsigned(item.count),(unsigned long)persistent_.progression.quantity(ItemKind(unsigned(item.category)),item.item));
                    }
                    lot=row.next;
                }
            }
            consume_action();saveProgression(false);
        }
        break;
    }
    map_.source_object_hint=false;
    if(!busy && world_maps::is(cfg.map,world_maps::Burg) && !persistent_.progression.flag(11010100)) {
        const auto& source=world_source::kBurgShortcut;CharTransform t;
        if(map_.actors.world.getTransform(map_.actors.source_shortcut_ladder,&t)) {
            const auto m=transformMatrix(t);
            const auto point=[&](const float* p){return Vec3(m.m[0][0]*p[0]+m.m[0][1]*p[1]+m.m[0][2]*p[2]+m.m[0][3],
                m.m[1][0]*p[0]+m.m[1][1]*p[1]+m.m[1][2]*p[2]+m.m[1][3],m.m[2][0]*p[0]+m.m[2][1]*p[1]+m.m[2][2]*p[2]+m.m[2][3]);};
            const Vec3 prompt=point(source.prompt),stand=point(source.stand),push=point(source.facing)-t.position;
            const Vec3 gap=player.position()-prompt;
            map_.source_object_hint=length(gap)<=source.range && dot(facing,push)>=std::cos(source.angle*.017453293f);
            if(map_.source_object_hint && (frame_state.down&KEY_A)) {
                CharacterController::ActionClip clip;ProgressionState next=persistent_.progression;
                const auto ah=map_.actors.world.animation(map_.actors.source_shortcut_ladder);
                const bool available=map_.actors.player_model>=0 && actionClip(playerView(&map_.actors),source.player_clip,&clip) &&
                    map_.actors.anim.findClip(map_.actors.anim.modelOf(ah),source.object_clip)>=0;
                const Vec3 before=player.position();
                if(available && next.setFlag(source.event) && player.startAction(clip,stand,std::atan2(-push.x,-push.z)) && map_.source_object_action.begin()) {
                    persistent_.progression=next;busy=true;map_.source_object_hint=false;
                    logf("world object admitted event=%lu entity=%lu player_clip=%lu dummy=192 prompt_dummy=194 feet_before=(%.7f %.7f %.7f) stand=(%.7f %.7f %.7f) source_short_move=1 delay=%.6f flag=%u",
                        (unsigned long)source.event,(unsigned long)source.entity,(unsigned long)source.player_clip,before.x,before.y,before.z,stand.x,stand.y,stand.z,source.delay,unsigned(persistent_.progression.flag(source.event)));
                    saveProgression(false);
                }else logf("world object rejected event=%lu reason=animation-or-persistent-capacity-or-action-admission",(unsigned long)source.event);
                consume_action();
            }
        }
    }
    DoorAction f2_route_action;
    bool f2_route_side = false;
    map_.actors.door_hint = busy ? -1 : map_.actors.doors.findInteractable(player.position(), facing);
    // Source11010111 owns this door; A cannot replace the ambush with clip0.
    if (world_maps::is(cfg.map,world_maps::Burg) && map_.actors.door_hint==map_.burg_ambush_door &&
        map_.burg_alley.phase()!=BurgAlleyEvent::Phase::Complete)
        map_.actors.door_hint=-1;
    if (map_.actors.door_hint >= 0 &&
        !asylumDoorPlayerOperable(asylumDoorEntity(map_.actors.world.name(map_.actors.doors.handle(map_.actors.door_hint)))))
        map_.actors.door_hint = -1; // event-driven door (the arena side door): no prompt
    if (!busy && map_.actors.door_hint < 0 && world_maps::is(cfg.map,world_maps::Asylum)) {
        int route_door = -1;
        if (f2EastRouteSideAction(map_.actors, map_.world, player.position(), facing, &route_door, &f2_route_action)) {
            map_.actors.door_hint = route_door;
            f2_route_side = true;
        }
    }
    if ((frame_state.down & KEY_A) && map_.actors.door_hint < 0 && persistent_.progression.has(kDungeonCellKey)) {
        for (uint32_t i = 0; i < map_.actors.doors.count(); ++i) {
            const CharHandle handle = map_.actors.doors.handle(int(i));
            if (asylumDoorEntity(map_.actors.world.name(handle)) != kStartingDoorEntity) continue;
            DoorAction action;
            CharTransform door_transform;
            if (!map_.actors.doors.action(int(i), &action) || !map_.actors.world.getTransform(handle, &door_transform)) break;
            const float dx = player.position().x - action.stand.x;
            const float dz = player.position().z - action.stand.z;
            const float dot = facing.x * action.facing.x + facing.z * action.facing.z;
            logf("starting door probe: player %.2f %.2f %.2f yaw %.1f deg, stand %.2f %.2f, "
                 "distance %.2f, facing dot %.3f (needs >= %.3f), valid %.2f, hint %d",
                 player.position().x, player.position().y, player.position().z,
                 player.yaw() * 57.2957795f, action.stand.x, action.stand.z, std::sqrt(dx * dx + dz * dz),
                 dot, std::cos(60.0f * 0.017453293f), 0.95f, map_.actors.door_hint);
            break;
        }
    }
    map_.actors.taurus_fog_hint=false;
    const bool passage_controls=!busy && !paused && !opening_handoff && !bow_aim.active() &&
        !map_.cameras.active() && !map_.crow_nest.departureReady();
    // Burg has two source fog walks of the same line-action shape: Taurus (EMEVD 11015380) and the
    // Bell Gargoyles (11015390). The single passage owner is rebound, while idle, to the one in use.
    const LineActionSource* gate=nullptr;const ObjectBarriers* gate_barriers=nullptr;uint32_t gate_flag=0;
    if(world_maps::is(cfg.map,world_maps::Burg) && passage_controls && map_.actors.player_model>=0) {
        if(!persistent_.progression.flag(taurus_source::kDefeated) &&
           lineActionGeometry(taurus_fog_source::kEntry,player.position(),player.yaw()))
            gate=&taurus_fog_source::kEntry,gate_barriers=&map_.fog_barriers;
        else if(map_.gargoyle_barriers.count() && !persistent_.progression.flag(bell_gargoyle_source::kDefeated) &&
                lineActionGeometry(bell_gargoyle_source::kEntry,player.position(),player.yaw()))
            gate=&bell_gargoyle_source::kEntry,gate_barriers=&map_.gargoyle_barriers,gate_flag=bell_gargoyle_source::kFogWalked;
    }
    if(gate && (!map_.player_passage.source() || map_.player_passage.source()->entity!=gate->entity)) {
        if(map_.player_passage.active() ||
           !map_.player_passage.bind(*gate,*gate_barriers,map_.world,map_.col_query,map_.player_collision_layers)) {
            if(!map_.player_passage.active())logf("fog passage rebind failed entity=%lu",(unsigned long)gate->entity);
            gate=nullptr;
        }
    }
    if(gate) {
        const auto& passage_source=*gate;
        const auto& data=playerView(&map_.actors);
        const int animation=animationIndex(data,passage_source.clip);
        CharacterController::ActionClip clip;
        const bool resource=animation>=0 && actionClip(data,passage_source.clip,&clip) &&
            sourceActionWindows(data,unsigned(animation),&clip) &&
            GroundedActionPassage::supports(passage_source,data,unsigned(animation),clip);
        map_.actors.taurus_fog_hint=resource && map_.player_passage.admits(player,clip,passage_controls,gameplayCollision());
        if((frame_state.down&KEY_A) && map_.actors.taurus_fog_hint) {
            // begin repeats the same state/identity/support predicate, then
            // preflights real support along the actual loaded root trajectory.
            const bool started=map_.player_passage.begin(player,clip,passage_controls,gameplayCollision());
            // EMEVD 11015390 restarts right after ForceAnimation 7410, which sets its flag (read by 11010000).
            if(started && gate_flag)persistent_.progression.setFlag(gate_flag);
            logf("fog passage A entity=%lu clip=%lu started=%u refusal=%u sample=%d serial=%lu grounded=%u feet=%.7f %.7f %.7f",
                (unsigned long)passage_source.entity,(unsigned long)passage_source.clip,unsigned(started),
                unsigned(map_.player_passage.refusal()),map_.player_passage.refusalSample(),
                (unsigned long)player.actionSerial(),unsigned(player.grounded()),player.position().x,player.position().y,player.position().z);
            consume_action();busy=true;map_.actors.taurus_fog_hint=false;
        }
    }
    map_.actors.bonfire_hint = -1;
    map_.actors.map_treasure_hint = -1;
    map_.actors.enemy_loot_hint = -1;
    float nearest_loot = 1e9f;
    for (uint8_t i = 0; !busy && i < persistent_.progression.enemyLootCount(); ++i) {
        if(!persistent_.progression.enemyLootOnCurrentMap(i))continue;
        const auto& drop = *persistent_.progression.enemyLoot(i);
        const float distance = length(drop.position-player.position());
        if (distance < nearest_loot && canInteractAt(player,gameplayCollision(),drop.position)) {
            nearest_loot = distance; map_.actors.enemy_loot_hint = i;
        }
    }
    if (!busy && world_maps::is(cfg.map,world_maps::Asylum)) {
        float nearest = 1e9f;
        for (unsigned i=0;i<sizeof(player_source::kMapTreasures)/sizeof(player_source::kMapTreasures[0]);++i) {
            const auto& treasure=player_source::kMapTreasures[i];
            const Vec3 point(treasure.x,treasure.y,treasure.z);
            if (persistent_.progression.flag(treasure.flag) || (treasure.after && !persistent_.progression.flag(treasure.after)) ||
                !canInteractAt(player,gameplayCollision(),point)) continue;
            const float distance=length(point-player.position());
            if (distance<nearest) {nearest=distance;map_.actors.map_treasure_hint=int(i);}
        }
    }
    if(!busy && player.state()!=CharacterState::Dead) {
        const uint32_t here=world_maps::place(world_maps::id(cfg.map));
        for(const auto& b:world_maps::bonfires)if(b.map==here && nearBonfire(b.object) && BonfireController::revealed(b.object,persistent_.progression)) {
            map_.actors.bonfire_hint=int(b.object);break;
        }
    }
    map_.burg_treasure_hint=-1;
    if(world_maps::is(cfg.map,world_maps::Burg) && !busy && player.health()>0) {
        float nearest=1e9f;
        for(unsigned i=0;i<sizeof(burg_encounter::kTreasures)/sizeof(burg_encounter::kTreasures[0]);++i) {
            const auto& t=burg_encounter::kTreasures[i];const Vec3 point(t.x,t.y,t.z);
            const float distance=length(point-player.position());
            if(distance<nearest && !persistent_.progression.flag(t.flag) && canInteractAt(player,gameplayCollision(),point)) {
                nearest=distance;map_.burg_treasure_hint=int(i);
            }
        }
        // The corpses of burg_treasure_tables.h: whole lots of the item catalogue.
        int whole=-1;
        if(map_.burg_treasure_hint<0 && canPillage(player)) {
            float reach=kTreasureReachSquared;
            const auto& rows=burg_encounter::kLotTreasures;
            for(unsigned i=0;i<sizeof(rows)/sizeof(rows[0]);++i)
                if(persistent_.progression.lotDue(rows[i].lot) && treasureNearer(player.position(),rows[i].place,&reach))whole=int(i);
            if(whole>=0)map_.burg_treasure_hint=int(sizeof(burg_encounter::kTreasures)/sizeof(burg_encounter::kTreasures[0]))+whole;
        }
        if(whole>=0 && (frame_state.down&KEY_A) && map_.actors.door_hint<0 && map_.actors.bonfire_hint<0) {
            awardLot(persistent_.progression,ui_ready?&ui:nullptr,burg_encounter::kLotTreasures[whole].lot);
            map_.burg_treasure_hint=-1;
            frame_state.down&=~KEY_A;saveProgression(false);
        }
        if((frame_state.down&KEY_A) && map_.burg_treasure_hint>=0 && map_.actors.door_hint<0 && map_.actors.bonfire_hint<0) {
            const auto& t=burg_encounter::kTreasures[map_.burg_treasure_hint];
            const auto result=collectBurgTreasure(unsigned(map_.burg_treasure_hint),persistent_.progression);
            if(result==ProgressionState::LotResult::Awarded && ui_ready) {
                const ds::ui::ItemSpace spaces[]={ds::ui::ItemSpace::Weapon,ds::ui::ItemSpace::Armor,ds::ui::ItemSpace::Ring,ds::ui::ItemSpace::Goods};
                ui.postItemNotice({spaces[t.category],t.item},t.count,3);
            }
            logf("Burg treasure part=%s source_entity=%ld lot=%lu flag=%lu item=%lu count=%lu result=%u",
                t.part,(long)t.entity,(unsigned long)t.lot,(unsigned long)t.flag,(unsigned long)t.item,(unsigned long)t.count,unsigned(result));
            frame_state.down&=~KEY_A;saveProgression(false);
        }
    }
    updateHiddenTreasures(frame_state,busy);
    map_module_.get().interaction(*this,frame_state);
    // MSB treasure interaction for o0500_0000 / 1811600. Source position is mirrored to
    // runtime Z exactly as dsconv.game_point_to_runtime does. Event 11810350 disables the
    // corpse after 11810000; collecting 51810000 does not remove the corpse mesh.
    const float tx = player.position().x - map_.starting_treasure_pos.x;
    const float tz = player.position().z - map_.starting_treasure_pos.z;
    const bool treasure_near = tx * tx + tz * tz <= 1.15f * 1.15f &&
                               std::fabs(player.position().y - map_.starting_treasure_pos.y) <= 1.0f;
    const bool key_hint = !busy && world_maps::is(cfg.map,world_maps::Asylum) && treasure_near && !persistent_.progression.flag(kStartingTreasureFlag) &&
                          !persistent_.progression.flag(kAsylumCompletionFlag);
    map_.actors.oscar_hint = -1;
    if (!busy && world_maps::is(cfg.map,world_maps::Asylum)) {
        for (int i = 0; i < map_.actors.actor_count; ++i) {
            if (map_.actors.actors[i].entity_id != 6023 || !map_.actors.actors[i].visit_enabled) continue;
            CharTransform oscar_transform;
            if (!map_.actors.world.getTransform(map_.actors.actors[i].ch, &oscar_transform)) continue;
            const float ox = player.position().x - oscar_transform.position.x;
            const float oz = player.position().z - oscar_transform.position.z;
            if (ox * ox + oz * oz <= 2.25f * 2.25f &&
                std::fabs(player.position().y - oscar_transform.position.y) <= 2.0f)
                map_.actors.oscar_hint = i;
            break;
        }
    }
    map_.actors.asylum_route_hint = 0;
    if (world_maps::is(cfg.map,world_maps::Asylum) && !busy && map_.actors.door_hint < 0 &&
        !persistent_.progression.flag(11810090) && player.state() != CharacterState::Dead) {
        // Source event 11810090: ActionButton anchors are regions 1812600/1812601,
        // with line_intersects object 1811700. Their 1 m boxes sit on opposite sides.
        const Vec3 wall(5.87f, 201.78f, -19.63f);
        const float dx = wall.x - player.position().x, dz = wall.z - player.position().z;
        const float d2 = dx * dx + dz * dz;
        const float d = std::sqrt(d2);
        const float toward = d > 1e-4f ? (facing.x * dx + facing.z * dz) / d : 1.0f;
        if (d <= 1.65f && std::fabs(player.position().y - wall.y) <= 1.6f && toward >= 0.35f)
            map_.actors.asylum_route_hint = 1;
    }
    if (world_maps::is(cfg.map,world_maps::Asylum) && !busy && map_.actors.door_hint < 0 && !map_.actors.asylum_route_hint &&
        player.state() != CharacterState::Dead &&
        map_.asylum_events.fogPromptAvailable(player.position(), facing, persistent_.progression))
        map_.actors.asylum_route_hint = 2;
    // otherwise a ladder whose foot (or top edge) is in reach, facing it (LadderSet; getting on,
    // the rungs and getting off follow the ladder clips, the stick climbs up or down)
    bool ladder_from_top = false;
    map_.actors.ladder_hint = busy || map_.actors.door_hint >= 0 || !player.grounded()
                             ? -1 : map_.ladders.findStart(player.position(), facing, &ladder_from_top);
    const auto* hinted_ladder=map_.actors.ladder_hint>=0 ? WorldObjectPolicy::ladder(world_maps::id(cfg.map),map_.ladders.ladder(uint32_t(map_.actors.ladder_hint)).foot):nullptr;
    if (map_.actors.ladder_hint>=0 &&
        (!map_module_.get().ladderOpen(*this,map_.ladders.ladder(uint32_t(map_.actors.ladder_hint)).foot,
            WorldObjectPolicy::ladderRegistered(world_maps::id(cfg.map),
                map_.ladders.ladder(uint32_t(map_.actors.ladder_hint)).foot,persistent_.progression)) ||
         (hinted_ladder && hinted_ladder->entity==1011149 &&
          (!map_.source_object_action.complete() || !map_.actors.world.valid(map_.actors.source_shortcut_ladder))))) {
        if (frame_state.down&KEY_A) {
            const auto& l=map_.ladders.ladder(uint32_t(map_.actors.ladder_hint));
            const auto* source=WorldObjectPolicy::ladder(world_maps::id(cfg.map),l.foot);
            logf("world ladder rejected entity=%lu prerequisite=%lu reason=source-registration-unavailable",
                 (unsigned long)(source?source->entity:0),(unsigned long)(source?source->require_flag:0));
            frame_state.down&=~KEY_A;
        }
        map_.actors.ladder_hint=-1;
    }
    if ((cfg.dev_route_autoplay || cfg.dev_oscar_f2_autoplay || cfg.dev_oscar_fog_autoplay) && development_.route_press_a) {
        frame_state.down |= KEY_A;
        development_.route_press_a = false;
    }
    if (world_maps::is(cfg.map,world_maps::Asylum) && (frame_state.down & KEY_A) && !key_hint && !persistent_.progression.flag(kStartingTreasureFlag) &&
        map_.actors.door_hint < 0 && map_.actors.ladder_hint < 0) {
        logf("starting treasure 1811600 unavailable: player %.2f %.2f %.2f, delta %.2f %.2f %.2f, "
             "near=%u grounded=%u busy=%u",
             player.position().x, player.position().y, player.position().z,
             tx, player.position().y - map_.starting_treasure_pos.y, tz,
             unsigned(treasure_near), unsigned(player.grounded()), unsigned(busy));
    }
    if ((frame_state.down & KEY_A) && map_.actors.door_hint < 0 && map_.actors.ladder_hint >= 0) {
        const Ladder& l = map_.ladders.ladder(uint32_t(map_.actors.ladder_hint));
        CharacterController::LadderSpec spec;
        spec.foot = l.foot;
        spec.facing = l.facing;
        spec.top = l.top;
        if (player.startClimb(spec, ladder_from_top, &gameplayCollision())) {
            const auto* source=WorldObjectPolicy::ladder(world_maps::id(cfg.map),l.foot);
            logf("ladder %d: getting on from %s (frame %lu, %d rungs)", map_.actors.ladder_hint,
                 ladder_from_top ? "above" : "below", (unsigned long)frame, player.ladderRungs() + 1);
            logf("world ladder admitted entity=%lu start=%lu stop=%lu from_top=%u clip=%lu feet=(%.6f %.6f %.6f)",
                 (unsigned long)(source?source->entity:0),(unsigned long)(source?source->start:0),
                 (unsigned long)(source?source->stop:0),unsigned(ladder_from_top),
                 (unsigned long)player.climbClipId(),player.position().x,player.position().y,player.position().z);
            map_.actors.ladder_hint = -1;
            consume_action();
        }
    }
    if ((frame_state.down & KEY_A) && map_.actors.door_hint >= 0) {
        const int door = map_.actors.door_hint;
        const char* door_name = map_.actors.world.name(map_.actors.doors.handle(door));
        const uint32_t door_entity = asylumDoorEntity(door_name);
        const bool starting_door = door_entity == kStartingDoorEntity;
        const auto* source=door_entity ? nullptr : WorldObjectPolicy::object(world_maps::id(cfg.map),door_name);
        const auto* chest=source?ChestLifecycle::source(source->map,source->entity):nullptr;
        ProgressionState proposed;
        const auto admission=door_entity ? WorldObjectPolicy::Result::Ready :
            chest ? (map_.chest_event.active()?WorldObjectPolicy::Result::EventOwned:ChestLifecycle::eligible(*source,persistent_.progression)) :
            source ? WorldObjectPolicy::prepare(*source,persistent_.progression,&proposed,map_module_.get().atOpenSide(*this)) : WorldObjectPolicy::Result::Unsupported;
        if (admission!=WorldObjectPolicy::Result::Ready) {
            logf("world door rejected map=%lu part=%s entity=%lu flag=%lu reason=%s key=%lu alternate=%lu failed_message=%ld",
                 (unsigned long)world_maps::id(cfg.map),door_name?door_name:"?",(unsigned long)(source?source->entity:0),
                 (unsigned long)(source?source->opened_flag:0),WorldObjectPolicy::reason(admission),
                 (unsigned long)(source?source->requirement:0),(unsigned long)(source?source->alternate:0),
                 long(source?source->failed_message:-1));
            if(ui_ready)ui.postMessage(admission==WorldObjectPolicy::Result::Locked?"Locked":
                admission==WorldObjectPolicy::Result::OtherSide?"Opens from the other side":"Won't open",2.0f);
            consume_action();
        } else if (door_entity && !canOpenDoor(door_entity, persistent_.progression)) {
            logf("Asylum door %s entity %lu: required source item/activation unavailable",
                 door_name ? door_name : "?", (unsigned long)door_entity);
            if(ui_ready)ui.postMessage("Locked",2.0f);
            map_.actors.door_hint = -1;
            consume_action();
        } else {
            DoorAction act;
            CharacterController::ActionClip clip;
            bool go = true;
            uint32_t pushed = 0;
            bool door_action_available = false;
            if (f2_route_side) {
                act = f2_route_action;
                door_action_available = true;
            } else {
                door_action_available = map_.actors.doors.action(door, player.position(), &act);
            }
            const bool has_player_action = map_.actors.player_model >= 0 && door_action_available &&
                                           actionClip(playerView(&map_.actors), act.player_anim, &clip);
            // The clip of the pull side is the push clip + 2 (0x315ED0).
            const uint32_t expected=source?source->player_clip+(map_.actors.doors.pushSide(door,player.position())?0:2):0;
            if (!has_player_action || (source && act.player_anim!=expected)) {
                logf("world door rejected part=%s entity=%lu reason=source-player-animation-unavailable-or-mismatch expected=%lu available=%u",
                     door_name?door_name:"?",(unsigned long)(source?source->entity:door_entity),
                     (unsigned long)(source?expected:starting_door?7110:0),unsigned(has_player_action));
                go = false;
            } else if (has_player_action) {
                // ObjAct110.chrSorbType1 only turns the user; never move the
                // capsule into the chest body's retained collision.
                go = player.startAction(clip, chest?player.position():act.stand, std::atan2(-act.facing.x, -act.facing.z));
                pushed = go ? act.player_anim : 0;
            }
            if (go && map_.actors.doors.open(door)) {
                // ObjectActivated: 11810111 (front gate -> 11810112), 11810100 slots, 11810110.
                if (door_entity) map_.asylum_events.onObjectActivated(door_entity, persistent_.progression);
                else if(chest)map_.chest_event.begin(chest,door);
                else persistent_.progression=proposed;
                logf("door %s opening (frame %lu, player a%05lu%s%s)", map_.actors.world.name(map_.actors.doors.handle(door)),
                     (unsigned long)frame, (unsigned long)pushed, clip.count ? ", with motion" : "",
                     f2_route_side ? ", F2 route side" : "");
                if(source)logf("world door admitted map=%lu part=%s entity=%lu objact=%lu flag=%lu msb_flag=%lu player_clip=%lu source_object_clip=%lu collision_part=%d key_retained=%u alternate_retained=%u",
                    (unsigned long)source->map,door_name,(unsigned long)source->entity,(unsigned long)source->param,
                    (unsigned long)source->opened_flag,(unsigned long)source->msb_flag,(unsigned long)pushed,
                    (unsigned long)source->object_clip,map_.actors.doors.collisionPart(door),
                    unsigned(persistent_.progression.has(source->requirement)),unsigned(persistent_.progression.has(source->alternate)));
                map_.actors.door_hint = -1;
                consume_action();saveProgression(false);
            } else if(go && chest) {
                player.cancelAction(act.player_anim);
                logf("chest opening rejected entity=%lu reason=object-playback-failed; player owner released",(unsigned long)chest->entity);
            }
        }
    }
    if ((frame_state.down & KEY_A) && map_.actors.asylum_route_hint == 1 && map_.actors.door_hint < 0 &&
        map_.actors.ladder_hint < 0 && !persistent_.progression.flag(11810090)) {
        // EMEVD calls Move(..., short_move=True) to the anchor selected by the action
        // button, then plays player clip 7410 and disables the light-wall object.
        const bool before = player.position().x >= 5.87f;
        Vec3 destination;
        float destination_yaw = 0.0f;
        const bool anchored = asylumRegionAnchor(before ? 1812600 : 1812601, &destination, &destination_yaw);
        // MSB anchors supply the model's +Z yaw. Player actions use -Z forward,
        // and drawCharacter adds pi back to the controller yaw. Convert at this
        // boundary so clip 7410 travels through CP1 from either source anchor.
        destination_yaw = std::remainder(destination_yaw + float(M_PI), 2.0f * float(M_PI));
        CharacterController::ActionClip clip;
        const bool has_clip = map_.actors.player_model >= 0 &&
                              actionClip(playerView(&map_.actors), 7410, &clip);
        const bool can_act = player.grounded() && player.state() != CharacterState::Rolling &&
                             player.state() != CharacterState::Staggered;
        if (has_clip && can_act && anchored &&
            player.shortMove(destination, destination_yaw, &gameplayCollision())) {
            const bool anim_started = player.startAction(clip, player.position(), destination_yaw);
            if (anim_started) {
                persistent_.progression.setFlag(11810090);
                if (map_.cp1_collision_part >= 0 &&
                    !map_.world.setPartEnabled(uint32_t(map_.cp1_collision_part), false))
                    logf("EMEVD 11810090: collision o8952_0000 could not be disabled");
                const Vec3 direction = forwardFromAngles(destination_yaw,0.0f);
                logf("EMEVD 11810090: ActionButton from %s anchor; Move short_move to same region, clip 7410 started; controller_yaw=%.1f forward=(%.3f %.3f) root_distance=%.3f; object 1811700 disabled, flag set; VFX 1811701 disabled by progression",
                     before ? "1812600" : "1812601", destination_yaw * 57.2957795f,
                     direction.x,direction.z,clip.count ? clip.distance[clip.count-1] : 0.0f);
                map_.actors.asylum_route_hint = 0;
                frame_state.down &= ~KEY_A;
            }
        } else {
            logf("EMEVD 11810090: action unavailable (clip 7410=%d, grounded=%d, anchor=%d)",
                 has_clip ? 1 : 0, can_act ? 1 : 0, anchored ? 1 : 0);
        }
    }
    if ((frame_state.down & KEY_A) && map_.actors.asylum_route_hint == 2 && map_.actors.door_hint < 0 && map_.actors.ladder_hint < 0) {
        CharacterController::ActionClip clip;
        const bool has_clip = map_.actors.player_model >= 0 &&
                              actionClip(playerView(&map_.actors), 7410, &clip);
        const bool can_act = player.grounded() && player.state() != CharacterState::Rolling &&
                             player.state() != CharacterState::Staggered;
        Vec3 face_target;
        const bool has_face_target = asylumRegionAnchor(1812997, &face_target, nullptr);
        const float face_yaw = has_face_target
            ? std::atan2(-(face_target.x - player.position().x), -(face_target.z - player.position().z))
            : player.yaw();
        if (has_clip && can_act && has_face_target &&
            player.startAction(clip, player.position(), face_yaw) &&
            map_.asylum_events.traverseFog(persistent_.progression))
            logf("EMEVD 11815390: fog 1811990 ActionButton at region 1812998 (frame %lu)", (unsigned long)frame);
        else
            logf("EMEVD 11815390: fog action unavailable (clip 7410=%d, can_act=%d, face_target=%d)",
                 has_clip ? 1 : 0, can_act ? 1 : 0, has_face_target ? 1 : 0);
        map_.actors.asylum_route_hint = 0;
        frame_state.down &= ~KEY_A;
    }
    if (map_.actors.oscar_hint >= 0 && map_.actors.door_hint < 0 && map_.actors.ladder_hint < 0 &&
        (frame_state.down & KEY_A) && !map_.oscar_controller.dialogueActive()) {
        if (persistent_.progression.flag(1073)) {
            const uint32_t estus_before = persistent_.progression.quantity(201);
            const uint32_t east_key_before = persistent_.progression.quantity(2012);
            const uint32_t pilgrim_key_before = persistent_.progression.quantity(2011);
            OscarResult result = map_.oscar_controller.lootCorpse(persistent_.progression);
            const uint32_t estus_gained = persistent_.progression.quantity(201) - estus_before;
            const uint32_t east_key_gained = persistent_.progression.quantity(2012) - east_key_before;
            const uint32_t pilgrim_key_gained = persistent_.progression.quantity(2011) - pilgrim_key_before;
            if (result.reward == ProgressionState::LotResult::Awarded && ui_ready) {
                if (estus_gained && oscar_notice_count < 3) {
                    oscar_notice_goods[oscar_notice_count] = 201;
                    oscar_notice_counts[oscar_notice_count++] = estus_gained;
                }
                if (east_key_gained && oscar_notice_count < 3) {
                    oscar_notice_goods[oscar_notice_count] = 2012;
                    oscar_notice_counts[oscar_notice_count++] = east_key_gained;
                }
                if (pilgrim_key_gained && oscar_notice_count < 3) {
                    oscar_notice_goods[oscar_notice_count] = 2011;
                    oscar_notice_counts[oscar_notice_count++] = pilgrim_key_gained;
                }
                if (!estus_gained && !east_key_gained && !pilgrim_key_gained)
                    ui.postMessage("Recovered Oscar's items", 3.0f);
            }
            logf("Oscar corpse entity 6023 interaction: lot 6020 result=%u; gained goods 201=%lu 2012=%lu 2011=%lu",
                 unsigned(result.reward), (unsigned long)estus_gained, (unsigned long)east_key_gained,
                 (unsigned long)pilgrim_key_gained);
        } else if (!map_.oscar_dialogue_bank.valid()) {
            if (ui_ready) ui.postMessage("Oscar dialogue asset is unavailable", 3.0f, true);
            logf("Oscar interaction blocked: ODLG resource unavailable");
        } else {
            const OscarResult result = map_.oscar_controller.interact(persistent_.progression);
            if (!publishOscarDialogue(ui, map_.oscar_controller, map_.oscar_dialogue_bank)) {
                logf("Oscar interaction: no source dialogue for state=%u line=%u",
                     unsigned(result.talk_state), unsigned(result.line_index));
                map_.oscar_controller.cancel();
                ui.clearDialogue();
            } else {
                logf("Oscar entity 6023: t181602 state=%u line=%u flags 71810050/51/52=%u/%u/%u "
                     "11810590/91/92=%u/%u/%u; goods 201=%lu 2012=%lu",
                     unsigned(result.talk_state), unsigned(result.line_index),
                     unsigned(persistent_.progression.flag(71810050)), unsigned(persistent_.progression.flag(71810051)),
                     unsigned(persistent_.progression.flag(71810052)), unsigned(persistent_.progression.flag(11810590)),
                     unsigned(persistent_.progression.flag(11810591)), unsigned(persistent_.progression.flag(11810592)),
                     (unsigned long)persistent_.progression.quantity(201), (unsigned long)persistent_.progression.quantity(2012));
            }
        }
        frame_state.down &= ~KEY_A;
    }
    if (ui.dialogueActive()) {
        // Dialogue owns the buttons and pauses player locomotion; do not let the same A/B
        // input also attack, evade, jump, or open a nearby object.
        frame_state.down = frame_state.held = 0;
        frame_state.cp.dx = frame_state.cp.dy = 0;
        frame_state.in.move_x = frame_state.in.move_z = frame_state.in.turn = frame_state.in.look = frame_state.in.rise = 0.0f;
        pending_roll = pending_jump = b_jump_press = b_tracking = false;
    combat_input.clear();
        b_held_time = 0.0f;
    }
    recovery_hint = !busy && persistent_.progression.recoveryOnCurrentMap() && canRecoverSouls(persistent_.progression, player, gameplayCollision());
    if ((frame_state.down & KEY_A) && recovery_hint) {
        const uint32_t before_humanity=persistent_.progression.humanity();
        const uint32_t recovered = persistent_.progression.recoverSouls();
        logf("souls reason=recovered amount=%lu total=%lu", (unsigned long)recovered, (unsigned long)persistent_.progression.souls());
        logf("Humanity reason=recovered amount=%lu total=%lu",
             (unsigned long)(persistent_.progression.humanity()-before_humanity),(unsigned long)persistent_.progression.humanity());
        if (ui_ready) ui.postMessage("Bloodstain retrieved", 3.0f);
        recovery_hint = false;
        frame_state.down &= ~KEY_A;
    }
    if ((frame_state.down & KEY_A) && map_.actors.bonfire_hint >= 0 && map_.actors.door_hint < 0 &&
        map_.actors.ladder_hint < 0 && map_.actors.oscar_hint < 0) {
        const uint32_t bonfire = uint32_t(map_.actors.bonfire_hint);
        const uint32_t spawn_id = BonfireController::spawnFor(bonfire);
        Vec3 spawn;
        float spawn_yaw = player.yaw();
        bool source_spawn = sceneSpawnPoint(spawn_id, &spawn, &spawn_yaw);
        if(!source_spawn && !world_maps::is(cfg.map,world_maps::Asylum)) {
            logf("bonfire rejected: missing source spawn %lu",(unsigned long)spawn_id);return;
        }
        if (!source_spawn) {
            // Compatibility fallback for older asset bundles without SpawnPointEvents.
            // Their paired talk-character placement is INFERRED and has no verified yaw.
            spawn = bonfire == 1811960 ? Vec3(3.1f, 196.41f, -7.44f)
                                       : Vec3(33.34f, 193.65f, 26.47f);
        }
        const BonfireController::Result result = BonfireController().interact(bonfire, persistent_.progression);
        if (result != BonfireController::Result::Capacity && result != BonfireController::Result::InvalidBonfire) {
            active_respawn_position = spawn;
            active_respawn_yaw = spawn_yaw;
            active_respawn_entity = spawn_id;
            active_respawn_source = source_spawn ? "bonfire MSB spawn point" : "inferred bonfire talk placement";
            const float healed = player.restoreAtBonfire();
            persistent_.player_.effects().reset();
            persistent_.progression.markPlayerStateChanged();
            map_.asylum_events.onRest();
            persistent_.progression.resetEnemyDefeats();
            respawnActors(&map_.actors, &persistent_.progression);
            if(persistent_.progression.currentMap()==neutral_source::kMap) {
                for(int i=0;i<map_.actors.actor_count;++i) {
                    const auto& a=map_.actors.actors[i];if(a.progression_key!=neutral_source::kEntity)continue;
                    logf("neutral NPC after bonfire rest entity=6270 present=%u visible=%u dead=%u interaction_only=%u HP=%.6f hostile_flag=%u death_flag=%u talk_eligible=%u souls=%lu",
                         unsigned(a.aliveForGameplay()),unsigned(map_.actors.world.visible(a.ch)),unsigned(a.dead),unsigned(a.interaction_only),a.health,
                         unsigned(NeutralNpcState::hostile(persistent_.progression)),unsigned(NeutralNpcState::dead(persistent_.progression)),
                         unsigned(NeutralNpcState::canTalk(persistent_.progression)),(unsigned long)persistent_.progression.souls());
                }
            }
            map_module_.get().actorsReset(*this);
            logBurgActorMemory(map_.actors,"bonfire-rest");
            if (map_.actors.asylum_boss_spawned)
                resetAsylumDemonAfterPlayerDeath(map_.actors.asylum_boss_controller, map_.actors.asylum_boss,
                                                 map_.actors.world, map_.actors.asylum_boss_home,
                                                 map_.actors.asylum_boss_home_yaw,
                                                 !persistent_.progression.flag(11810314) && !persistent_.progression.flag(16),
                                                 map_.actors.asylum_boss_standby);
            logf("bonfire %lu rested; spawn %lu %s at %.2f %.2f %.2f; HP +%.0f; Estus %lu/%lu; HP %.3f/%.3f SP %.3f/%.3f",
                 (unsigned long)bonfire, (unsigned long)spawn_id,
                 source_spawn ? "MSB" : "INFERRED talk-character fallback", spawn.x, spawn.y, spawn.z,
                 healed, (unsigned long)persistent_.progression.quantity(201),
                 (unsigned long)persistent_.progression.estusCapacity(),player.health(),player.maxHealth(),player.stamina(),player.maxStamina());
            if (ui_ready) ui.postMessage("Rested at Bonfire", 2.0f);
            if(ui_active && map_.bonfire_menu.open(bonfire,persistent_.progression,player)) {
                bonfire_menu_health=player.health();
                bonfire_menu_contacts=map_.actors.hits_taken+map_.actors.blocked;
                bow_use.cancel();combat_input.clear();
                showBonfireMenu(ui,map_.bonfire_menu,persistent_.progression);
                frame_state.down=frame_state.held=0;frame_state.cp.dx=frame_state.cp.dy=0;
                frame_state.in.move_x=frame_state.in.move_z=frame_state.in.turn=frame_state.in.look=frame_state.in.rise=0;
            }
        }
        map_.actors.bonfire_hint = -1;
    }
    if ((frame_state.down & KEY_A) && key_hint && map_.actors.door_hint < 0 && map_.actors.ladder_hint < 0) {
        // The mesh object's visibility is phase-controlled by event 11810350. The MSB
        // treasure interaction is independently declared and only unavailable after the
        // level-completion event; do not infer visibility from Object::DisableObject.
        const auto result = persistent_.progression.collectStartingKey(false);
        logf("treasure 1811600 lot 1810000: %s",
             result == ProgressionState::TreasureResult::Collected ? "Dungeon Cell Key acquired" : "already collected");
        if (ui_ready && result == ProgressionState::TreasureResult::Collected) {
            if (ui.originalStyle()) ui.postItemNotice(ds::ui::goods(2010), 1, 3.0f);
            else ui.postMessage("Dungeon Cell Key obtained", 2.0f);
        }
        frame_state.down &= ~KEY_A;
    }
    if ((frame_state.down & KEY_A) && map_.actors.map_treasure_hint >= 0 && map_.actors.door_hint < 0 &&
        map_.actors.ladder_hint < 0 && map_.actors.oscar_hint < 0 && map_.actors.bonfire_hint < 0 &&
        map_.actors.asylum_route_hint == 0) {
        const auto& treasure=player_source::kMapTreasures[map_.actors.map_treasure_hint];
        const uint32_t before=persistent_.progression.quantity(treasure.goods);
        const auto result=persistent_.progression.awardLot(treasure.lot);
        const uint32_t gained=persistent_.progression.quantity(treasure.goods)-before;
        logf("map treasure part=%s entity=%ld lot=%lu flag=%lu result=%u goods=%lu gained=%lu",
             treasure.part,(long)treasure.entity,(unsigned long)treasure.lot,(unsigned long)treasure.flag,
             unsigned(result),(unsigned long)treasure.goods,(unsigned long)gained);
        if (gained && ui_ready) ui.postItemNotice(ds::ui::goods(treasure.goods),gained,3.0f);
        map_.actors.map_treasure_hint=-1;
        frame_state.down &= ~KEY_A;
    }
    if ((frame_state.down & KEY_A) && map_.actors.enemy_loot_hint >= 0 && map_.actors.door_hint < 0 &&
        map_.actors.ladder_hint < 0 && map_.actors.oscar_hint < 0 && map_.actors.bonfire_hint < 0 &&
        map_.actors.asylum_route_hint == 0) {
        const auto* pending = persistent_.progression.enemyLoot(uint8_t(map_.actors.enemy_loot_hint));
        if (pending && canInteractAt(player,gameplayCollision(),pending->position)) {
            const auto drop = *pending;
            uint32_t solaire_before[9]{};
            if(drop.entity==6001)for(unsigned k=0;k<9;++k) {
                const auto& slot=solaire_loot::kSlots[k];
                solaire_before[k]=persistent_.progression.quantity(inventoryKey(ItemKind(uint8_t(slot.category)),slot.item));
            }
            ProgressionState::LotItems taken;
            const bool collected = persistent_.progression.collectEnemyLoot(uint8_t(map_.actors.enemy_loot_hint),&taken);
            if(collected && drop.entity==6001)for(unsigned k=0;k<9;++k) {
                const auto& slot=solaire_loot::kSlots[k];const uint32_t key=inventoryKey(ItemKind(uint8_t(slot.category)),slot.item);
                logf("Solaire ItemLot6000 pickup row=%lu key=%lu gained=%lu owned=%lu",(unsigned long)solaire_loot::kRows[k].lot,
                    (unsigned long)key,(unsigned long)(persistent_.progression.quantity(key)-solaire_before[k]),(unsigned long)persistent_.progression.quantity(key));
            }
            logf("enemy loot pickup entity=%lu lot=%lu key=%lu count=%lu result=%s owned=%lu",
                 (unsigned long)drop.entity, (unsigned long)drop.lot, (unsigned long)drop.key,
                 (unsigned long)drop.count, collected ? "collected" : "rejected",
                 (unsigned long)persistent_.progression.quantity(drop.key));
            if(taken.count>1)logf("enemy loot pickup entity=%lu: %u drops share a flag and were taken together",(unsigned long)drop.entity,taken.count);
            if (ui_ready) {
                if (collected && drop.entity==6001) ui.postMessage("Solaire's belongings acquired",4.0f);
                else if (collected) for(unsigned k=0;k<taken.count;++k)ui.queueItemNotice(ds::ui::itemOfKey(taken.items[k].key),taken.items[k].count,3.0f);
                else ui.postMessage("Cannot pick up item",2.0f);
            }
            // One press takes everything the same enemy left (every row of its lot chain is a drop of its own).
            auto& progress=persistent_.progression;
            for(uint8_t i=0;collected && drop.entity!=6001 && i<progress.enemyLootCount();) {
                const auto more=*progress.enemyLoot(i);
                if(more.entity!=drop.entity || length(more.position-drop.position)>1 || !progress.collectEnemyLoot(i,&taken)){++i;continue;}
                logf("enemy loot pickup entity=%lu lot=%lu key=%lu count=%lu result=collected",(unsigned long)more.entity,
                     (unsigned long)more.lot,(unsigned long)more.key,(unsigned long)more.count);
                for(unsigned k=0;ui_ready && k<taken.count;++k)ui.queueItemNotice(ds::ui::itemOfKey(taken.items[k].key),taken.items[k].count,3.0f);
            }
        }
        map_.actors.enemy_loot_hint = -1;
        frame_state.down &= ~KEY_A;
    }
}
}
