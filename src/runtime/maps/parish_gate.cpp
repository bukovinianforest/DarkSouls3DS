#include "burg_module.h"
#include "runtime/game_runtime.h"
#include "gameplay/progression/parish_gate.h"
#include "gameplay/props/breakable_source_tables.h"

namespace ds::runtime {
using namespace ds::app;
namespace pg = gameplay::parish_gate;
namespace {
int sourceActor(const Actors& a, uint32_t key) {
    for (int i=0; i<a.actor_count; ++i)
        if (a.actors[i].progression_key == key && a.world.valid(a.actors[i].ch)) return i;
    return -1;
}
int sourceDoor(Actors& a, const char* part) {
    for (unsigned i=0; i<a.doors.count(); ++i) {
        const auto h = a.doors.handle(i);
        if (a.world.valid(h) && !std::strcmp(a.world.name(h),part)) return int(i);
    }
    return -1;
}
bool sourceClip(Actors& a, CharHandle h, uint32_t id, bool end=false) {
    const auto ah = a.world.animation(h);
    const int model = a.anim.modelOf(ah), clip = a.anim.findClip(model,id);
    AnimClipInfo info;
    if (!a.anim.clipInfo(model,clip,&info)) return false;
    AnimPlayParams p;
    p.loop = AnimLoop::Once; p.fade = 0;
    p.start_time = end ? info.duration : 0;
    p.speed = end ? 0 : 1;
    a.anim.setForcedLod(ah,0);
    return a.anim.play(ah,clip,p);
}
// The player stands free in front of the lever's handle: 0.9 m and 45 degrees of ObjActParam 1200.
bool atLever(Actors& a, const CharacterController& player, const char* part, DoorAction* use) {
    return player.grounded() && (player.moving() || player.state()==CharacterState::Idle) && a.player_model>=0 &&
        a.doors.action(sourceDoor(a,part),use) && length(player.position()-use->stand)<=.9f &&
        dot(Vec3(-std::sin(player.yaw()),0,-std::cos(player.yaw())),use->facing)>=.70710678f;
}
int soleCollisionPart(const CollisionData& data, const char* name) {
    int part=-1;
    for (unsigned i=0;i<data.part_count;++i)
        if (!std::strcmp(data.parts[i].name,name)) {
            if (part>=0) return -1;
            part=int(i);
        }
    return part;
}
bool inside(const OriginalAiData& data, uint32_t id, Vec3 p) {
    bool value = false;
    return data.contains(id,p,value) && value;
}
}

// Constructor: before player or camera placement. Old maps keep their original static objects.
bool BurgModule::prepareParishGate(GameRuntime& rt) {
    auto& m=session(rt); auto& gate=m.parish_gate;
    gate={};
    const auto& scene=m.scene.data();
    unsigned promoted=0;
    for (uint32_t i=0;i<scene.chunk_count;++i) {
        const auto& c=scene.chunks[i]; const auto& p=scene.parts[c.part];
        if (!c.batch_count && !c.lod1_batch_count) {
            if (!std::strcmp(p.name,"o1200_1000")) promoted |= 1;
            if (!std::strcmp(p.name,"o1201_1000")) promoted |= 2;
        }
    }
    if (!promoted) return true;
    if (promoted != 3) return false;
    const int part=soleCollisionPart(m.coll,"o1201_1000");
    const bool closed=persistentSession(rt).progression.flag(pg::kClosed);
    if (part<0) return false;
    if (m.col_query.broadPhase()==CollisionBroadPhase::Bvh &&
        !m.world.coversVerticalTravel(m.coll_bvh,unsigned(part),pg::kLowestOffset,pg::kHighestOffset)) {
        logf("Parish gate: collision BVH misses the gate stroke");return false;
    }
    if (!m.world.bindVerticalPart(unsigned(part)) ||
        !pg::navPhase(m.navmesh,closed) || !m.world.setVerticalOffset(part,closed ? -pg::kRaisedHeight : 0)) {
        logf("Parish gate: original collision part or NVM faces unavailable"); return false;
    }
    gate.present=true; gate.collision_part=part;
    return true;
}

void BurgModule::resetParishGate(GameRuntime& rt) {
    auto& m=session(rt); auto& g=m.parish_gate; auto& a=m.actors;
    if (!g.present) return;
    const int guard=sourceActor(a,pg::kGuard);
    if (guard>=0 && a.actors[guard].ch==g.guard_using) {
        a.actors[guard].event_controlled=false;
        a.anim.setForcedLod(a.world.animation(g.guard_using),-1);
    }
    if (a.parish_hazard_swing>=0) a.combat.endSwing(a.parish_hazard_swing);
    a.parish_hazard_swing=-1;
    const int part=g.collision_part;
    g={};g.present=true;g.collision_part=part;
    const bool closed=persistentSession(rt).progression.flag(pg::kClosed);
    pg::navPhase(m.navmesh,closed);
    m.world.setVerticalOffset(part,closed ? -pg::kRaisedHeight : 0);
    updateParishGate(rt,0);
}

bool BurgModule::toggleParishGate(GameRuntime& rt,bool guard) {
    auto& m=session(rt); auto& a=m.actors; auto& g=m.parish_gate;
    auto& p=persistentSession(rt).progression;
    const bool closing=!p.flag(pg::kClosed);
    if (g.cooldown>0 || !a.world.valid(g.gate) || !a.world.valid(g.lever)) return false;
    const uint32_t clip=closing ? 2u : 4u;
    if (closing && !a.combat.valid(a.parish_hazard_owner)) {
        a.parish_hazard_owner=a.combat.add(CombatantDesc{.01f,.02f,2},{});
        if (a.parish_hazard_owner<0) { logf("Parish gate: hazard combat slot unavailable");return false; }
        a.combat.setEnabled(a.parish_hazard_owner,false);
    }
    const int gi=sourceActor(a,pg::kGuard);
    const auto* data=a.original_ai.data();
    CharTransform lever;
    if (!a.world.getTransform(g.lever,&lever)) return false;
    const bool qualifies=closing && gi>=0 && a.actors[gi].aliveForGameplay() && data &&
        inside(*data,1012771,actorFeet(&a,gi)) && length(actorFeet(&a,gi)-lever.position)<=3.f;
    if (guard && !qualifies) return false;
    auto next=p;
    if (!next.setFlag(pg::kClosed,closing) || (qualifies && !next.setFlag(pg::kGuardComplete))) return false;
    if (!sourceClip(a,g.lever,1) || !sourceClip(a,g.gate,clip) ||
        !a.anim.setSpeed(a.world.animation(g.gate),0)) return false;
    if (!pg::navPhase(m.navmesh,closing)) return false;
    p=next;g.requested=false;g.clip=clip;g.previous_time=0;
    // Events 11010600 and 11010611 wait 60/200 frames and another 10 frames for ObjAct.
    g.cooldown=(closing ? 70.f : 210.f)/30.f;
    if (qualifies) {
        Vec3 nest; auto& who=a.actors[gi];
        if (data->point(1012201,nest)) who.home=nest;
        const int ai=enemyAiForActor(&a,gi);
        if (ai>=0) {
            a.enemy_ai[ai].object_approach=false;
            a.enemy_ai[ai].controller.reset(who.home);
        }
        g.guard_restored=who.ch; // Move is the rest/Continue branch, never teleport on activation.
    }
    logf("Parish gate action actor=%lu clip=%lu closed=%u guard_complete=%u nav=1013100",
         (unsigned long)(guard?6010:10000),(unsigned long)clip,unsigned(closing),unsigned(qualifies));
    saveProgression(rt,false);
    return true;
}

void BurgModule::updateParishGate(GameRuntime& rt,float dt) {
    auto& m=session(rt); auto& a=m.actors; auto& g=m.parish_gate;
    if (!g.present) return;
    auto& p=persistentSession(rt).progression;
    const bool closed=p.flag(pg::kClosed);
    g.cooldown=std::fmax(0.f,g.cooldown-dt);
    if (!a.world.valid(g.gate) || !a.world.valid(g.lever)) {
        const int grate=sourceDoor(a,"o1201_1000"), lever=sourceDoor(a,"o1200_1000");
        if (grate<0 || lever<0) return; // area admission retries on entry and direct Continue
        g.gate=a.doors.handle(grate);g.lever=a.doors.handle(lever);
        a.doors.claimForEvent(grate);a.doors.claimForEvent(lever);
        if (!sourceClip(a,g.gate,closed?2:1,true) || !sourceClip(a,g.lever,1,true)) {
            a.burg_bindings_ready=false;logf("Parish gate: saved object pose unavailable");return;
        }
        g.clip=0;
    }
    const auto* regions=a.original_ai.data();
    if (!regions) return;
    const int gi=sourceActor(a,pg::kGuard);
    const int guard_ai=gi>=0 ? enemyAiForActor(&a,gi) : -1;
    if (guard_ai>=0) {
        auto& who=a.actors[gi];auto& ai=a.enemy_ai[guard_ai];
        if (p.flag(pg::kGuardComplete) && who.ch!=g.guard_restored && who.aliveForGameplay()) {
            Vec3 nest; CharTransform t;
            if (regions->point(1012201,nest) && a.world.getTransform(who.ch,&t)) {
                who.home=t.position=nest;a.world.setTransform(who.ch,t);a.combat.setPosition(who.combat,nest);
                ai.controller.reset(nest);g.guard_restored=who.ch;
            }
        }
        if (who.ch==g.guard_using) {
            const auto h=a.world.animation(who.ch);
            if (who.dead || who.react>0 || a.anim.finished(h)) {
                who.event_controlled=false;g.guard_using={};a.anim.setForcedLod(h,-1);
            }
        }
        const bool trigger=!p.flag(11010600) && pg::requestGuard(inside(*regions,1012200,playerCharacter(rt).position()),
            closed,p.flag(pg::kGuardComplete),who.dead || p.enemyDefeated(pg::kGuard));
        if (trigger) g.requested=true;
        ai.object_approach=g.requested && !closed && who.aliveForGameplay() && !p.enemyDefeated(pg::kGuard);
        if (ai.object_approach) {
            DoorAction use;
            const int lever=sourceDoor(a,"o1200_1000");
            if (a.doors.action(lever,&use)) {
                ai.object_point=use.stand;
                const Vec3 feet=actorFeet(&a,gi);
                const bool arrived=length(feet-use.stand)<=.9f; // ObjActParam1200.validDist
                if (pg::canUseLever(who.aliveForGameplay(),who.react>0 || who.critical_reserved,
                    arrived,inside(*regions,1012771,feet),closed,g.cooldown>0) &&
                    a.anim.findClip(a.anim.modelOf(a.world.animation(who.ch)),7100)>=0 && toggleParishGate(rt,true)) {
                    CharTransform t;a.world.getTransform(who.ch,&t);
                    t.position=use.stand;quatFromYaw(std::atan2(use.facing.x,use.facing.z),t.rotation);
                    a.world.setTransform(who.ch,t);a.combat.setPosition(who.combat,t.position);
                    who.event_controlled=sourceClip(a,who.ch,7100);
                    if (who.event_controlled) g.guard_using=who.ch;
                }
            }
        }
    }
    const int bi=sourceActor(a,pg::kBoar);
    const int boar_ai=bi>=0 ? enemyAiForActor(&a,bi) : -1;
    if (boar_ai>=0 && a.actors[bi].aliveForGameplay()) {
        const int command=pg::boarCommand(p.flag(pg::kClosed),inside(*regions,1012771,actorFeet(&a,bi)),g.boar_commanded);
        auto& ai=a.enemy_ai[boar_ai];
        if (command==1 || g.boar_commanded || ai.event_request[0]==1) {
            ai.event_request[0]=command;
            regions->point(command==1 ? 1012773 : 1012772,a.actors[bi].home);
        }
        g.boar_commanded=command==1;
    }
    if (!g.clip) {
        if (a.parish_hazard_swing>=0) {
            a.combat.endSwing(a.parish_hazard_swing);a.parish_hazard_swing=-1;
        }
        return;
    }
    const auto ah=a.world.animation(g.gate);
    const int clip=a.anim.clip(ah);
    const auto* model=a.world.modelData(a.world.model(g.gate));
    // The map advances this single clock. Both the render pose and the collidable gate
    // must sample it before the shared animation update or they differ by one frame.
    AnimClipInfo info;
    if (!a.anim.clipInfo(a.anim.modelOf(ah),clip,&info)) return;
    const float t=std::fmin(info.duration,g.previous_time+dt);
    a.anim.seek(ah,t);
    float height;
    if (!model || clip<0 || model->anims[clip].id!=g.clip || !pg::gateHeight(*model,clip,t,height)) {
        logf("Parish gate: moving object lost source pose");a.burg_bindings_ready=false;g.clip=0;return;
    }
    m.world.setVerticalOffset(g.collision_part,height-pg::kRaisedHeight);
    const float start=std::fmax(.5f,g.previous_time),end=std::fmin(t,1.f);
    if (g.clip==2 && end>=start && t>g.previous_time) {
        if (a.parish_hazard_swing<0) a.parish_hazard_swing=a.combat.beginSwing(a.parish_hazard_owner);
        float h0,h1;
        CharTransform transform;
        if (pg::gateHeight(*model,clip,start,h0) && pg::gateHeight(*model,clip,end,h1) &&
            a.world.getTransform(g.gate,&transform)) {
            for (const auto& dummy:pg::kDummies) {
                const Vec3 base=transform.position+dummy;
                const Vec3 from=base+Vec3(0,h0,0),to=base+Vec3(0,h1,0);
                a.combat.sweep(a.parish_hazard_swing,from,from,to,to,.6f);
                // The same stroke breaks props: AtkParam_Npc 5010 atkObj 100.
                if (a.breakables)
                    a.breakables->sweepCapsule(from,from,to,to,.6f,gameplay::breakable_source::atkObjNpc(pg::kCrush.id),BreakSource::Hazard);
            }
        }
    } else if (a.parish_hazard_swing>=0) {
        a.combat.endSwing(a.parish_hazard_swing);a.parish_hazard_swing=-1;
    }
    g.previous_time=t;
    if (t>=info.duration) g.clip=0;
}

void BurgModule::useParishLever(GameRuntime& rt,RuntimeFrame& f) {
    auto& m=session(rt); auto& g=m.parish_gate; auto& a=m.actors; auto& player=playerCharacter(rt);
    g.hint=false;
    DoorAction use;
    if (!g.present || g.cooldown>0 || (uiReady(rt) && (dualScreen(rt).menuOpen() || dualScreen(rt).dialogueActive())) ||
        !a.world.valid(g.lever) || !a.world.valid(g.gate) || !atLever(a,player,"o1200_1000",&use)) return;
    g.hint=true;
    if (!(f.down&KEY_A)) return;
    CharacterController::ActionClip clip;
    if (actionClip(playerView(&a),8000,&clip) &&
        player.startAction(clip,use.stand,std::atan2(-use.facing.x,-use.facing.z)) && toggleParishGate(rt,false)) {
        f.down&=~KEY_A; combatInput(rt).clear();
    }
}

// The gate o1201_1001 and its lever o1200_1001. A map converted before they were live objects keeps the drawn ones.
bool BurgModule::prepareSideGate(GameRuntime& rt) {
    auto& m=session(rt); auto& g=m.side_gate;
    g={};
    const auto& scene=m.scene.data();
    for (uint32_t i=0;i<scene.chunk_count;++i) {
        const auto& c=scene.chunks[i];
        if ((c.batch_count || c.lod1_batch_count) && !std::strcmp(scene.parts[c.part].name,"o1201_1001")) return true;
    }
    const int part=soleCollisionPart(m.coll,"o1201_1001");
    if (part<0) return true;
    if (m.col_query.broadPhase()==CollisionBroadPhase::Bvh &&
        !m.world.coversVerticalTravel(m.coll_bvh,unsigned(part),pg::kLowestOffset,pg::kHighestOffset)) {
        logf("Side gate: collision BVH misses the gate stroke");return false;
    }
    const bool open=persistentSession(rt).progression.flag(pg::kSideOpen);
    if (!m.world.bindVerticalPart(unsigned(part)) || !m.world.setVerticalOffset(part,open ? 0 : -pg::kRaisedHeight)) {
        logf("Side gate: original collision part unavailable");return false;
    }
    g.present=true;g.collision_part=part;
    return true;
}

void BurgModule::resetSideGate(GameRuntime& rt) {
    auto& m=session(rt); auto& g=m.side_gate;
    if (!g.present) return;
    const int part=g.collision_part;
    g={};g.present=true;g.collision_part=part;
    m.world.setVerticalOffset(part,persistentSession(rt).progression.flag(pg::kSideOpen) ? 0 : -pg::kRaisedHeight);
    updateSideGate(rt,0);
}

void BurgModule::updateSideGate(GameRuntime& rt,float dt) {
    auto& m=session(rt); auto& a=m.actors; auto& g=m.side_gate;
    if (!g.present) return;
    const bool open=persistentSession(rt).progression.flag(pg::kSideOpen);
    if (!a.world.valid(g.gate) || !a.world.valid(g.lever)) {
        const int grate=sourceDoor(a,"o1201_1001"),lever=sourceDoor(a,"o1200_1001");
        if (grate<0 || lever<0) return; // area admission retries on entry and direct Continue
        g.gate=a.doors.handle(grate);g.lever=a.doors.handle(lever);
        a.doors.claimForEvent(grate);a.doors.claimForEvent(lever);
        if (!sourceClip(a,g.gate,open ? pg::kSideRaise : pg::kSideDown,true) || (open && !sourceClip(a,g.lever,1,true))) {
            logf("Side gate: saved object pose unavailable");g.present=false;return;
        }
        g.moving=false;
    }
    if (!g.moving) return;
    const auto ah=a.world.animation(g.gate);
    const int clip=a.anim.clip(ah);
    const auto* model=a.world.modelData(a.world.model(g.gate));
    AnimClipInfo info; float height;
    if (!a.anim.clipInfo(a.anim.modelOf(ah),clip,&info)) return;
    g.time=std::fmin(info.duration,g.time+dt);  // the drawn pose and the solid part share this clock
    a.anim.seek(ah,g.time);
    if (!model || !pg::gateHeight(*model,clip,g.time,height)) {
        logf("Side gate: moving object lost source pose");g.moving=false;height=pg::kRaisedHeight;
    }
    m.world.setVerticalOffset(g.collision_part,height-pg::kRaisedHeight);
    if (g.time>=info.duration) g.moving=false;
}

void BurgModule::useSideLever(GameRuntime& rt,RuntimeFrame& f) {
    auto& m=session(rt); auto& g=m.side_gate; auto& a=m.actors; auto& player=playerCharacter(rt);
    auto& p=persistentSession(rt).progression;
    g.hint=false;
    DoorAction use;
    if (!g.present || g.moving || p.flag(pg::kSideOpen) || m.parish_gate.hint ||
        (uiReady(rt) && (dualScreen(rt).menuOpen() || dualScreen(rt).dialogueActive())) ||
        !a.world.valid(g.lever) || !a.world.valid(g.gate) || !atLever(a,player,"o1200_1001",&use)) return;
    g.hint=true;
    if (!(f.down&KEY_A)) return;
    auto next=p;
    CharacterController::ActionClip clip;
    if (!next.setFlag(pg::kSideOpen) || !actionClip(playerView(&a),8000,&clip) ||
        !player.startAction(clip,use.stand,std::atan2(-use.facing.x,-use.facing.z)) || !sourceClip(a,g.lever,1) ||
        !sourceClip(a,g.gate,pg::kSideRaise) || !a.anim.setSpeed(a.world.animation(g.gate),0)) return;
    p=next;g.moving=true;g.time=0;g.hint=false;
    f.down&=~KEY_A;combatInput(rt).clear();
    logf("Side gate: lever 1011120 pulled, gate 1011121 clip=%lu",(unsigned long)pg::kSideRaise);
    saveProgression(rt,false);
}
} // namespace ds::runtime
