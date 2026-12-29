#include "actor_integration.h"
#include "people_actions.h"
#include "source_boss.h"
#include "app/app_platform.h"
#include <malloc.h>
namespace ds::runtime {
using namespace ds::app;

bool playHollowLocomotion(Actors* A, Actor& a, uint32_t id) {
    const CharacterData& cd = A->models[a.model].data;
    const uint32_t selected=actorAnimationId(a,cd,id);
    const int clip = animationIndex(cd, selected);
    const AnimHandle h = A->world.animation(a.ch);
    const int idle=animationIndex(cd,actorAnimationId(a,cd,0));
    const bool result=playActorLocomotion(A->anim,h,clip,idle,0.18f);
    const int n=enemyAiForActor(A,int(&a-A->actors));
    const auto* ai=n>=0?&A->enemy_ai[n]:nullptr;
    bool report=false;
    if(!result) {
        bool seen=false;
        for(unsigned i=0;i<a.missing_locomotion_count;++i)seen|=a.missing_locomotion[i]==selected;
        if(!seen && a.missing_locomotion_count<8) {
            a.missing_locomotion[a.missing_locomotion_count++]=selected;report=true;
        }
    } else if(a.locomotion_clip!=selected && a.locomotion_reports<8) {
        ++a.locomotion_reports;report=true;
    }
    if(report)logf("NPC locomotion entity=%ld source_entity=%ld part=%s model=%s requested=%lu selected=%lu move=%u run=%u AI=%s goal=%lu playback=%u fallback=%s",
        long(a.progression_key),long(a.entity_id),A->world.name(a.ch),A->models[a.model].name,
        (unsigned long)id,(unsigned long)selected,unsigned(ai&&ai->output.move),unsigned(ai&&ai->output.run),
        ai?hollowAiStateName(ai->output.state):"unbound",(unsigned long)(ai?ai->controller.sourceGoal():0),
        unsigned(result),result?"none":idle>=0 && A->anim.clip(h)==idle && A->anim.state(h)==AnimState::Playing?
            "stationary-source-idle":"stationary-stop");
    if(result)a.locomotion_clip=selected;
    return result;
}

// The walk, strafe or run clip for a step along `way`, and how far that clip carries it in dt.
static bool stepLocomotion(Actors* A,Actor& a,const HollowAiOutput& output,Vec3 way,float dt,float* distance) {
    // Seven kinds (c3090, c3210, c3320, c3520, c4170-c4172) have no run clip, though their scripts order a run: they walk.
    const CharacterData& data=A->models[a.model].data;
    const bool run=output.run && animationIndex(data,actorAnimationId(a,data,500))>=0;
    uint32_t locomotion=run?500u:200u;
    if(output.face_target && !run) {
        CharTransform faced;A->world.getTransform(a.ch,&faced);
        const float yaw=2*std::atan2(faced.rotation[1],faced.rotation[3]);
        const float front=way.x*std::sin(yaw)+way.z*std::cos(yaw);
        const float side=way.x*std::cos(yaw)-way.z*std::sin(yaw);
        locomotion=std::fabs(side)>std::fabs(front)?(side>0?202u:203u):front<0?201u:200u;
    }
    const auto h=A->world.animation(a.ch);
    return playHollowLocomotion(A,a,locomotion) &&
           actorLocomotionDistance(data,A->anim.clip(h),A->anim.time(h),dt*A->anim.speed(h),distance);
}

// NpcThinkParam.disablePathMove: to the place itself, not along the mesh. The Mosquito, the wisps and the butterflies
// hang in the air with no mesh under them. The ghosts and the drakes have it too, but keep to the mesh they are on.
static bool fliesStraight(const Actor& a) {
    if(!(map_encounter::flags(a.progression_key)&dsf::kEncounterFlies) || (a.nature&gameplay::weapon_versus::Ghost))return false;
    const auto* npc=sourceNpcVariant(a.progression_key);
    return npc && npc->npc/1000!=352;
}

static void flyStraight(Actors* A,Actor& a,const HollowAiOutput& output,Vec3 goal,const WorldCollision& world,float dt,CharTransform* at) {
    constexpr float kBody=1.1f,kRadius=.4f,kArrive=.3f;   // NpcParam 309000: hitYOffset, hitRadius
    const Vec3 way=goal-at->position;const float left=length(way);float step=0;
    if(left<=kArrive || !stepLocomotion(A,a,output,way,dt,&step)){playIdle(A,a,.18f);return;}
    step=std::fmin(step,left);
    const Vec3 body=at->position+Vec3(0,kBody,0);
    uint32_t wall=~0u;
    // Along a wall or a floor when the way itself is closed.
    const Vec3 ways[]={way*(1/left),Vec3(way.x,0,way.z),Vec3(0,way.y,0)};
    for(const Vec3& to:ways) {
        const float size=length(to);
        if(size<.05f || world.blocked(body,to*(1/size),step+kRadius,&wall))continue;
        at->position+=to*(std::fmin(step,size)/size);
        A->world.setPosition(a.ch,at->position);
        break;
    }
    if(!output.face_target)A->world.setYaw(a.ch,std::atan2(way.x,way.z));
}

namespace {
// The roster enemy's own NpcParam body for path following and body contacts; the hand-written maps keep
// their reviewed .36 x 1.7 m, Firelink's skeletons excepted.
const burg_encounter::Npc* navigationBody(const Actor& a) {
    const SourceRows& rows=sourceRows(a);
    if(rows.roster)return rows.encounter;
    return map_encounter::active()?nullptr:firelink_encounter::byKey(a.progression_key);
}
// Alluring Skull (Bullet 121, SpEffect 3130, stateInfo 176): the native lure is a sound of type 9 that everybody without
// fakeTargetIgnoreUndead takes for a target (0x6264A0, 0x61A720). Port approximation: whoever is that near runs to the
// walkable point nearest the lure (within kLureReach; a lure on an obstacle such as a burning corpse lies in a navmesh
// hole), stops within kLureArrive and does not attack. On the hand-written maps only the Parish boar does, inside its own
// perception range.
constexpr float kLureArrive = 1.0f, kLureReach = 3.0f;
float lureReach(const Actor& a, float perception) {
    if (!map_encounter::active()) return a.progression_key == parish_gate::kBoar ? perception : 0;
    const auto* source = a.can_attack && !a.interaction_only && !a.ally() ? sourceNpcVariant(a.progression_key) : nullptr;
    return source && lured(source->npc) ? hearing_source::kTypes[kSkullNoise].range : 0;
}
// Times one call into the Lua AI and notes whether it ran a full collection.
struct LuaCallProbe {
    AiFrameProbe& probe;
    const OriginalAi& lua;
    long entity;
    size_t before;
    uint32_t collections;
    uint64_t started;
    LuaCallProbe(AiFrameProbe& p, const OriginalAi& ai, long id)
        : probe(p), lua(ai), entity(id), before(ai.memoryBytes()), collections(ai.collections()),
          started(svcGetSystemTick()) {}
    ~LuaCallProbe() {
        const uint64_t spent = svcGetSystemTick() - started;
        const size_t after = lua.memoryBytes();
        probe.lua += spent;
        if (spent > probe.lua_slowest) {
            probe.lua_slowest = spent;
            probe.lua_slowest_entity = entity;
        }
        if (lua.collections() != collections) {
            ++probe.collecting_calls;
            probe.collecting += spent;
            if (after < before) probe.freed_kb += uint32_t((before - after) >> 10);
            probe.live_kb = uint32_t(after >> 10);
        }
    }
};
}  // namespace

void updateAiGarbageBudget(Actors* A, uint32_t frame, size_t max_bytes) {
    // Half of the normal heap above a 1.5 MiB reserve, at most max_bytes. Garbage lies scattered between live blocks:
    // with 1 MiB left a model of 88 KB found no whole piece (the Burg's roof, 2026-12-22). Sampled every 30 frames
    // (mallinfo walks the free lists); at most half the room above the reserve can turn into
    // garbage before the next sample lowers the budget.
    if (frame % 30) return;
    constexpr size_t kReserve = 3u << 19;
    const size_t capacity = envGetHeapSize(), used = size_t(mallinfo().uordblks);
    const size_t room = capacity > used + kReserve ? (capacity - used - kReserve) / 2 : 0;
    A->original_ai.setGarbageBudget(room < max_bytes ? room : max_bytes);
}

void logSlowAiFrame(Actors* A, uint32_t frame, float total_ms) {
    constexpr float kSlowMs = 40.0f;
    constexpr uint32_t kMaxLines = 256;
    AiFrameProbe& p = A->ai_probe;
    if (total_ms < kSlowMs || p.logged >= kMaxLines) return;
    ++p.logged;
    const auto ms = [](uint64_t t) { return float(double(t) / (double(SYSCLOCK_ARM11) / 1000.0)); };
    const float loop = ms(p.navigation_start - p.start), nav = ms(p.movement_start - p.navigation_start),
                move = ms(p.end - p.movement_start);
    logf("AI slow frame: frame=%lu total=%.1f decide=%.1f lua=%.1f lua_slowest=%.1f entity=%ld gc_calls=%lu gc_call_ms=%.1f "
         "gc_freed_kb=%lu lua_kb=%lu nav=%.1f move=%.1f attacks=%.1f",
         (unsigned long)frame, total_ms, loop, ms(p.lua), ms(p.lua_slowest), p.lua_slowest_entity,
         (unsigned long)p.collecting_calls, ms(p.collecting), (unsigned long)p.freed_kb, (unsigned long)p.live_kb, nav, move,
         total_ms - loop - nav - move);
}

// Source behaviour (KB gameplay_semantics 15, STATIC_VERIFIED from m10_01_00_00 EMEVD): a DSR
// character acts only while in backread, and scripts force exceptions (Hellkite: default backread
// and an AlwaysUpdate rate). Its activation rule and radius are not recovered (KB 16, HYPOTHESIS:
// navmesh rooms 80/90 m). Here a quiet enemy farther than ai_backread_m + kBackreadHysteresis from
// the player parks: no perception, Lua, navigation or movement, so its AI clocks stop; instance,
// pose clock and state stay. It resumes inside ai_backread_m. Busy enemies (residencyPinned:
// combat, attack, reaction, shot, event) never park. Bosses do not use this loop.
static constexpr float kBackreadHysteresis = 15.0f;
// On a roster map a quiet enemy also parks while its placement room is not displayed (it cannot see the player
// from there), except this close. The hand-written maps keep the distance rule alone.
static constexpr float kHiddenRoomNear = 10.0f;
static bool aiParked(Actors* A, int i, const Vec3& feet, const Vec3& player) {
    Actor& a = A->actors[i];
    const float in = A->ai_backread_m;
    if (in <= 0.0f) return a.ai_parked = false;
    const Vec3 d = feet - player;
    const float d2 = d.x * d.x + d.y * d.y + d.z * d.z, out = in + kBackreadHysteresis;
    if (map_encounter::active() && d2 > kHiddenRoomNear * kHiddenRoomNear && !a.roams && !actorActive(A, i))
        return a.ai_parked = true;
    if (a.ai_parked) {
        if (d2 < in * in) a.ai_parked = false;
    } else if (d2 > out * out && !residencyPinned(A, i)) a.ai_parked = true;
    return a.ai_parked;
}

// An enemy or a person that waits in its place behind walls is not drawn: a character costs the console as much as a
// street. The collision alone would also hide one behind a fence or a barred window, so outside a boss fight this needs
// the map's sight mask (the walls nobody sees through); without the mask only a fight hides them, by any wall.
// Can the camera see this ball, now or within the few frames until its next look? A quick turn is about 5 degrees a
// frame, so the picture counts as 25 degrees (sine .42) wider on every side.
static bool nearView(const Frustum& view, const Vec3& eye, const Vec3& middle, float radius) {
    const float margin = radius + .42f * length(middle - eye);
    for (int side = 2; side < 6; ++side) {
        const float* p = view.p[side];
        if (p[0] * middle.x + p[1] * middle.y + p[2] * middle.z + p[3] < -margin) return false;
    }
    return true;
}
static void updateWalled(Actors* A, uint32_t frame, const CollisionQuery& collision, const WorldCollision& world) {
    if (!map_encounter::active()) return;
    const bool mask = A->sight && A->sight->ready();
    bool fight = false;
    for (int i = 0; i < A->boss_count; ++i) fight |= A->bosses[i].bar >= 0 && !A->bosses[i].dead;
    const Vec3 eye = A->view_eye;
    const auto hidden = [&](const Vec3& point, uint32_t* wall) {
        if (mask) return A->sight->between(collision, eye, point, wall);
        const Vec3 ray = point - eye;
        const float len = length(ray);
        SurfaceHit hit;
        return len > .05f && world.raycast(eye, ray * (1.0f / len), len, &hit);
    };
    for (int i = 0; i < A->actor_count; ++i) {
        Actor& a = A->actors[i];
        // One that is hidden is looked for twice as often: it has to be there when the camera comes round the corner.
        const bool due = (frame + uint32_t(i)) % (a.walled ? 4u : 8u) == 0u;
        if (!due && !a.walled) continue;  // drawn, and stays so until its turn
        const Vec3 feet = actorFeet(A, i);
        const bool waits = (fight || mask) && !a.roams && length(feet - eye) < 45.f &&
                           nearView(A->view_frustum, eye, feet + Vec3(0, 1, 0), 3.f) && actorActive(A, i);
        if (waits && due) {
            const auto* encounter = sourceRows(a).encounter;
            const float height = encounter ? encounter->height : 1.8f;
            const Vec3 middle = feet + Vec3(0, height * .6f, 0), way = middle - eye;
            const float flat = std::sqrt(way.x * way.x + way.z * way.z), wide = std::fmax(.6f, height * .35f);
            const Vec3 side = flat > .1f ? Vec3(-way.z / flat, 0, way.x / flat) * wide : Vec3(wide, 0, 0);
            a.walled = true;
            for (const Vec3& point : {middle, middle + Vec3(0, height * .5f, 0), middle + side, middle - side, middle - Vec3(0, height * .5f, 0)})
                if (!hidden(point, &a.wall)) {a.walled = false; break;}
        }
        if (!waits) a.walled = false;
        A->world.setOccluded(a.ch, a.walled);
    }
}

void updateHollowAi(Actors* A, const CharacterController& player, float dt, uint32_t frame, NavMesh& navmesh,
                    NavQuery& nav_query, const CollisionQuery& collision, const WorldCollision& world,bool player_using_item) {
    {
        const uint32_t logged = A->ai_probe.logged;
        A->ai_probe = AiFrameProbe();
        A->ai_probe.logged = logged;
        A->ai_probe.start = A->ai_probe.navigation_start = A->ai_probe.movement_start = A->ai_probe.end = svcGetSystemTick();
    }
    if (!A->enemy_ai_count || !navmesh.valid() || !nav_query.maxNodes() || !collision.valid()) return;
    const Vec3 host = player.position();
    updateWalled(A, frame, collision, world);
    const auto* lure = A->projectiles.newestLure();
    NavPoint lure_point;
    if (lure) {
        NavFilter filter;filter.allow_ladder=filter.allow_drop=filter.allow_unknown=false;
        if (!navmesh.nearestPoly(lure->position, kLureReach, filter, &lure_point)) lure = nullptr;
    }
    const bool listening = map_encounter::active();
    if (listening) {
        const bool plays = A->player_model >= 0 && A->player_anim >= 0 && player.health() > 0;
        A->player_unseen=std::fmax(0.f,A->player_unseen-dt);
        A->noise.update(plays ? playerView(A).anims[A->player_anim].id : UINT32_MAX, A->player_time, host, player.combatSettings().noise, dt);
    }
    // Aural Decoy: a sound where it struck, for as long as it lies there.
    PlayerNoise decoy;
    if (const auto* struck = listening ? A->projectiles.newestLure(true) : nullptr)
        decoy.position = struck->position, decoy.range = hearing_source::kTypes[kDecoyNoise].range, decoy.life = hearing_source::kTypes[kDecoyNoise].life;
    const float tau = 6.2831853f;
    bool wants_path[kMaxEnemyAi] = {}, flies[kMaxEnemyAi] = {};
    Vec3 goals[kMaxEnemyAi], foes[kMaxEnemyAi];  // foes: where the one it fights stands
    CharTransform transforms[kMaxEnemyAi];
    bool have_transform[kMaxEnemyAi] = {};
    // Where the living stand, once for all: those who fight count the ones near them.
    float living_x[kMaxEnemyAi], living_y[kMaxEnemyAi], living_z[kMaxEnemyAi];
    int16_t living_who[kMaxEnemyAi];
    HollowNeighbours living{living_x, living_y, living_z, living_who, 0};
    for (int n = 0; n < A->enemy_ai_count; ++n) {
        const int i = A->enemy_ai[n].actor;
        if (i < 0 || i >= A->actor_count || !A->actors[i].aliveForGameplay()) continue;
        const Vec3 feet = actorFeet(A, i);
        living_x[living.count] = feet.x;living_y[living.count] = feet.y;living_z[living.count] = feet.z;
        living_who[living.count++] = int16_t(n);
    }
    const Foe player_foe = foeOf(A, kPlayerHome, player, player_using_item);  // whom nearly everybody watches
    bool under_player = false, under_player_valid = false;  // the navmesh there: the same for everybody who fights it
    uint32_t under_player_flags = 0;

    // Perception is staggered by actor index; FSM/combat clocks still advance on every fixed step.
    for (int n = 0; n < A->enemy_ai_count; n++) {
        EnemyAiRuntime& ai = A->enemy_ai[n];
        if (ai.actor < 0 || ai.actor >= A->actor_count) continue;
        Actor& a = A->actors[ai.actor];
        updateStance(A,a);
        if(a.critical_reserved || ai.fall.active) {ai.source_ai.advance(dt);continue;}
        if(a.parried_clip) {
            const auto h=A->world.animation(a.ch);const int clip=A->anim.clip(h);
            if(a.aliveForGameplay() && a.react>0 && clip>=0 && A->models[a.model].data.anims[clip].id==a.parried_clip) {
                ai.source_ai.advance(dt);continue;
            }
            a.parried_clip=0;
        }
        if(a.event_controlled) {ai.output.attack_clip=0;ai.output.may_attack=false;}   // its last order ends where a script takes it
        if (!a.visit_enabled || a.dormant || a.event_controlled || a.interaction_only) continue;
        const SourceRows& rows=sourceRows(a);
        bool poise_hold=a.react>0;
        if(rows.humanoid) {
            const auto handle=A->world.animation(a.ch);const int clip=A->anim.clip(handle);
            poise_hold=clip>=0 && sourceActionFlag(A->models[a.model].data,unsigned(clip),A->anim.time(handle),71);
        }
        if(const auto* source=rows.poise)
            a.poise.update(dt,source->profile.poise,
                combat_source::kPoiseRecoverySeconds*(1+source->profile.poise_recovery),poise_hold);
        const CharTransform* stands=A->world.transform(a.ch);
        if (!stands || aiParked(A, ai.actor, stands->position, host)) continue;
        transforms[n] = *stands;
        if (a.stances && (frame + uint32_t(ai.actor * 3)) % 5u == 0u) updateWetStance(A, a, stands->position, collision);
        Foe other_foe;
        if (ai.quarrel.foe != kPlayerHome) other_foe = foeOf(A, ai.quarrel.foe, player, player_using_item);
        const Foe& foe = ai.quarrel.foe != kPlayerHome ? other_foe : player_foe;
        const Vec3 p = foes[n] = foe.feet;
        have_transform[n] = true;
        CharTransform& transform = transforms[n];
        if (ai.start_failure_cached) {
            const Vec3 d = transform.position - ai.start_failure_pos;
            if (d.x * d.x + d.y * d.y + d.z * d.z > 0.04f || ai.path_revision != navmesh.revision())
                ai.start_failure_cached = false;
        }
        const float dx = p.x - transform.position.x, dz = p.z - transform.position.z;
        const float distance2 = dx * dx + dz * dz;
        const float turned[2]={transform.rotation[1],transform.rotation[3]};
        if(std::memcmp(ai.yaw_of,turned,sizeof(turned))) { // most stand as they did
            std::memcpy(ai.yaw_of,turned,sizeof(turned));
            ai.yaw = 2.0f * std::atan2(turned[0], turned[1]);
        }
        const float yaw = ai.yaw;
        const HollowAiSettings& perception=ai.controller.settings();
        const auto angle=[&]{return std::fabs(std::remainder(std::atan2(dx,dz)-yaw,tau));};
        const float sight_angle=perception.field_of_view_degrees*0.5f*float(M_PI)/180.0f;
        // LOS is a geometric fact independent of the perception cone. The FSM
        // applies FOV for acquisition; committed source combos also need real
        // wall visibility after their root motion has passed the player.
        const auto* source_variant=rows.variant;
        const bool crossbow=source_variant && (source_variant->goal==255002 || source_variant->goal==255006);
        const bool source_eye_cone=crossbow || (source_variant && (source_variant->goal==254002 || rows.roster));
        if(source_eye_cone && !rows.think_known && A->original_ai.data()) {
            a.rows.think=A->original_ai.data()->think(source_variant->think);a.rows.think_known=true;
        }
        const auto* source_think=source_eye_cone?rows.think:nullptr;
        const auto vertical_angle=[&]{return std::atan2(std::fabs(p.y-transform.position.y),std::sqrt(distance2));};
        const bool unseen = foe.id==kPlayerHome && A->player_unseen>0;
        // Hidden Body, Chameleon and the Ring of Fog shorten every enemy's sight of the player.
        const float player_sight=foe.id==kPlayerHome?player.combatSettings().sight:1.f;
        const float sees=sightRange(perception.detection_range,source_think?source_think->sense[4]:0.f,player_sight,
                                    std::fmax(perception.source_body_radius,0.f)+foe.radius);
        const bool candidate = foe.alive && !unseen && distance2 <= sees*sees &&
                               std::fabs(p.y - transform.position.y) <= perception.vertical_range &&
                               (!source_eye_cone || (source_think && source_think->sense[2]>0 &&
                                vertical_angle()<=source_think->sense[2]*.5f*float(M_PI)/180.f));
        if (!candidate) ai.los_cached = false;
        else if ((frame + uint32_t(ai.actor * 3)) % 5u == 0u) {
            const auto* encounter=rows.encounter;
            const float eye=encounter ? std::fmin(1.2f,encounter->height*.8f) : 1.2f;
            const Vec3 from = transform.position + Vec3(0, eye + a.sunk, 0), to = p + Vec3(0, 1.2f, 0);
            const Vec3 ray = to - from;
            const float len = length(ray);
            ai.los_cached = len <= 0.05f || !world.blocked(from, ray * (1.0f / len), len, &ai.sight_wall);
        }

        HollowAiInput input;
        input.neighbours = &living;input.self = n;
        input.feet = transform.position;
        input.yaw = yaw;
        input.player = p;
        // GOAL_COMMON_NonBattleAct: a route goes before the nest. Its next point waits until this one is reached.
        input.on_route = ai.route && !a.helper;
        if(input.on_route) {
            const auto state=ai.controller.state();const Vec3 point=ai.routePoint(),asked=ai.path_request-point;
            const float near=ai.controller.settings().home_radius;
            const auto at=[&](const Vec3& p){const Vec3 d=transform.position-p;return d.x*d.x+d.z*d.z<=near*near;};
            // A point beside the floor is reached where the way to it ends.
            if((state==HollowAiState::Idle && at(point)) ||
               (state==HollowAiState::ReturnHome && ai.path_revision && dot(asked,asked)<.01f && at(ai.path_goal)))
                ai.routeNext(uint32_t(frame)*2654435761u+uint32_t(n));
        }
        input.home = a.helper ? host : ai.route ? ai.routePoint() : ai.nest_set ? ai.nest : a.home;
        if (a.helper) {
            input.escort = true;input.no_target = ai.quarrel.foe == kNoFoe;
            input.host = host;input.host_radius = player.settings().radius;input.host_health_ratio = player.health()/player.maxHealth();
        }
        input.event_request = ai.event_request;
        input.stances=a.stances;input.stance_count=a.stance_count;input.stance=a.stance;
        input.dt = dt;
        input.line_of_sight = ai.los_cached;
        input.player_alive = foe.alive;
        const float rise=p.y-transform.position.y,smells=rows.nose>0?rows.nose+std::fmax(perception.source_body_radius,0.f)+foe.radius:0;
        input.smelled = smells>0 && foe.alive && !unseen && distance2+rise*rise<smells*smells;
        // One under Undead Rapport follows nobody: without a foe it goes back to where it belongs.
        if (a.charm > 0 && foe.id == kNoFoe) input.player_alive = false;
        if(player_sight<1)input.sight_range=sees;
        input.staggered = a.react > 0.0f && !ai.guard_reacting;
        input.evasion_failed=ai.evasion_failed_pending;ai.evasion_failed_pending=false;
        input.attack_active = A->npc_attacks.phase(ai.actor) == NpcAttackPhase::Attacking;
        // Adapt the existing group's actual capacity to source Attack/Torimaki roles. This
        // does not grant a slot; NpcAttackGroup retains final concurrency/cooldown checks.
        input.attack_role=input.attack_active||ai.quarrel.foe!=kPlayerHome||A->npc_attacks.attackers()<A->npc_attacks.settings().max_attackers?0:1;
        input.recovering = A->npc_attacks.phase(ai.actor) == NpcAttackPhase::Cooldown;
        input.dead = a.dead;
        input.blocked_attack=ai.blocked_attack_pending;ai.blocked_attack_pending=false;
        input.navigation_failed=ai.navigation_failed_pending;ai.navigation_failed_pending=false;
        input.combat_events=ai.combat_events_pending;ai.combat_events_pending=0;
        input.damage_events_valid=true;
        if(input.combat_events)
            logf("AI combat observation entity=%ld queued_source_mask=0x%lx frame=%lu",(long)a.progression_key,
                 (unsigned long)input.combat_events,(unsigned long)frame);
        input.player_guarding=foe.guarding;
        input.player_attacking=foe.attacking;
        input.player_attack_serial=foe.serial;input.player_using_item=foe.using_item;
        input.player_yaw=foe.yaw;
        input.player_health_ratio=foe.health;
        input.player_radius=foe.radius;
        if(rows.humanoid)input.self_radius=ai.controller.settings().source_body_radius;
        ai.source_world.nav=&navmesh;ai.source_world.feet=input.feet;ai.source_world.player=p;
        ai.source_world.yaw=yaw;ai.source_world.player_yaw=foe.yaw;
        ai.source_world.actors=A;ai.source_world.self=ai.actor;
        input.source_world=&ai.source_world;input.source_query=AiWorld::query;
        input.target_effects={foe.effects,foe.effect_count};
        // Read source NVM attributes at the same staggered cadence as perception. This is a
        // bounded spatial lookup, never another A* job or a change to the walk-only filter.
        if((frame+uint32_t(ai.actor*3))%5u==0u) {
            NavFilter filter;filter.allow_ladder=filter.allow_drop=filter.allow_unknown=false;
            const Vec3 positions[2]={transform.position,p};
            for(int k=0;k<2;++k) {
                const bool shared=k==1 && foe.id==kPlayerHome;
                if(k==0) { // nothing to look for while it stands on the same mesh
                    if(ai.source_nav_revision==navmesh.revision() && ai.source_nav_at.x==positions[0].x &&
                       ai.source_nav_at.y==positions[0].y && ai.source_nav_at.z==positions[0].z)continue;
                    ai.source_nav_revision=navmesh.revision();ai.source_nav_at=positions[0];
                }
                if(!shared || !under_player) {
                    NavLocateResult located;
                    ai.source_nav_valid[k]=locateOnNavmesh(navmesh,positions[k],1,1.5f,0.1f,filter,&located)!=NavLocate::None;
                    ai.source_nav_flags[k]=ai.source_nav_valid[k]?navmesh.flags(located.point.poly):0;
                    if(shared)under_player=true,under_player_valid=ai.source_nav_valid[k],under_player_flags=ai.source_nav_flags[k];
                }
                else ai.source_nav_valid[k]=under_player_valid,ai.source_nav_flags[k]=under_player_flags;
            }
        }
        for(int k=0;k<2;++k){input.nav_valid[k]=ai.source_nav_valid[k];input.nav_flags[k]=ai.source_nav_flags[k];}
        const auto reaction_handle=A->world.animation(a.ch);const int reaction_clip=A->anim.clip(reaction_handle);
        if(reaction_clip>=0 && uint32_t(reaction_clip)<A->models[a.model].data.anim_count)
            input.animation=A->models[a.model].data.anims[reaction_clip].id;
        if(reaction_clip>=0) {
            const auto& cd=A->models[a.model].data;const float t=A->anim.time(reaction_handle);
            input.source_combo=input.attack_active && sourceActionFlag(cd,unsigned(reaction_clip),t,23);
            input.source_move_cancel=sourceActionFlag(cd,unsigned(reaction_clip),t,78);
        }
        if(ai.guard_reacting && (a.react<=0 || (reaction_clip>=0 &&
            sourceActionFlag(A->models[a.model].data,unsigned(reaction_clip),A->anim.time(reaction_handle),4)))) {
            ai.guard_reacting=false;a.react=0;input.staggered=false;
        }
        input.attack_hit=ai.attack_hit_pending;ai.attack_hit_pending=false;
        if(ai.action.running()) {
            if(a.dead || a.react>0 || !input.player_alive)ai.action.cancel();
            else {
                bool blocked=a.talisman>0;
                if(const auto* data=A->original_ai.data())if(const auto* binding=data->binding(uint32_t(a.entity_id)))
                    for(const auto effect:binding->effects)if(effect==int(npc_action_source::kHealBlockedEffect))blocked=true;
                const auto command=ai.action.sample(input.animation,A->anim.time(reaction_handle),
                    A->anim.finished(reaction_handle),blocked,dt);
                if(command.effect) {
                    const float before=a.health;
                    a.health=std::fmin(rows.hp,a.health+rows.hp*command.heal_fraction);
                    logf("AI effect entity=%ld clip=%lu effect=%lu HP=%.3f->%.3f time=%.3f",(long)a.progression_key,
                         (unsigned long)input.animation,(unsigned long)command.effect,before,a.health,A->anim.time(reaction_handle));
                }
                if(command.clip) {
                    const auto& data=A->models[a.model].data;
                    AnimPlayParams motion;motion.loop=AnimLoop::Once;motion.fade=ai.action.blend();
                    if(!A->anim.play(reaction_handle,animationIndex(data,command.clip),motion))ai.action.cancel();
                    ai.root_prev_time=0;
                    logf("AI action entity=%ld phase=%lu blocked=%d",(long)a.progression_key,(unsigned long)command.clip,int(blocked));
                }
                if(ai.action.result()!=NpcActionResult::Running)
                    logf("AI action entity=%ld result=%s",(long)a.progression_key,
                         ai.action.result()==NpcActionResult::Completed?"completed":"failed");
            }
        }
        if(ai.equipment.running()) {
            if(a.dead || a.react>0 || !input.player_alive)ai.equipment.cancel();
            else {
                const auto before=ai.equipment.mode();
                const uint32_t next=ai.equipment.sample(input.animation,A->anim.time(reaction_handle),A->anim.finished(reaction_handle),dt);
                if(before!=ai.equipment.mode())
                    logf("humanoid equipment commit entity=%ld mode=%u source_exit=%s frame=%lu",long(a.progression_key),unsigned(ai.equipment.mode()),
                         before==HumanoidWeaponMode::OneHand?"199":"188",(unsigned long)frame);
                if(next) {
                    AnimPlayParams motion;motion.loop=AnimLoop::Once;motion.fade=.05f;
                    if(!A->anim.play(reaction_handle,animationIndex(A->models[a.model].data,next),motion))ai.equipment.cancel();
                    ai.root_prev_time=0;
                    logf("humanoid equipment phase entity=%ld clip=%lu mode=%u",long(a.progression_key),(unsigned long)next,unsigned(ai.equipment.mode()));
                }
            }
        }
        updatePersonAction(A,ai,player,collision,!a.dead && a.react<=0 && input.player_alive,dt);
        input.humanoid_weapon_mode=ai.equipment.mode();
        input.weapon_slot=ai.weapon_slot;
        if(ai.variant_action.running()) {
            if(a.dead || a.react>0 || !input.player_alive)ai.variant_action.cancel();
            else if(ai.variant_action.sample(input.animation,A->anim.time(reaction_handle),A->anim.finished(reaction_handle),dt)) {
                if(!syncNpcVariant(A,ai)) {
                    ai.variant_action.cancel();a.can_attack=false;A->combat.setEnabled(a.combat,false);
                } else logf("source weapon commit part=%s clip=%lu effect=%lu offset=%lu ranged=%u time=%.9f",
                    A->models[a.model].data.instances[a.instance].name,(unsigned long)input.animation,
                    (unsigned long)ai.variant_action.effect(),(unsigned long)a.variant_offset,unsigned(a.ranged),A->anim.time(reaction_handle));
            }
        }
        input.action_available=ai.action.ready() || ai.equipment.ready();
        input.action_finished=ai.action.result()==NpcActionResult::Completed;
        input.action_failed=ai.action.result()==NpcActionResult::Failed;
        if(ai.equipment.ready()) {
            input.action_finished=ai.equipment.result()==HumanoidEquipment::Result::Completed;
            input.action_failed=ai.equipment.result()==HumanoidEquipment::Result::Failed;
            if(ai.person_acted) {
                input.action_finished=ai.person_action.result()==HumanoidAction::Result::Completed;
                input.action_failed=ai.person_action.result()==HumanoidAction::Result::Failed;
            }
        }
        if(ai.variant_action.ready()) {
            input.action_available=input.variant_action_available=true;
            input.variant_effect=ai.variant_action.effect();
            input.action_finished=ai.variant_action.result()==NpcVariantAction::Result::Completed;
            input.action_failed=ai.variant_action.result()==NpcVariantAction::Result::Failed;
        }
        if(ai.action_rejected_pending) {input.action_failed=true;input.action_finished=false;ai.action_rejected_pending=false;}
        input.health_ratio=a.health/rows.hp;
        if(ai.source_ai.awaitingAction()) {
            bool completed_action;
            {
                const LuaCallProbe timed(A->ai_probe,A->original_ai,long(a.progression_key));
                completed_action=ai.source_ai.completeAction(input);
            }
            if(completed_action)
                logf("AI source entity=%ld completed native action -> original OnIf",(long)a.progression_key);
        }
        input.evasion_finished=ai.controller.state()==HollowAiState::Evade &&
            (reaction_clip<0 || uint32_t(reaction_clip)>=A->models[a.model].data.anim_count ||
             A->anim.time(reaction_handle)+dt>=A->models[a.model].data.anims[reaction_clip].duration);

        const int current_attack=A->npc_attacks.attack(ai.actor);
        input.attack_finished=input.attack_active && current_attack>=0 && current_attack<a.attack_count &&
            A->npc_attacks.phaseTime(ai.actor)+dt>=a.attack_seconds[current_attack];
        const HollowAiState previous_state = ai.controller.state();
        ai.source_ai.advance(dt);
        ai.heard_left = std::fmax(0.f, ai.heard_left - dt);
        if (const auto* ear = listening && !a.ally() ? rows.ear : nullptr) {
            const auto* body = rows.encounter;
            const bool idle = previous_state == HollowAiState::Idle || previous_state == HollowAiState::ReturnHome;
            // Native 0x61A720: a new sound is taken only without a sight target.
            const bool drawn = idle && hears(*ear, input.feet, body ? body->radius : 0.f, decoy, 0);
            if (drawn || (idle && !unseen && hears(*ear, input.feet, body ? body->radius : 0.f, A->noise, player.settings().radius))) {
                const PlayerNoise& noise = drawn ? decoy : A->noise;
                if (ai.heard_left <= 0)
                    logf("AI heard entity=%ld action=%u distance=%.2f range=%.2f at=(%.2f,%.2f,%.2f) frame=%lu", (long)a.progression_key,
                         unsigned(ear->action), length(noise.position - input.feet), noise.range,
                         noise.position.x, noise.position.y, noise.position.z, (unsigned long)frame);
                ai.heard_point = noise.position;
                ai.heard_left = float(ear->forget) * hearing_source::kForgetSecondsPerFrame;
            }
            if (idle && ai.heard_left > 0) { input.heard = ear->action; input.heard_point = ai.heard_point; }
            else ai.heard_left = 0;
        }
        bool lured = false;
        Vec3 lure_gap{};
        const float reach = lure ? lureReach(a, perception.detection_range) : 0;
        if (reach > 0 && !input.dead && !input.staggered && !input.attack_active) {
            lure_gap = lure_point.pos - input.feet;
            lured = lure_gap.x*lure_gap.x + lure_gap.z*lure_gap.z <= reach*reach &&
                    std::fabs(lure_gap.y) <= perception.vertical_range;
        }
        if (lured != ai.lured) {
            ai.lured = lured;
            logf("AI lure entity=%ld %s point=(%.2f,%.2f,%.2f) walkable=(%.2f,%.2f,%.2f) frame=%lu", (long)a.progression_key,
                 lured ? "follow" : "release", lure ? lure->position.x : 0.f, lure ? lure->position.y : 0.f, lure ? lure->position.z : 0.f,
                 lure ? lure_point.pos.x : 0.f, lure ? lure_point.pos.y : 0.f, lure ? lure_point.pos.z : 0.f, (unsigned long)frame);
        }
        {
            const LuaCallProbe timed(A->ai_probe,A->original_ai,long(a.progression_key));
            if (lured) {
                ai.output = {};
                ai.output.state = HollowAiState::ReturnHome;
                ai.output.move = ai.output.run = lure_gap.x*lure_gap.x + lure_gap.z*lure_gap.z > kLureArrive*kLureArrive;
                ai.output.destination = lure_point.pos;
            } else if (ai.object_approach && !input.dead && !input.staggered && !input.attack_active) {
                // GOAL_COMMON_ApproachTarget(POINT_NEAR_OBJ_ACT_POINT, ..., walk=false).
                // The same navigator, occupied bodies and locomotion clips drive this goal.
                ai.output = {};
                ai.output.state = HollowAiState::ReturnHome;
                ai.output.move = ai.output.run = true;
                ai.output.destination = ai.object_point;
            } else {
                ai.output = ai.controller.update(input);
            }
        }
        if(A->combat_pressure && (ai.equipment.ready() || black_knights::byKey(a.progression_key))) {
            const auto decision=ai.source_ai.decisions();
            if(decision && decision!=ai.source_memory_decision &&
               (decision==1 || decision/16!=ai.source_memory_decision/16)) {
                ai.source_memory_decision=decision;
                logf("Source NPC memory entity=%lu decision=%lu unsupported=%lu HP=%.3f SP=%.0f frame=%lu; sampled event milestone, not absolute allocation high-water",
                     (unsigned long)a.progression_key,(unsigned long)decision,(unsigned long)ai.source_ai.unsupported(),a.health,ai.guard.stamina(),(unsigned long)frame);
                logBurgActorMemory(*A,"source-decision-milestone");
            }
        }
        if(ai.equipment.ready() && ai.source_ai.unsupported()!=ai.source_unsupported_reported) {
            ai.source_unsupported_reported=ai.source_ai.unsupported();
            logf("humanoid source rejection entity=%ld goal=%lu token=%.0f mode=%u animation=%lu count=%lu frame=%lu; no substituted action",
                 long(a.progression_key),(unsigned long)ai.source_ai.unsupportedGoal(),ai.source_ai.unsupportedToken(),unsigned(ai.equipment.mode()),
                 (unsigned long)input.animation,(unsigned long)ai.source_unsupported_reported,(unsigned long)frame);
        }
        if(A->combat_pressure) {
            ai.pressure_nav_failed=input.navigation_failed;
            auto& s=ai.pressure.decision_input;s.seconds+=dt;s.distance=std::sqrt(distance2);s.frame=frame;
            s.angle=std::remainder(std::atan2(dx,dz)-yaw,tau);s.los=input.line_of_sight;s.fov=angle()<=sight_angle;
            if(ai.output.completed_goal)ai.pressure.completed(ai.output.goal_result,ai.output.completed_goal);
            if(ai.output.cancel_attack)++ai.pressure.goals_interrupted;
        }
        if(ai.output.completed_goal==2019 && ai.output.goal_result==1 && ai.route)ai.routeNext(uint32_t(frame)*2654435761u+uint32_t(n));
        if(ai.output.source_combo_window)
            logf("AI source combo entity=%ld next=%lu reason=%s animation=%lu time=%.3f frame=%lu",
                 (long)a.progression_key,(unsigned long)ai.output.attack_clip,
                 ai.output.source_combo_hit?"confirmed-hit":"distance-angle",(unsigned long)input.animation,
                 reaction_clip>=0?A->anim.time(reaction_handle):0,(unsigned long)frame);
        if(ai.output.completed_goal)
            logf("AI source goal entity=%ld goal=%lu result=%d distance=%.3f nav_failed=%u animation=%lu frame=%lu",
                 (long)a.progression_key,(unsigned long)ai.output.completed_goal,int(ai.output.goal_result),
                 std::sqrt(distance2),unsigned(input.navigation_failed),(unsigned long)input.animation,(unsigned long)frame);
        if(ai.output.cancel_attack) {
            A->npc_attacks.interrupt(ai.actor);endNpcSwing(A,a);
            if(ai.equipment.running() && !ai.output.start_action) {
                ai.equipment.cancel();playIdle(A,a,.1f);
                logf("humanoid equipment interrupted entity=%ld mode=%u",long(a.progression_key),unsigned(ai.equipment.mode()));
            }
            if(ai.action.running() && !ai.output.start_action) {
                // A handled source interrupt replaces the active native action as well as
                // its attack queue. Do not let an old heal keep playing during Move/Step.
                ai.action.cancel();playIdle(A,a,0.1f);
                logf("AI action entity=%ld interrupted by replacement source command",(long)a.progression_key);
            }
            if(ai.variant_action.running() && !ai.output.start_action){ai.variant_action.cancel();playIdle(A,a,.1f);}
            if(ai.person_action.running()){ai.person_action.cancel();if(!ai.output.start_action)playIdle(A,a,.1f);}
        }
        if(ai.output.start_action && ai.variant_action.ready()) {
            const auto clip=ai.output.start_action;
            // ClearSubGoal from the original interrupt replaces the running
            // action, including another request for its clip before commit.
            // Keep a committed mode, but do not fail the replacement child.
            if(ai.output.cancel_attack)ai.variant_action.cancel();
            if(ai.variant_action.start(clip,ai.output.action_lifetime)) {
                AnimPlayParams motion;motion.loop=AnimLoop::Once;motion.fade=0;
                if(!A->anim.play(reaction_handle,animationIndex(A->models[a.model].data,clip),motion))ai.variant_action.cancel();
                A->anim.setForcedLod(reaction_handle,0);ai.root_prev_time=0;
                logf("source weapon start part=%s clip=%lu offset=%lu",A->models[a.model].data.instances[a.instance].name,
                    (unsigned long)clip,(unsigned long)a.variant_offset);
            } else ai.action_rejected_pending=true;
        } else if(ai.output.start_action==8 && ai.equipment.ready()) {
            ai.person_acted=false;
            const auto id=ai.equipment.start(8,ai.output.action_lifetime);
            if(id) {
                AnimPlayParams motion;motion.loop=AnimLoop::Once;motion.fade=.05f;
                if(!A->anim.play(reaction_handle,animationIndex(A->models[a.model].data,id),motion))ai.equipment.cancel();
                A->anim.setForcedLod(reaction_handle,0);ai.root_prev_time=0;
                logf("humanoid equipment start entity=%ld token=8 clip=%lu old_mode=%u",long(a.progression_key),(unsigned long)id,unsigned(ai.equipment.mode()));
            } else {
                ai.action_rejected_pending=true;
                logf("humanoid equipment admission failed entity=%ld token=8 mode=%u; GOAL fails without borrowing prior completion",long(a.progression_key),unsigned(ai.equipment.mode()));
            }
        } else if(ai.output.start_action && people::byKey(a.progression_key)) {
            ai.person_acted=startPersonAction(A,ai,ai.output.start_action,ai.output.action_lifetime);
            ai.action_rejected_pending=!ai.person_acted;
            logf("person action entity=%ld token=%lu %s",(long)a.progression_key,(unsigned long)ai.output.start_action,ai.person_acted?"started":"refused");
        } else if(ai.output.start_action) {
            const auto command=ai.action.start(ai.output.start_action,ai.output.action_lifetime);
            if(command.clip) {
                const auto& data=A->models[a.model].data;
                AnimPlayParams motion;motion.loop=AnimLoop::Once;motion.fade=ai.action.blend();
                if(!A->anim.play(reaction_handle,animationIndex(data,command.clip),motion))ai.action.cancel();
                A->anim.setForcedLod(reaction_handle,0);ai.root_prev_time=0;
                logf("AI action entity=%ld request=%lu phase=%lu",(long)a.progression_key,
                     (unsigned long)ai.output.start_action,(unsigned long)command.clip);
            }
        } else if(ai.action.running() && ai.output.state!=HollowAiState::Action)ai.action.cancel();
        if(ai.equipment.running() && ai.output.state!=HollowAiState::Action)ai.equipment.cancel();
        if(ai.person_action.running() && ai.output.state!=HollowAiState::Action)ai.person_action.cancel();
        if(ai.variant_action.running() && ai.output.state!=HollowAiState::Action)ai.variant_action.cancel();
        if(ai.source_ai.error() && !ai.source_error_logged) {
            const auto heap=mallinfo();
            logf("original AI: %s; policy=%s lua_allocated=%lu lua_gc_threshold=%lu heap_used=%lu arena_free=%lu linear_free=%lu",
                 ai.source_ai.error(),ai.controller.settings().require_source_plan ? "source-required; no attack fallback" : "accepted fallback",
                 (unsigned long)A->original_ai.memoryBytes(),(unsigned long)A->original_ai.collectionThresholdBytes(),
                 (unsigned long)heap.uordblks,(unsigned long)heap.fordblks,(unsigned long)linearSpaceFree());ai.source_error_logged=true;
        }
        if(!ai.source_ai.error())ai.source_error_logged=false;
        if(ai.equipment.ready())ai.guard.setHumanoidMode(ai.equipment.mode());
        ai.guard.update(ai.guard_skin && ai.output.guard && !ai.output.run,
                        a.dead || a.react>0 || input.attack_active || input.recovering || ai.output.state==HollowAiState::Action,dt);
        if(ai.equipment.ready()) {
            const auto& cd=A->models[a.model].data;
            const unsigned motion=ai.guard.guardMotion();
            const int raise=animationIndex(cd,100+motion*2),hold=animationIndex(cd,1+motion*2);
            ai.guard_pose_clip=0;ai.guard_pose_time=0;
            int stamina_clip=reaction_clip;float stamina_time=A->anim.time(reaction_handle);
            if(ai.guard.requested() && raise>=0 && hold>=0) {
                const float duration=cd.anims[raise].duration;
                const bool holding=ai.guard.clock()>=duration;
                const int pose=holding?hold:raise;
                ai.guard_pose_clip=cd.anims[pose].id;
                ai.guard_pose_time=holding?std::fmod(ai.guard.clock()-duration,cd.anims[hold].duration):ai.guard.clock();
                ai.guard.setNativeActive(sourceActionFlag(cd,unsigned(pose),ai.guard_pose_time,3));
                stamina_clip=pose;stamina_time=ai.guard_pose_time;
            }
            unsigned percent=100;
            if(stamina_clip>=0 && unsigned(stamina_clip)<cd.anim_count) {
                const auto& clip=cd.anims[stamina_clip];const dsf::TaeEvent* events=characterClipEvents(cd,unsigned(stamina_clip));
                for(unsigned e=0;events && e<clip.event_count;++e) {
                    const auto& event=events[e];
                    if(event.type==225 && event.param_size && stamina_time>=event.start && stamina_time<event.end)percent=event.params[0];
                }
            }
            if(a.aliveForGameplay())ai.guard.regenerate(float(percent),dt);
        }
        // Native 0x33F480: launching with behaviour 228600200, 210 or 220 also sets flag 11505100, on which the fortress' script
        // drops the giant's bomb (EMEVD 11505110). Those rows have no bullet of their own.
        if(rows.think && rows.think->id==286001 && ai.output.state==HollowAiState::Evade && !ai.output.state_changed && reaction_clip>=0) {
            const auto& data=A->models[a.model].data;const auto& clip=data.anims[reaction_clip];const float now=A->anim.time(reaction_handle);
            for(uint32_t e=0;e<clip.event_count;++e) {
                const auto& event=data.events[clip.first_event+e];int32_t judge=-1;
                if(event.type!=2 || event.param_size<12)continue;
                std::memcpy(&judge,event.params+8,sizeof(judge));
                if(now>=event.start && a.shot_time<event.start && (judge==200 || judge==210 || judge==220))A->asked_flags.add(11505100,true);
            }
            a.shot_time=now;
        }
        if(ai.output.state_changed && ai.output.state==HollowAiState::Evade) {
            a.shot_time=-1;
            A->npc_attacks.interrupt(ai.actor);endNpcSwing(A,a);
            const auto& data=A->models[a.model].data;
            const uint32_t id=actorAnimationId(a,data,ai.output.evade_clip);
            const int clip=animationIndex(data,id);
            const bool stamina_ok=!ai.equipment.ready() || ai.guard.canAct(10);
            if(clip>=0 && stamina_ok) {
                AnimPlayParams motion;motion.loop=AnimLoop::Once;motion.fade=0.08f;
                const bool admitted=A->anim.play(reaction_handle,clip,motion);
                if(ai.equipment.ready()) {
                    if(admitted) {const float before=ai.guard.stamina();ai.guard.spend(id==695?20:30);
                        logf("humanoid stamina evade entity=%ld clip=%lu SP=%.0f->%.0f",long(a.progression_key),(unsigned long)id,before,ai.guard.stamina());}
                    else ai.evasion_failed_pending=true;
                }
                A->anim.setForcedLod(reaction_handle,0);
                ai.root_prev_time=0;
                logf("AI evade entity=%ld clip=%lu reason=%s",(long)a.progression_key,(unsigned long)id,input.blocked_attack ? "blocked-response" : "hit-or-after-attack");
            } else {if(ai.equipment.ready())ai.evasion_failed_pending=true;logf("AI evade entity=%ld unsupported-or-exhausted logical=%lu",(long)a.progression_key,(unsigned long)ai.output.evade_clip);}
        }
        if(ai.output.state_changed && ai.output.unsupported_action)
            logf("AI source entity=%ld unsupported action=%lu; bounded wait without substituted damage",(long)a.progression_key,(unsigned long)ai.output.unsupported_action);
        if (ai.output.state_changed) {
            const char* reason = !input.player_alive ? "player-dead" : input.navigation_failed ? "navigation-failed" : distance2 > sees*sees ? "distance" :
                                 std::fabs(p.y - transform.position.y) > perception.vertical_range ? "vertical-range" :
                                 angle()>sight_angle ? (ai.output.target_visible ? "source-close-retention" : "outside-fov") :
                                 !ai.los_cached ? "occluded-or-los-pending" : "visible-los";
            logf("AI state entity=%ld %s->%s reason=%s distance=%.2f pos=(%.2f %.2f %.2f) los=%d frame=%lu",
                 (long)a.progression_key, hollowAiStateName(previous_state), hollowAiStateName(ai.output.state), reason,
                 std::sqrt(distance2), transform.position.x, transform.position.y, transform.position.z,
                 int(ai.los_cached), (unsigned long)frame);
        }
        if(ai.output.face_target && ai.output.state!=HollowAiState::Evade && a.react<=0 && !input.attack_active &&
           !stanceFlag(A,a,7)) {
            const Vec3 target=(ai.output.face_point ? ai.output.destination : ai.controller.lastKnownPlayer())-transform.position;
            if(target.x*target.x+target.z*target.z>0.01f) {
                const float want=std::atan2(target.x,target.z),delta=std::remainder(want-yaw,tau);
                const float next_yaw=ai.output.source_attack_facing ?
                    npcAttackPreTurn(yaw,want,ai.output.attack_turn_remaining,ai.output.attack_turn_tolerance,float(M_PI),dt) :
                    yaw+std::fmax(-float(M_PI)*dt,std::fmin(float(M_PI)*dt,delta));
                A->world.setYaw(a.ch,next_yaw);
            }
        }
        if(ai.output.state_changed && a.ranged)
            logf("AI bow entity=%ld action=%u shots_left=%u wait=%.2f leave=%.2f distance=20 state=%s",
                 (long)a.progression_key,unsigned(ai.controller.bowPlan().action),unsigned(ai.controller.bowShotsLeft()),
                 ai.controller.bowPlan().wait,ai.controller.bowPlan().leave_seconds,hollowAiStateName(ai.output.state));
        if (ai.output.state != HollowAiState::Idle) a.engaged = true;
        ai.replan = std::fmax(0.0f, ai.replan - dt);
        // Failed geometry/occupancy selection may change without a path request. Recheck at a
        // bounded rate, but keep actual rejected path slots cached until their anchor changes.
        if(a.ranged && ai.approach_no_slot && !ai.rejected_approach_slots && ai.replan<=0)
            ai.approach_no_slot=false;
        if (ai.path_revision != navmesh.revision()) {
            ai.approach_slot_valid=ai.approach_no_slot=ai.goal_anchor_valid=false;
            ai.rejected_approach_slots=0;
            if (ai.path_phase != 0) {
                if (A->ai_nav_owner == n) A->ai_nav_owner = -1;
                ai.path_phase = 0;
                ai.path_valid = false;
                ai.path_cancels++;
                logf("AI nav entity=%ld cancel reason=mesh-revision old=%lu new=%lu frame=%lu",
                     (long)a.progression_key, (unsigned long)ai.path_revision, (unsigned long)navmesh.revision(),
                     (unsigned long)frame);
            } else if (ai.path_valid) {
                const NavFilter check_filter = enemyWays(a);
                if (!nav_query.pathValid(ai.awake->path, check_filter, true)) {
                    ai.path_valid = false;
                    ai.replan = 0.0f;
                    ai.path_cancels++;
                    logf("AI nav entity=%ld invalidate reason=mesh-revision revision=%lu frame=%lu",
                         (long)a.progression_key, (unsigned long)navmesh.revision(), (unsigned long)frame);
                }
            }
            ai.path_revision = navmesh.revision();
        }
        if (!ai.output.move || a.react > 0.0f || a.swing >= 0) {
            if (A->ai_nav_owner == n) A->ai_nav_owner = -1;
            ai.path_valid = false;
            ai.path_phase = 0;
            ai.stuck = 0.0f;
            ai.last_blocked = false;
            ai.last_separated = false;
            if (ai.output.state != HollowAiState::Attack && ai.output.state != HollowAiState::Dead &&
                a.react <= 0.0f && a.swing < 0 && ai.output.state!=HollowAiState::Evade &&
                ai.output.state!=HollowAiState::Action) playIdle(A, a, 0.18f);
            continue;
        }
        // Keep both the source formation and its requested radius across temporary LOS loss.
        const bool approach = ai.output.state == HollowAiState::Approach || ai.output.source_approach;
        const bool retreat=(a.ranged && ai.output.state==HollowAiState::Retreat) || ai.output.source_retreat;
        Vec3 goal_target;
        const bool group_target=useHollowApproachGoal(ai.output,a.ranged,ai.output.around_host?host:ai.controller.lastKnownPlayer(),
                                                     ai.output.around_host?host:p,&goal_target);
        const float melee_ring=ai.output.preferred_range>0 ? std::fmax(0.5f,ai.output.preferred_range-0.5f) : 1.45f;
        const float ring = ai.output.source_retreat ? ai.output.preferred_range :
                           retreat ? HollowBowPlan::leave_distance : a.ranged ? 8.0f : approach ? melee_ring : 3.1f;
        goals[n] = ai.output.destination;
        if (fliesStraight(a)) {
            flies[n] = true;
            if (group_target) goals[n] = goal_target;
            if (retreat) goals[n] = transform.position + Vec3(transform.position.x - goal_target.x, 0, transform.position.z - goal_target.z);
            continue;
        }
        bool straight = false;  // to the target itself
        if (group_target) {
            if ((ai.approach_slot_valid || ai.approach_no_slot) && std::fabs(ai.approach_radius - ring) > 0.01f) {
                ai.approach_slot_valid = false;
                ai.approach_no_slot = false;
                ai.rejected_approach_slots = 0;
                ai.goal_anchor_valid = false;
                ai.path_valid = false;
                if (ai.path_phase != 0 && A->ai_nav_owner == n) A->ai_nav_owner = -1;
                ai.path_phase = 0;
            }
            const float ax = goal_target.x - ai.goal_anchor.x, ay = goal_target.y - ai.goal_anchor.y,
                        az = goal_target.z - ai.goal_anchor.z;
            if (ai.goal_anchor_valid && ax * ax + ay * ay + az * az > 0.64f) {
                ai.rejected_approach_slots = 0;
                ai.approach_slot_valid = false;
                ai.approach_no_slot = false;
                ai.goal_anchor_valid = false;
                ai.path_valid = false;
                if (ai.path_phase != 0 && A->ai_nav_owner == n) A->ai_nav_owner = -1;
                ai.path_phase = 0;
            }
            if (!ai.approach_slot_valid && !ai.approach_no_slot) {
                Vec3 assigned[kMaxEnemyAi];
                int assigned_count = 0;
                for (int other = 0; other < A->enemy_ai_count; other++)
                    if (other != n && A->enemy_ai[other].approach_slot_valid &&
                        A->actors[A->enemy_ai[other].actor].aliveForGameplay())
                        assigned[assigned_count++] = A->enemy_ai[other].path_goal;
                NavPoint located;
                uint8_t slot = 0;
                const bool found = (a.ranged || ai.output.source_retreat) ?
                    findHollowRangedGoal(navmesh,world,transform.position,goal_target,ring,retreat,
                                         ai.rejected_approach_slots,assigned,assigned_count,&located,&slot) :
                    findHollowApproachGoal(navmesh,goal_target,ring,n,ai.approach_slot,
                                           ai.rejected_approach_slots,assigned,assigned_count,&located,&slot);
                if (found) {
                    ai.approach_slot = slot;
                    ai.approach_slot_valid = true;
                    ai.approach_radius = ring;
                    ai.goal_anchor = goal_target;
                    ai.goal_anchor_valid = true;
                    ai.path_goal = located.pos;
                }
                if (!found) {
                    if(a.ranged || ai.output.source_retreat)ai.replan=0.75f;
                    ai.approach_no_slot = true;
                    ai.approach_radius = ring;
                    ai.goal_anchor = goal_target;
                    ai.goal_anchor_valid = true;
                    logf("AI goal entity=%ld no-reachable-approach-slot target=(%.2f %.2f %.2f) rejected=0x%03x frame=%lu",
                         (long)a.progression_key, p.x, p.y, p.z, unsigned(ai.rejected_approach_slots), (unsigned long)frame);
                }
            }
            if (ai.approach_slot_valid) {
                goals[n] = ai.path_goal;
            } else {
                // No place on the ring (a slope around the target, a ring of ten metres): straight to the target, as the original
                // goes; the goal ends within its reach. Enemies of the hand-written maps keep their last way.
                straight = !retreat && !a.ranged && !ai.output.around_host && map_encounter::byKey(a.progression_key);
                goals[n] = straight ? goal_target : ai.path_request;
            }
        } else {
            if (ai.approach_slot_valid || ai.approach_no_slot) {
                if (ai.path_phase != 0 && A->ai_nav_owner == n) A->ai_nav_owner = -1;
                ai.path_phase = 0;
                ai.path_valid = false;
                ai.path_cancels++;
                ai.replan = 0.0f;
            }
            ai.approach_slot_valid = false;
            ai.approach_no_slot = false;
            ai.goal_anchor_valid = false;
        }
        const float gx = goals[n].x - ai.path_request.x, gy = goals[n].y - ai.path_request.y,
                    gz = goals[n].z - ai.path_request.z;
        const bool destination_moved = gx * gx + gy * gy + gz * gz > 2.25f;
        // Moving targets invalidate an old route only after the bounded retry interval. In the
        // previous OR condition, every target displacement >1.5 m bypassed `replan`, repeatedly
        // projecting and restarting while a moving player was escaping.
        if (ai.path_phase != 0 && ai.replan <= 0.0f && destination_moved) {
            if (A->ai_nav_owner == n) A->ai_nav_owner = -1;
            ai.path_phase = 0;
            ai.path_valid = false;
            ai.path_cancels++;
            logf("AI nav entity=%ld cancel reason=destination-moved actor=(%.2f %.2f %.2f) target=(%.2f %.2f %.2f) old=(%.2f %.2f %.2f) frame=%lu",
                 (long)a.progression_key, transform.position.x, transform.position.y, transform.position.z,
                 p.x, p.y, p.z, ai.path_request.x, ai.path_request.y, ai.path_request.z, (unsigned long)frame);
        }
        wants_path[n] = ai.path_phase == 0 && ai.replan <= 0.0f && (!ai.path_valid || destination_moved) &&
                        (!ai.approach_no_slot || straight) && !ai.start_failure_cached;
        // Only the unchanged last-observed target is reusable. A current source
        // Tactic still needs its own failure event/GOAL completion, even if an
        // earlier child happened to request exactly the same coordinates.
        if(wants_path[n] && ai.output.state==HollowAiState::Chase && !ai.output.target_visible &&
           ai.goal_failure.blocks(goals[n],navmesh.revision())) {
            wants_path[n]=false;++ai.goal_retry_skips;
        }
    }

    A->ai_probe.navigation_start = A->ai_probe.movement_start = A->ai_probe.end = svcGetSystemTick();
    // Only one sliced query is live. A round-robin owner shares bounded A* and waypoint work across NPCs.
    if (A->ai_nav_owner < 0) {
        for (int step = 0; step < A->enemy_ai_count; step++) {
            const int n = (A->ai_nav_cursor + step) % A->enemy_ai_count;
            if (!wants_path[n] || !have_transform[n]) continue;
            const Vec3 p = foes[n];
            EnemyAiRuntime& ai = A->enemy_ai[n];
            const Actor& a = A->actors[ai.actor];
            const NavFilter filter = enemyWays(a);
            NavFilter stands = filter;stands.exclude = NavFilter().exclude;  // where it stands is no question of permission
            NavLocateResult start_result, goal_result;
            const bool start_ok = locateHollowStart(navmesh, world, transforms[n].position, stands, &start_result);
            const NavLocate start_how = start_result.how;
            // Enemies of the hand-written maps keep the narrow search.
            const float beside = ai.output.fixed_point && map_encounter::byKey(a.progression_key) ? kBesideFloor : 0;
            const bool goal_ok = start_ok && locateHollowGoal(navmesh,goals[n],filter,&goal_result,beside);
            const NavLocate goal_how=goal_result.how;
            if (start_ok && goal_ok) {
                // Its own place off the mesh is no goal for the way back: it goes back to where this way begins.
                const Vec3 from_home = transforms[n].position - a.home;
                if (!ai.nest_set && from_home.x * from_home.x + from_home.z * from_home.z < 0.25f &&
                    !locateHollowGoal(navmesh, a.home, filter, nullptr)) {
                    ai.nest = start_result.point.pos;
                    ai.nest_set = true;
                }
                ai.goal_failure.clear();
                ai.path_request = goals[n];
                ai.path_goal = goal_result.point.pos;
                ai.path_revision = navmesh.revision();
                ai.waypoint = 1;
                ai.path_status = nav_query.beginPath(start_result.point, goal_result.point, filter);
                ai.path_phase = ai.path_status == NavStatus::InProgress ? 1 : 2;
                ai.replan = 0.75f;
                ai.path_valid = false;
                ai.nav_requests++;
                A->ai_nav_owner = n;
                logf("AI nav entity=%ld begin result=%s actor=(%.2f %.2f %.2f) target=(%.2f %.2f %.2f) request=(%.2f %.2f %.2f) start=%d goal=%d filter=L0D%uU0OW1 rev=%lu frame=%lu",
                     (long)a.progression_key, navStatusString(ai.path_status), transforms[n].position.x,
                     transforms[n].position.y, transforms[n].position.z, p.x, p.y, p.z,
                     goals[n].x, goals[n].y, goals[n].z, int(start_result.point.poly), int(goal_result.point.poly),
                     unsigned(filter.allow_drop),                     (unsigned long)ai.path_revision, (unsigned long)frame);
            } else {
                ai.path_status = start_ok ? NavStatus::InvalidGoal : NavStatus::InvalidStart;
                ai.nav_failures++;
                ai.path_valid = false;
                ai.replan = 0.5f;
                if(ai.output.state==HollowAiState::Tactic&&!ai.output.source_approach)ai.navigation_failed_pending=true;
                if (!start_ok) { ai.start_failure_cached = true; ai.start_failure_pos = transforms[n].position; }
                else if(ai.output.state==HollowAiState::Chase && !ai.output.target_visible)
                    ai.goal_failure.remember(goals[n],navmesh.revision());
                logf("AI nav entity=%ld projection-failed stage=%s actor=(%.2f %.2f %.2f) target=(%.2f %.2f %.2f) request=(%.2f %.2f %.2f) polys=%d/%d tested=%lu/%lu start_how=%s start_off=%.2f goal_how=%s goal_off=%.2f filter=L0D0U0OW1 vertical=1.5/2.0,2.0/4.0 frame=%lu",
                     (long)a.progression_key, start_ok ? "goal" : "start", transforms[n].position.x,
                     transforms[n].position.y, transforms[n].position.z, p.x, p.y, p.z,
                     goals[n].x, goals[n].y, goals[n].z, int(start_result.point.poly), int(goal_result.point.poly),
                     (unsigned long)start_result.tested, (unsigned long)goal_result.tested,
                     navLocateString(start_how), start_result.distance, navLocateString(goal_how),
                     goal_result.distance, (unsigned long)frame);
                A->ai_nav_cursor = (n + 1) % A->enemy_ai_count;
            }
            break;
        }
    }
    if (A->ai_nav_owner >= 0 && A->ai_nav_owner < A->enemy_ai_count) {
        const int n = A->ai_nav_owner;
        EnemyAiRuntime& ai = A->enemy_ai[n];
        const Actor& a = A->actors[ai.actor];
        if (ai.path_phase == 1) {
            ai.path_status = nav_query.stepPath(48);
            if (ai.path_status != NavStatus::InProgress) ai.path_phase = 2;
        }
        if (ai.path_phase == 2) {
            ai.path_status = nav_query.finishPathSliced(&ai.awake->path, 8);
            if (ai.path_status != NavStatus::InProgress) {
                ai.path_phase = 0;
                ai.path_valid = ai.path_status == NavStatus::Success && ai.awake->path.point_count > 1;
                ai.waypoint = 1;
                if (ai.path_valid) for (uint32_t k = 0; k + 1 < ai.awake->path.point_count; k++)
                    if (ai.awake->path.segments[k].type != NavTransition::Walk &&
                        !(ai.awake->path.segments[k].type == NavTransition::Drop && enemyWays(a).allow_drop)) ai.path_valid = false;
                if (ai.path_valid && have_transform[n]) beginHollowPathAt(transforms[n].position, &ai.awake->path);
                if (!ai.path_valid && (ai.output.state == HollowAiState::Approach || ai.output.source_approach || ai.output.state == HollowAiState::Chase ||
                     ai.output.state == HollowAiState::Retreat) && ai.approach_slot_valid) {
                    ai.rejected_approach_slots |= uint16_t(1u) << ai.approach_slot;
                    ai.approach_slot = uint8_t((ai.approach_slot + 1) % 12);
                    ai.approach_slot_valid = false;
                    ai.replan = 0.05f;
                }
                logf("AI nav entity=%ld complete result=%s points=%lu walk_only=%d length=%.2f owner=%d rev=%lu frame=%lu",
                     (long)a.progression_key, navStatusString(ai.path_status), (unsigned long)ai.awake->path.point_count,
                     int(ai.path_valid), ai.awake->path.length, A->ai_nav_owner, (unsigned long)ai.path_revision,
                     (unsigned long)frame);
                if (!ai.path_valid) ai.nav_failures++;
                if(!ai.path_valid && ai.output.state==HollowAiState::Tactic&&!ai.output.source_approach)ai.navigation_failed_pending=true;
                A->ai_nav_owner = -1;
                A->ai_nav_cursor = (n + 1) % A->enemy_ai_count;
            }
        }
    }

    A->ai_probe.movement_start = A->ai_probe.end = svcGetSystemTick();
    // Follow each actor's verified walk-only route through the shared engine mover.
    for (int n = 0; n < A->enemy_ai_count; n++) {
        EnemyAiRuntime& ai = A->enemy_ai[n];
        if (have_transform[n] && flies[n] && dt>0) {
            flyStraight(A,A->actors[ai.actor],ai.output,goals[n],world,dt,&transforms[n]);
            continue;
        }
        if (!have_transform[n] || !ai.output.move || !ai.path_valid || !(dt>0)) continue;
        const Vec3 p = foes[n];
        Actor& a = A->actors[ai.actor];
        CharTransform& transform = transforms[n];
        const NavFilter filter = enemyWays(a);
        NavAgentBody bodies[kMaxEnemyAi];
        int body_count = 0;
        for (int other = 0; other < A->enemy_ai_count; other++) {
            if (other == n || !have_transform[other]) continue;
            const Actor& body_actor = A->actors[A->enemy_ai[other].actor];
            if (!body_actor.aliveForGameplay()) continue;
            NavAgentBody& body = bodies[body_count++];
            body.feet = transforms[other].position;
            const auto* source=navigationBody(body_actor);
            body.radius = source?source->radius:.36f;
            body.height = source?source->height:1.7f;
            body.id = int32_t(body_actor.progression_key);
        }
        if(player.health()>0 && body_count<kMaxEnemyAi) {
            NavAgentBody& body=bodies[body_count++];
            body.feet=host;body.radius=player.settings().radius;body.height=player.settings().height;body.id=10000;
        }
        NavMoveOutput moved;
        NavAgentSettings movement_settings;movement_settings.falls=filter.allow_drop;
        movement_settings.along_walls=map_encounter::byKey(a.progression_key)!=nullptr; // hand-written maps keep their ways
        if(const auto* source=navigationBody(a)) {
            movement_settings.radius=source->radius;movement_settings.height=source->height;
        }
        const uint32_t next=nextPathWaypoint(ai.awake->path,ai.waypoint,transform.position,movement_settings.arrive);
        float distance=0;
        if(next<ai.awake->path.point_count) {
            if(!stepLocomotion(A,a,ai.output,ai.awake->path.points[next]-transform.position,dt,&distance)) {
                // Missing clip/root data cannot move the actor or its combat body.
                playIdle(A,a,.18f);
                ai.path_valid=false;ai.replan=.5f;ai.navigation_failed_pending=true;
                continue;
            }
        }
        const float speed=distance/dt;
        if (!stepAlongPath(navmesh, collision, ai.awake->path, ai.waypoint, transform.position, speed, dt, filter,
                           bodies, body_count, movement_settings, &moved)) {
            ai.path_valid = false;
            ai.replan = 0.5f;
            logf("AI move entity=%ld result=invalid actor=(%.2f %.2f %.2f) frame=%lu",
                 (long)a.progression_key, transform.position.x, transform.position.y, transform.position.z,
                 (unsigned long)frame);
            continue;
        }
        ai.waypoint = moved.waypoint;
        const bool blocked = moved.result == NavMoveResult::Blocked;
        const int separated_by = moved.separated_by;
        const float actual = std::sqrt((moved.feet.x - transform.position.x) * (moved.feet.x - transform.position.x) +
                                       (moved.feet.z - transform.position.z) * (moved.feet.z - transform.position.z));
        if (blocked && !ai.last_blocked)
            logf("AI collision entity=%ld actor=(%.2f %.2f %.2f) target=(%.2f %.2f %.2f) normal=(%.2f %.2f %.2f) point=(%.2f %.2f %.2f) part=%u tri=%lu frame=%lu",
                 (long)a.progression_key, transform.position.x, transform.position.y, transform.position.z,
                 p.x, p.y, p.z, moved.block.normal.x, moved.block.normal.y, moved.block.normal.z,
                 moved.block.point.x, moved.block.point.y, moved.block.point.z,
                 unsigned(moved.block.surface.part), (unsigned long)moved.block.surface.triangle,
                 (unsigned long)frame);
        if (moved.result == NavMoveResult::Separated && !ai.last_separated)
            logf("AI separation entity=%ld blocked_by=%d actor=(%.2f %.2f %.2f) target=(%.2f %.2f %.2f) waypoint=%u/%u result=%s frame=%lu",
                 (long)a.progression_key, separated_by, transform.position.x, transform.position.y,
                 transform.position.z, p.x, p.y, p.z, unsigned(ai.waypoint), unsigned(ai.awake->path.point_count),
                 navMoveResultString(moved.result), (unsigned long)frame);
        if (moved.result == NavMoveResult::OffMesh)
            logf("AI move entity=%ld result=off-mesh actor=(%.2f %.2f %.2f) target=(%.2f %.2f %.2f) waypoint=%u/%u frame=%lu",
                 (long)a.progression_key, transform.position.x, transform.position.y, transform.position.z,
                 p.x, p.y, p.z, unsigned(ai.waypoint), unsigned(ai.awake->path.point_count), (unsigned long)frame);

        if (moved.result == NavMoveResult::Falls) {
            startEnemyFall(A, ai, moved.feet, Vec3(std::sin(moved.yaw), 0, std::cos(moved.yaw)) * speed);
            transforms[n].position = moved.feet;
        } else if (moved.result == NavMoveResult::Reached) {
            ai.path_valid = false;
            // A flight is not over at the end of a stage (findHollowRangedGoal): the next one starts here.
            if (ai.output.source_retreat && ai.approach_slot_valid) {
                const float ox = moved.feet.x - ai.goal_anchor.x, oz = moved.feet.z - ai.goal_anchor.z;
                if (std::sqrt(ox * ox + oz * oz) < ai.approach_radius - 1) ai.approach_slot_valid = ai.goal_anchor_valid = false;
            }
            // Already at the end of a route this short: the next one would be the same.
            ai.replan = ai.awake->path.length <= movement_settings.arrive ? 0.3f : 0.05f;
            ai.stuck = ai.body_hold = 0.0f;
            playIdle(A, a, 0.18f);
        } else if (moved.result == NavMoveResult::OffMesh || moved.result == NavMoveResult::Invalid) {
            ai.path_valid = false;
            ai.replan = 0.5f;
            ai.stuck = 0.0f;
        } else {
            const bool has_approach_slot = ai.approach_slot_valid &&
                                           (ai.output.state == HollowAiState::Approach || ai.output.source_approach || ai.output.source_retreat ||
                                            ai.output.state == HollowAiState::Chase || ai.output.state == HollowAiState::Retreat);
            HollowMoveProgress progress{ai.stuck, ai.body_hold};
            const HollowMoveRecovery recovery = updateHollowMoveProgress(moved.result, separated_by, actual, dt,
                                                                          has_approach_slot, &progress);
            ai.stuck = progress.no_progress_seconds;
            ai.body_hold = progress.body_hold_seconds;
            if (recovery == HollowMoveRecovery::ReassignGoal) {
                ai.rejected_approach_slots |= uint16_t(1u) << ai.approach_slot;
                ai.approach_slot = uint8_t((ai.approach_slot + 1) % 12);
                ai.approach_slot_valid = false;
                logf("AI recovery entity=%ld reason=body-hold held_by=%d duration=1.00 slot=%u rejected=0x%03x frame=%lu",
                     (long)a.progression_key, separated_by, unsigned(ai.approach_slot),
                     unsigned(ai.rejected_approach_slots), (unsigned long)frame);
                if (A->ai_nav_owner == n) A->ai_nav_owner = -1;
                ai.path_phase = 0;
                ai.path_valid = false;
                ai.path_cancels++;
                ai.replan = 0.1f;
                ai.stuck = ai.body_hold = 0.0f;
            } else if (recovery == HollowMoveRecovery::RetryPath) {
                logf("AI path entity=%ld stuck=%.2fs actor=(%.2f %.2f %.2f) target=(%.2f %.2f %.2f) waypoint=%u/%u blocked=%d separated_by=%d frame=%lu",
                     (long)a.progression_key, 0.75f, transform.position.x, transform.position.y,
                     transform.position.z, p.x, p.y, p.z, unsigned(ai.waypoint), unsigned(ai.awake->path.point_count),
                     int(blocked), separated_by, (unsigned long)frame);
                if (A->ai_nav_owner == n) A->ai_nav_owner = -1;
                ai.path_phase = 0;
                ai.path_valid = false;
                ai.path_cancels++;
                ai.replan = 0.5f;
                ai.stuck = 0.0f;
            }
            if (actual > 0.0f) {
                // The awake NPC's body against breakable props (defense 0 only): velocity is this step's
                // horizontal displacement over dt, from the positions before and after the movement step.
                if (A->breakables && dt > 0.0f)
                    A->breakables->npcContact(moved.feet, movement_settings.radius, movement_settings.height,
                                              Vec3(moved.feet.x - transform.position.x, 0.0f,
                                                   moved.feet.z - transform.position.z) * (1.0f / dt));
                transform.position = moved.feet;
                transforms[n].position = transform.position;
                A->world.setPosition(a.ch, transform.position);
                if(!ai.output.face_target)A->world.setYaw(a.ch, moved.yaw);
            }
        }
        ai.last_blocked = blocked;
        ai.last_separated = moved.result == NavMoveResult::Separated;
    }
    A->ai_probe.end = svcGetSystemTick();
}

} // namespace ds::runtime
