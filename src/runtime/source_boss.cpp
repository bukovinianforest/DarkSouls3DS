#include "source_boss.h"
#include "actor_integration.h"
#include "boss_fall.h"
#include "gameplay/ai/common_goal_policy.h"
#include "gameplay/character/action_windows.h"
#include "gameplay/character/character_controller.h"
#include "gameplay/events/boss_requests.h"
#include "gameplay/progression/progression_state.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
namespace ds::runtime {
using namespace ds::app;
using namespace ds::gameplay;
namespace {
constexpr float kDegree=3.14159265359f/180.f;
constexpr uint32_t kIdleClip=0,kDeathClip=2200,kDeadPose=2250,kFlinchClip=2000;
constexpr uint32_t kTaeBullet=2,kTaeEffect=66;
constexpr int32_t kNoMapCollision=19,kNoGravity=27,kGravity=38;  // TAE action flags (type 0)
constexpr float kLeavesFloor=.5f;     // metres of recorded height that make a script's clip a jump or a drop
// Its body capsule is wider than this: blocked by its low body volumes, see sourceBossBodies.
constexpr float kLargeBody=3.f;
constexpr float kLimbReach=6.f,kPlayerHeight=1.7f;

const dsf::TaeEvent* clipEvents(const CharacterData& c,int clip,uint32_t* count) {
    *count=0;
    if(clip<0 || uint32_t(clip)>=c.anim_count)return nullptr;
    const auto* events=characterClipEvents(c,uint32_t(clip));
    if(events)*count=c.anims[clip].event_count;
    return events;
}
uint16_t stepClips(const BossActor& b) {
    const uint32_t ids[]={702,703,711,712,713,700,710,720,721,722,723};      // AsylumDemonInput::step_clips
    uint16_t mask=0;
    for(unsigned i=0;i<sizeof(ids)/sizeof(ids[0]);++i)if(b.hasClip(ids[i]))mask|=uint16_t(1u<<i);
    return mask;
}
// The placement state: whole, asleep, its AI waiting for the script.
void restart(Actors* A,SourceBoss& b) {
    b.controller.scaleHealth(1/b.health_rate);b.health_rate=1;b.quarrel.clear();
    b.controller.reset(false);b.controller.enterEncounter();
    b.command={};b.health.reset();b.ailments.reset();
    b.reset(b.npc->key,b.own_offset);b.mending=nullptr;
    b.present=true;b.faded=b.startled=b.noticed=false;b.ai_on=!b.prop;b.dead=b.invincible=b.forced=b.looping=b.drops=b.hit=b.blocked=b.parked=b.walled=false;b.look=b.blind=0;b.route_count=b.route_at=0;b.route_asked=false;b.held_up=0;
    b.event_request={};b.bar=-1;b.part_count=b.effect_count=0;b.paid=b.nest_set=false;b.actor.muteAttacks(0);b.wall_normal=Vec3();b.dt=0;b.shot_clip=-1;b.shot_time=0;
    b.dying=0;b.message=0;
    b.standby=b.npc->profile.idle_clip && b.actor.hasClip(b.npc->profile.idle_clip)?b.npc->profile.idle_clip:kIdleClip;
    b.actor.cancelAttacks();
    b.actor.setAttacksEnabled(false);b.actor.setBodyPartMask(UINT64_MAX);
    b.actor.setPlacement(b.home,b.home_yaw);
    A->world.setDisplayMask(b.actor.handle(),b.npc->mask);
    A->world.setVisible(b.actor.handle(),true);
    b.actor.setHittable(true);
    b.play(b.standby,true,0);
}
void fire(Actors* A,SourceBoss& b,const Vec3& target) {
    const auto clip=b.actor.clipState();
    const float from=clip.clip==b.shot_clip && clip.time>=b.shot_time?b.shot_time:-1;
    b.shot_clip=clip.clip;b.shot_time=clip.time;
    releaseProjectiles(A,b.actor.combatant(),b.npc->key,*b.actor.data(),b.actor.animation(),from,b.actor.worldMatrix(),target,
                       b.quarrel.foe,b.actor.mutedAttacks());
}
// Another animation set: the clip that repeats goes on in it, any other plays to its end.
void changeSet(SourceBoss& b,uint32_t effect) {
    if(effect==b.stance || !b.wear(effect,b.own_offset))return;
    const auto clip=b.actor.clipState();
    logf("boss %lu stance effect=%lu offset=%lu clip=%lu",(unsigned long)b.npc->key,(unsigned long)effect,
         (unsigned long)b.variant_offset,(unsigned long)clip.anim_id);
    if(clip.looping && b.ownClip(b.asked)!=clip.anim_id)b.play(b.asked,true,.2f);
}
// What its clip's TAE effects do to it: another animation set, other parts drawn, and an effect that mends it. That one
// gives a share of the maximum health at once and again after each interval, while the clip gives it and as long as it lasts
// after that (native 0x4081F0; the length after the clip is SpEffectParam.effectEndurance, how the game renews it is not read).
void passEffects(Actors* A,SourceBoss& b,const BossClipState& clip,float dt) {
    const auto& data=*b.actor.data();
    const auto passed=b.read(data,clip.clip,clip.time);
    if(passed.effect)changeSet(b,passed.effect);
    if(passed.parts>=0)A->world.setDisplayMask(b.actor.handle(),(b.npc->mask&~255u)|uint32_t(passed.parts));
    const auto* roster=map_encounter::active();
    if(!roster || !roster->heal_count)return;
    uint32_t count;const auto* events=clipEvents(data,clip.clip,&count);
    b.mend_left-=dt;b.mend_due-=dt;
    for(uint32_t i=0;i<count;++i) {
        const auto& e=events[i];
        if(e.type!=kTaeEffect || e.param_size<4 || clip.time<e.start || clip.time>=e.end)continue;
        uint32_t effect;std::memcpy(&effect,e.params,4);
        const auto* row=map_encounter::heal(effect);
        if(!row)continue;
        if(row!=b.mending)b.mending=row,b.mend_due=0;
        b.mend_left=row->seconds;
    }
    if(b.mending && b.mend_left<=0)b.mending=nullptr;
    for(;b.mending && b.mend_due<=0;b.mend_due+=b.mending->interval)b.controller.heal(b.mending->share*b.controller.maxHp());
}
// A quiet boss far from the player stops like a parked enemy (updateHollowAi): no AI, no movement, no body volumes. One
// with a health bar, another foe than the player, or a move under way goes on, also one of a script unless it only holds a
// pose; so does one that could still see the player.
bool parked(const Actors* A,const SourceBoss& b,const Vec3& player) {
    if(A->ai_backread_m<=0 || (b.forced && !(b.prop && b.looping)) || b.dead || b.bar>=0 || b.quarrel.foe!=kPlayerHome ||
       b.actor.falling() || !b.actor.clipState().looping)return false;
    const float in=std::fmax(A->ai_backread_m,b.thinks?b.npc->profile.eye:0.f),out=in+15;
    return length(player-b.actor.feet())>(b.parked?in:out);
}
// Whether one that waits finds its foe. Native 0x615D80: closer than nose_dist it always does; else within eye_dist, inside the
// cone of its eyes (eye_angX up and down, eye_angY to the sides) and with no wall between them. One that hears a sound turns
// round to it first; here it needs only the free line.
bool notices(const Actors* A,SourceBoss& b,const CharacterController& player,const CollisionQuery& collision) {
    const auto* think=A->original_ai.data()?A->original_ai.data()->think(b.npc->profile.think):nullptr;
    const Foe foe=foeOf(A,b.quarrel.foe,player,false);
    const bool home=foe.id==kPlayerHome;
    if(!think || !foe.alive || (home && A->player_unseen>0))return false;
    const Vec3 from=b.actor.feet(),way=foe.feet-from;
    const float far=length(way),radii=b.npc->radius+foe.radius,flat=std::sqrt(way.x*way.x+way.z*way.z);
    const float eye=think->sense[0],nose=think->sense[4];
    if(far<nose+radii)return true;
    const auto* ear=home?listener(b.npc->profile.think):nullptr;
    const bool heard=ear && hears(*ear,from,b.npc->radius,A->noise,foe.radius);
    const bool seen=far<=sightRange(eye,nose,home?player.combatSettings().sight:1.f,radii) &&
        std::atan2(std::fabs(way.y),flat)<=think->sense[1]*.5f*kDegree &&
        std::fabs(std::remainder(std::atan2(way.x,way.z)-b.actor.yaw(),360*kDegree))<=think->sense[2]*.5f*kDegree;
    if(!heard && !seen)return false;
    return !collision.valid() || !collision.blocked(from+Vec3(0,b.npc->height*.8f,0),foe.feet+Vec3(0,1.2f,0),CollisionFilter(),&b.sight_wall);
}
// Outside its fight a boss behind walls nobody sees through is not drawn, as an enemy that waits (updateWalled). It can
// be far larger than the wall, so it is hidden only once none of its volumes was seen twice in a row.
void lookFor(Actors* A,SourceBoss& b,const CollisionQuery& collision) {
    const BodyPart* parts=nullptr;
    const uint32_t count=b.actor.bodyParts(&parts);
    constexpr float kView=45;                            // the fog is solid before it
    if(!A->sight || !A->sight->ready() || !collision.valid() || !count || count>127 || b.bar>=0 || b.forced)b.walled=false,b.blind=0;
    else for(uint32_t k=0,rays=b.walled?8:4;k<count && rays;++k) {
        const BodyPart& part=parts[b.look++%count];
        if(b.blind<255)++b.blind;
        const Vec3 middle=(part.a+part.b)*.5f;
        if(length(middle-A->view_eye)>kView+part.radius+length(part.b-part.a)*.5f)continue;
        --rays;
        if(!A->sight->between(collision,A->view_eye,middle)){b.walled=false;b.blind=0;break;}
    }
    if(b.blind>=2*count && count)b.walled=true;
    A->world.setOccluded(b.actor.handle(),b.walled);
}
// The AI looks at spheres around its own dummies (AddObserveChrDmySphere): bit = slot, set with the player inside.
uint32_t observed(const Actors* A,const SourceBoss& b,const Vec3& player) {
    uint32_t mask=0;
    for(unsigned slot=0;slot<32;++slot) {
        uint32_t dummy;float radius;Vec3 at;
        if(!A->original_ai.observedSphere(b.ai.actor(),slot,&dummy,&radius) || !sourceBossPoint(A,b,int32_t(dummy),&at))continue;
        if(length(player-at)<=radius)mask|=1u<<slot;
    }
    return mask;
}
} // namespace

bool SourceBoss::createPart(int32_t id,uint8_t group,const PartDamageProfile& profile) {
    int i=0;
    while(i<part_count && parts[i].id!=id)++i;
    if(i==kMaxParts)return false;
    if(i==part_count)++part_count;
    PartDamageProfile p=profile;                         // its health grows with the body's (native 0x4E52C0)
    if(const auto* r=npc?map_encounter::rates(npc->key):nullptr)p.health=std::trunc(p.health*r->health);
    parts[i].id=id;parts[i].group=group;parts[i].damage.reset(p);
    return true;
}
const SourceBoss::Part* SourceBoss::part(int32_t id) const {
    for(int i=0;i<part_count;++i)if(parts[i].id==id)return &parts[i];
    return nullptr;
}
void SourceBoss::setBodies(uint8_t mask,bool on) {
    const auto* data=actor.data();
    if(!data)return;
    for(uint32_t i=0;i<data->body_volume_count;++i)if(data->body_volumes[i].flags>>8==mask)actor.setBodyPart(i,on);
}
bool SourceBoss::unseen() const {
    if(!stance_count || dead)return false;
    const auto now=actor.clipState();
    return now.clip>=0 && sourceActionFlag(*actor.data(),unsigned(now.clip),now.time,49);
}
bool SourceBoss::hurt(float damage,int volume,bool wearing) {
    const auto* data=actor.data();
    if(!data || dead || invincible || controller.hp()<=0)return false;
    const uint8_t group=volume>=0 && uint32_t(volume)<data->body_volume_count?uint8_t(data->body_volumes[volume].flags):0;
    float body=damage;
    for(int i=0;i<part_count && group;++i)if(parts[i].group==group)body=parts[i].damage.receive(damage);
    // Native 0x325A60: the one it refers to takes the blow first, then it does itself. What an effect wears away (0x349AB0)
    // passes on only as far as its own health goes. 0x320700: an immortal keeps one point.
    if(bearer && bearer!=this)bearer->hurt(wearing?std::fmin(body,immortal && controller.hp()<=1?0.f:controller.hp()):body,-1);
    const float before=controller.hp();
    const bool killed=controller.takeDamage(body,immortal?1.f:0.f);
    health.hit(before,controller.hp());
    startled|=!killed && unseen();
    noticed|=controller.hp()<before;
    return killed;
}
// An effect the script gives stays until the boss is whole again. The port knows what its attacks lose by it.
static void applyEffects(SourceBoss& b) {
    uint16_t muted=0;
    for(int i=0;i<b.effect_count;++i)
        if(const int group=map_encounter::mutedGroup(b.npc->key,b.effects[i]);group>=0)muted|=uint16_t(1u<<group);
    b.actor.muteAttacks(muted);
}
bool SourceBoss::hasEffect(uint32_t effect) const {
    return (effect && effect==stance) || (mending && mending->effect==effect) || std::find(effects,effects+effect_count,effect)!=effects+effect_count;
}
void SourceBoss::addEffect(uint32_t effect) {
    if(!npc || hasEffect(effect))return;
    if(set(effect)){changeSet(*this,effect);return;}
    if(effect_count==kMaxEffects)return;
    effects[effect_count++]=effect;applyEffects(*this);
}
void SourceBoss::removeEffect(uint32_t effect) {
    if(npc && effect && effect==stance){changeSet(*this,0);return;}
    const auto end=std::remove(effects,effects+effect_count,effect);
    if(end==effects+effect_count)return;
    effect_count=uint8_t(end-effects);applyEffects(*this);
}

uint32_t SourceBoss::ownClip(uint32_t clip) const {
    const auto* data=actor.data();
    if(clip==kDeathClip && dying)return dying;
    return data?setClip(*data,variant_offset!=~0u?variant_offset:own_offset,clip):clip;
}
bool SourceBoss::play(uint32_t clip,bool loop,float fade) {
    const uint32_t own=ownClip(clip);
    if(!actor.playClip(own,loop,fade))return false;
    asked=clip;played=own;
    return true;
}

bool createSourceBosses(Actors* A,const ProgressionState* progression) {
    releaseSourceBosses(A);
    const auto* roster=map_encounter::active();
    if(!roster || !roster->boss_count)return true;
    A->bosses=new(std::nothrow) SourceBoss[roster->boss_count];
    if(!A->bosses){logf("bosses: no memory for %lu",(unsigned long)roster->boss_count);return false;}
    A->boss_count=int(roster->boss_count);
    for(int i=0;i<A->boss_count;++i) {
        SourceBoss& b=A->bosses[i];
        b.row=&roster->bosses[i];b.npc=map_encounter::byKey(b.row->key);  // load() checked it
        b.prop=map_encounter::flags(b.row->key)&dsf::kEncounterProp;
        if(const auto* variant=sourceNpcVariant(b.row->key))b.own_offset=variant->offset;
        b.flies=map_encounter::flags(b.row->key)&dsf::kEncounterFlies;
        b.wild=b.row->flag && b.row->name<0 && !b.row->souls;
        b.gone=b.row->flag && progression && progression->flag(b.row->flag);
        b.dead=b.gone;b.present=!b.gone;
    }
    return true;
}
bool sourceBossModel(const Actors* A,const char* model) {
    for(int i=0;i<A->boss_count;++i)if(!A->bosses[i].gone && !std::strcmp(A->bosses[i].npc->model,model))return true;
    return false;
}
int sourceBossMinds(const Actors* A) {
    int n=0;
    for(int i=0;i<A->boss_count;++i)n+=!A->bosses[i].gone && !A->bosses[i].prop;
    return n;
}
void spawnSourceBosses(Actors* A,int model) {
    const auto& data=A->models[model].data;
    for(int k=0;k<A->boss_count;++k) {
        SourceBoss& b=A->bosses[k];
        if(b.gone || b.actor.active() || std::strcmp(b.npc->model,A->models[model].name))continue;
        const dsf::CharInstance* in=nullptr;
        for(uint32_t i=0;i<data.instance_count && !in;++i)
            if(!std::strcmp(data.instances[i].name,b.npc->part))in=&data.instances[i];
        if(!in || !b.actor.spawn(&A->world,&A->anim,&A->combat,model,vec3(in->pos),in->yaw)) {
            logf("boss %lu model=%s not placed: %s",(unsigned long)b.npc->key,b.npc->model,in?"no room":"no placement");
            continue;
        }
        b.home=vec3(in->pos);b.home_yaw=in->yaw;b.model=model;
        A->world.setName(b.actor.handle(),b.npc->part);
        SourceBossProfile p;
        p.hp=b.npc->profile.hp;p.turn_rate=(b.row->turn>0?b.row->turn:180.f)*kDegree;p.point_body_radius=b.npc->radius;
        p.standby=b.npc->profile.idle_clip && b.actor.hasClip(b.npc->profile.idle_clip)?b.npc->profile.idle_clip:kIdleClip;
        p.death=kDeathClip;p.dead_pose=kDeadPose;p.source_only=true;
        const bool ready=b.controller.configureSource(p);
        b.thinks=ready && !b.prop && b.ai.attachSource(A->original_ai,b.controller,world_maps::sceneName(map_encounter::active()->map),
                                                      b.npc->key,b.npc->profile.goal,b.npc->profile.think);
        if(b.thinks)b.ai.setAttackClips(3000,3029);
        else if(!b.prop)logf("boss %lu has no AI: %s",(unsigned long)b.npc->key,A->original_ai.error());
        b.top=b.npc->height;
        for(uint32_t i=0;i<data.body_volume_count;++i)b.top=std::fmax(b.top,std::fmax(data.body_volumes[i].a[1],data.body_volumes[i].b[1]));
        restart(A,b);
        logf("boss %lu model=%s hp=%.0f radius=%.2f height=%.2f clips=%lu bodies=%lu AI=%u goal=%lu",(unsigned long)b.npc->key,
             b.npc->model,p.hp,b.npc->radius,b.npc->height,(unsigned long)data.anim_count,(unsigned long)data.body_volume_count,
             unsigned(b.thinks),(unsigned long)b.npc->profile.goal);
    }
}
void resetSourceBosses(Actors* A) {
    for(int i=0;i<A->boss_count;++i) {
        SourceBoss& b=A->bosses[i];
        if(!b.actor.active())continue;
        b.dead|=!b.prop && b.controller.hp()<=0;   // it was falling: the fight is won
        const bool won=b.dead && b.row->flag && (!b.bearer || b.bearer->dead || b.bearer->controller.hp()<=0);
        if(!won)restart(A,b);
    }
    for(int i=0;i<A->boss_count;++i)A->bosses[i].immortal=false,A->bosses[i].bearer=nullptr;
}
void reviveSourceBoss(Actors* A,SourceBoss& b,const Vec3& feet,float yaw) {
    if(!b.actor.active() || b.gone)return;
    const bool on=b.ai_on;const auto request=b.event_request;
    restart(A,b);
    enableSourceBoss(b,on);b.event_request=request;
    placeSourceBoss(b,feet,yaw);
}
void releaseSourceBosses(Actors* A) {
    for(int i=0;i<A->boss_count;++i) {
        auto& b=A->bosses[i];
        if(b.thinks)logf("boss %lu AI: decisions=%lu interrupts=%lu/%lu error=%s",(unsigned long)b.npc->key,
                         (unsigned long)b.ai.decisions(),(unsigned long)b.ai.interruptResponses(),(unsigned long)b.ai.interruptCalls(),
                         b.ai.error()?b.ai.error():"none");
        b.actor.release();
    }
    delete[] A->bosses;
    A->bosses=nullptr;A->boss_count=0;
}

namespace {
// The pose begins: what it tells the scripts, and the clip a death takes from it.
void enterPose(SourceBoss& b,uint32_t clip) {
    const auto* pose=events::bossPose(clip);
    b.message=pose?pose->message:0;b.told=false;
    b.dying=pose && b.actor.hasClip(pose->death)?pose->death:0;
}
// The clip of the script leads on by itself. False: nothing follows it.
bool follow(Actors* A,SourceBoss& b,uint32_t clip,bool finished) {
    if(clip==events::kBossFall) {
        if(!finished)return true;
        // It fell from its place. Its body is far below: nothing of it is left to see.
        b.controller.reset(true);
        b.dead=true;b.forced=b.looping=false;b.actor.setHittable(false);A->world.setVisible(b.actor.handle(),false);
        logf("boss %lu fell to its death",(unsigned long)b.npc->key);
        return true;
    }
    const auto* pose=events::bossPose(clip);
    if(!pose)return false;
    const uint32_t next=pose->falls && b.actor.falling()?events::kBossFall:finished?pose->next:0;
    if(!next)return false;
    const auto* then=events::bossPose(next);
    if(!b.play(next,then && then->loops,.2f))return false;
    b.looping=then && then->loops;enterPose(b,next);
    return true;
}
}
// The nearest boss fighting on the same side: what Ornstein and Smough ask about each other.
static void partner(const Actors& A,const SourceBoss& b,AsylumDemonInput& in) {
    for(int i=0;i<A.boss_count;++i) {
        const SourceBoss& o=A.bosses[i];
        if(&o==&b || o.gone || o.prop || !o.fighting())continue;
        const float far=length(o.actor.feet()-b.actor.feet())-o.npc->radius-b.npc->radius;
        if(in.friend_known && far>=in.friend_distance)continue;
        in.friend_known=true;in.friend_feet=o.actor.feet();in.friend_distance=far;
    }
}
// The native approach goes over the navigation mesh. Here a boss walks straight, and one a wall stops asks for a way round.
// The search is the enemies' own sliced job: one at a time.
static constexpr float kColossal=20;
static constexpr int kBossNavOwner=0x4000;
static constexpr float kNewWay=3,kPassed=2,kStuck=1.5f,kNoWay=3,kResting=1,kOffMesh=8,kWidestBend=20;
static void dropRoute(Actors* A,int i,float pause=0) {
    SourceBoss& b=A->bosses[i];
    if(A->ai_nav_owner==kBossNavOwner+i)A->ai_nav_owner=-1;
    b.route_count=b.route_at=0;b.route_asked=false;b.held_up=-pause;
}
// Called for one on its way from `from` to `to`, before it moves. Afterwards route[route_at] is where to go next, if any.
static void findRoute(Actors* A,int i,const NavMesh& nav,NavQuery& query,const Vec3& from,const Vec3& to,float dt) {
    SourceBoss& b=A->bosses[i];
    b.pace=b.rested>0 || !(dt>0)?0:std::fmax(b.pace*.95f,length(from-b.was)/dt);
    b.was=from;b.rested=0;
    if((b.route_count || b.route_asked) && length(to-b.route_to)>kNewWay)dropRoute(A,i);
    if(b.route_count) {
        const auto flat=[&](const Vec3& p){const float x=p.x-from.x,z=p.z-from.z;return std::sqrt(x*x+z*z);};
        // One that turns slowly for its pace (c5250: 10 m/s, 30 degrees a second) would circle round a corner for ever.
        const float rate=std::fmax(b.row->turn*kDegree,.1f),bend=b.blocked?0:std::fmin(b.pace/rate,kWidestBend);
        while(b.route_at<b.route_count && flat(b.route[b.route_at])<kPassed+b.npc->radius+bend)++b.route_at;
        b.held_up=b.blocked?b.held_up+dt:0;
        if(b.route_at>=b.route_count)dropRoute(A,i);
        else if(b.held_up>kStuck+3.14159265f/rate)dropRoute(A,i,kNoWay);
        return;
    }
    if(!b.route_asked) {
        if(b.held_up<0)b.held_up=std::fmin(0.f,b.held_up+dt);
        if(!b.blocked || b.held_up<0 || A->ai_nav_owner>=0 || length(to-from)<kNewWay)return;
        NavFilter ways;NavLocateResult a,z;
        if(locateOnNavmesh(nav,from,2,4,kOffMesh,ways,&a)==NavLocate::None || locateOnNavmesh(nav,to,2,4,kOffMesh,ways,&z)==NavLocate::None ||
           query.beginPath(a.point,z.point,ways)!=NavStatus::InProgress){b.held_up=-kNoWay;return;}
        b.route_asked=true;b.route_to=to;A->ai_nav_owner=kBossNavOwner+i;A->boss_nav_search=true;
    }
    if(A->ai_nav_owner!=kBossNavOwner+i){dropRoute(A,i);return;}
    if(A->boss_nav_search){A->boss_nav_search=query.stepPath(48)==NavStatus::InProgress;return;}
    NavPath& path=A->taurus_nav_path;       // the upper Burg's own boss is never on a map with these
    const auto got=query.finishPathSliced(&path,8);
    if(got==NavStatus::InProgress)return;
    const Vec3 end=got==NavStatus::Success && path.point_count?path.points[path.point_count-1]:from;
    const bool nearer=got==NavStatus::Success && length(end-to)+kNewWay<length(from-to);
    logf("boss %lu goes round: result=%s partial=%u points=%lu length=%.1f to (%.1f %.1f %.1f)",(unsigned long)b.npc->key,navStatusString(got),
         unsigned(path.partial),(unsigned long)path.point_count,path.length,to.x,to.y,to.z);
    dropRoute(A,i,nearer?0:kNoWay);
    if(nearer)for(uint32_t p=1;p<path.point_count && b.route_count<SourceBoss::kMaxRoute;++p)b.route[b.route_count++]=path.points[p];
}
void updateSourceBossesBefore(Actors* A,const CharacterController& player,const NavMesh& nav,NavQuery& query,bool using_item,float dt) {
    int walking=-1;      // whose search went on in this frame
    for(int i=0;i<A->boss_count;++i) {
        SourceBoss& b=A->bosses[i];
        b.dt=dt;
        if(b.told)b.message=0;
        b.told=true;
        if(!b.placed() || b.gone)continue;
        auto clip=b.actor.clipState();
        const bool faded=(b.forced || b.dead) && clip.clip>=0 && sourceFadedOut(*b.actor.data(),unsigned(clip.clip),clip.time);
        if(faded)A->world.setVisible(b.actor.handle(),false);
        else if(b.faded && b.forced && b.present && !b.dead)A->world.setVisible(b.actor.handle(),true);   // a clip that fades in (the Four Kings' 6200)
        b.faded=faded;
        // One whose model is away follows its script's clip alone, by the root motion that stays.
        b.parked=b.asleep?!sourceBossCalled(b):parked(A,b,player.position());
        if(b.dead)continue;
        if(!b.parked){passEffects(A,b,clip,dt);clip=b.actor.clipState();}
        clip.anim_id=b.plainClip(clip.anim_id);
        const bool alive=b.prop || b.controller.hp()>0;
        if(b.forced) {
            // The script's clip holds the AI until it ends; a death ends it at once.
            if(alive && follow(A,b,clip.anim_id,clip.finished))continue;
            if(alive && (b.looping || !clip.finished))continue;
            b.forced=b.looping=b.drops=false;
            if(alive)b.dying=0;
            if(alive && b.controller.state()==AsylumDemonState::Standby)b.play(b.standby,true,.15f);
            else if(alive){b.ai.replan();b.controller.replanSource();}
        }
        if(b.prop) {
            if(b.controller.hp()<=0)killSourceBoss(A,b);        // health gone is death without a mind too (the bug of 1410802)
            else if(b.plainClip(b.actor.clipState().anim_id)!=b.standby && b.present && b.actor.hasClip(b.standby))b.play(b.standby,true,.15f);
            continue;
        }
        if(!alive && clip.anim_id!=kDeathClip && clip.anim_id!=kDeadPose) {
            b.actor.stopAttacks();b.actor.setAttacksEnabled(false);b.actor.setHittable(false);
            b.play(kDeathClip,false,.08f);
            logf("boss %lu dies: clip %lu -> %lu",(unsigned long)b.npc->key,(unsigned long)clip.anim_id,(unsigned long)kDeathClip);
            continue;
        }
        if(b.parked)continue;
        // The only effect that lets a boss flinch is the one it wears unseen (SpEffect 5162: every damage level counts as 3).
        // That clip gives the other set back.
        if(b.startled) {
            b.startled=false;
            if(!b.forced && forceSourceBoss(A,b,kFlinchClip,false)>0) {
                b.ai.replan();b.controller.replanSource();
                logf("boss %lu startled: clip %lu",(unsigned long)b.npc->key,(unsigned long)b.actor.clipState().anim_id);
                continue;
            }
        }
        const bool waiting=b.controller.state()==AsylumDemonState::Standby;
        if(waiting && b.ai_on && b.thinks && b.noticed)
            b.controller.resumeSourceEncounter();   // the script's order (enableSourceBoss) does not wait for that
        else if(waiting) {
            // Its AI is off or missing: it stands there and can be hurt.
            if(clip.anim_id!=b.standby)b.play(b.standby,true,.15f);
            b.actor.setAttacksEnabled(false);b.actor.setHittable(!b.invincible);
            continue;
        }
        const Foe foe=foeOf(A,b.quarrel.foe,player,using_item);
        const Vec3 feet=foe.feet,from=b.actor.feet(),gap=feet-from;
        AsylumDemonInput in;
        in.dt=dt;in.boss_feet=from;in.boss_yaw=b.actor.yaw();in.player_feet=feet;
        in.player_alive=foe.alive;in.player_in_arena=b.ai_on;
        in.clip_id=clip.anim_id;in.clip_time=clip.time;in.clip_finished=clip.finished;
        in.health_ratio=b.controller.hp()/b.controller.maxHp();
        in.target_distance_known=sourceAttackDistance(gap,b.npc->radius,foe.radius,in.target_distance);
        in.target_distance_xz=std::fmax(0.f,std::sqrt(gap.x*gap.x+gap.z*gap.z)-b.npc->radius-foe.radius);
        in.source_combo=clip.clip>=0 && sourceActionFlag(*b.actor.data(),unsigned(clip.clip),clip.time,23);
        if(Vec3 to;b.controller.sourceMovementTarget(feet,&to)) {
            findRoute(A,i,nav,query,from,to,dt);
            if(A->ai_nav_owner==kBossNavOwner+i)walking=i;
        }
        else if((b.rested+=dt)>kResting && b.route_count)dropRoute(A,i);
        in.attack_hit=b.hit;b.hit=false;in.movement_blocked=b.blocked && !b.route_count && !b.route_asked;
        in.backstep_available=b.actor.hasClip(701);in.step_clips=stepClips(b.actor);in.run_available=b.actor.hasClip(500);
        in.sides_available=b.actor.hasClip(201) && b.actor.hasClip(202) && b.actor.hasClip(203);
        in.player_attacking=foe.id==kPlayerHome?A->attack.swing>=0:foe.attacking;
        in.player_attack_serial=foe.serial;in.player_using_item=foe.using_item;
        in.source_event_request=b.event_request;
        in.source_home_known=b.nest_set;in.source_home=b.nest;
        in.observe_mask=observed(A,b,feet);
        partner(*A,b,in);
        in.stances=b.stances;in.stance_count=b.stance_count;in.stance=b.stance;
        in.effects={b.effects,b.effect_count};in.target_effects={foe.effects,foe.effect_count};
        b.world.actors=A;b.world.self=kSourceBossLockId+i;
        b.world.nav=&nav;b.world.feet=from;b.world.player=feet;b.world.yaw=in.boss_yaw;b.world.player_yaw=foe.yaw;
        b.ai.setWorld(&b.world,AiWorld::query);
        b.ai.advance(dt);
        auto& cmd=b.command;
        cmd=b.controller.update(in);
        Vec3 destination;
        if(b.controller.sourceMovementTarget(feet,&destination)) {
            // Along a wall contact, at the source turn rate; collision stays authoritative.
            const bool round=b.route_count>0;
            Vec3 heading=(round?b.route[b.route_at]:destination)-from;heading.y=0;
            const float into=dot(heading,b.wall_normal);
            const bool wall=b.blocked && into<0;
            if(wall || round) {
                if(wall)heading=heading-b.wall_normal*into;
                const float most=b.row->turn*kDegree*dt;
                if(dot(heading,heading)>0)
                    cmd.turn=std::clamp(std::remainder(std::atan2(heading.x,heading.z)-in.boss_yaw,6.283185307f),-most,most);
            }
        }
        if(cmd.stop_attacks || cmd.interrupt!=AsylumBossInterrupt::None)b.actor.stopAttacks();
        b.actor.setAttacksEnabled(cmd.enable_attacks);
        b.actor.setHittable(cmd.enable_hittable && !b.invincible);
        if(cmd.play_clip) {
            const bool ok=b.play(cmd.clip_id,cmd.loop,cmd.fade);
            logf("boss %lu clip %lu -> %lu ok=%u %s goal=%lu hp=%.0f",(unsigned long)b.npc->key,(unsigned long)clip.anim_id,
                 (unsigned long)cmd.clip_id,unsigned(ok),asylumDemonStateName(b.controller.state()),
                 (unsigned long)b.controller.sourceGoal(),b.controller.hp());
        }
        if(cmd.victory){b.dead=true;b.actor.setHittable(false);logf("boss %lu dead",(unsigned long)b.npc->key);}
        if(b.ai.error() && !b.error){b.error=true;logf("boss %lu unsupported action: %s",(unsigned long)b.npc->key,b.ai.error());}
    }
    if(const int owner=A->ai_nav_owner-kBossNavOwner;owner>=0 && owner<A->boss_count && owner!=walking)dropRoute(A,owner);   // it died, sleeps or does something else
}
// What a fall did to it. One the script keeps alive cannot stay below: it is back at its place.
static void afterFall(Actors* A,SourceBoss& b,const BossFrameResult& moved,const Vec3& before,const MapFallTriggers& lethal) {
    const float loss=bossFallLoss(lethal,b.actor,moved,before,map_encounter::flags(b.npc->key));
    if(!(loss>0) || b.controller.hp()<=0 || (b.forced && b.plainClip(b.actor.clipState().anim_id)==events::kBossFall))return;
    const float height=std::fmax(moved.landed,b.actor.fallHeight());
    if(loss<1)b.hurt(b.controller.maxHp()*loss,-1);
    else if(b.invincible || b.immortal || b.prop)b.actor.setPlacement(b.home,b.home_yaw);
    else {
        const float had=b.controller.hp();
        b.controller.killByEnvironment();b.health.hit(had,0);b.forced=b.looping=b.drops=false;
        b.actor.stopAttacks();b.actor.setAttacksEnabled(false);b.actor.setHittable(false);
    }
    logf("boss %lu fell %.1f m, loses %.2f of its health: %.0f left",(unsigned long)b.npc->key,height,loss,b.controller.hp());
}
void updateSourceBossesAfter(Actors* A,const CharacterController& player,const CollisionQuery& collision,const MapFallTriggers& lethal) {
    const UprightBody body{player.position(),player.settings().radius,player.settings().height};
    ++A->boss_frame;
    for(int i=0;i<A->boss_count;++i) {
        SourceBoss& b=A->bosses[i];
        if((b.dead || b.gone) && b.walled)b.walled=false,A->world.setOccluded(b.actor.handle(),b.asleep);
        if(b.dead && b.actor.active() && b.actor.falling() && b.present)A->world.setVisible(b.actor.handle(),false); // it died in the air
        if(!b.placed() || b.dead || b.gone || b.parked)continue;
        BossMoveInput move;
        move.ground_radius=b.npc->radius;move.clip_space_root=true;
        // The Hydra fights at 165 m, far beyond the fog: nothing reaches it there, and posing its 97 volumes costs 2 ms.
        move.body_volumes=b.bar>=0 || b.quarrel.foe!=kPlayerHome || A->ai_backread_m<=0 || (A->boss_frame+unsigned(i))%8==0 ||
            length(player.position()-b.actor.feet())<A->ai_backread_m+15;
        if(!b.asleep)lookFor(A,b,collision);
        if(b.prop || (!b.forced && b.controller.state()==AsylumDemonState::Standby)) {
            // Where the script put it; the update still places its body volumes.
            move.root_motion=b.prop && b.forced;move.follow_ground=false;
            b.actor.update(nullptr,CollisionFilter(),move);
            if(b.thinks && b.ai_on && !b.noticed && (A->boss_frame+unsigned(i))%5==0)b.noticed=notices(A,b,player,collision);
            continue;
        }
        // Native 0x32DA80: a flying character has no weight unless its clip gives it some, and a clip can take any other's.
        // Then the clip alone moves it, and with kNoMapCollision through the map's walls and floors too (0x33E390).
        const auto clip=b.actor.clipState();
        const auto flag=[&](int32_t f){return clip.clip>=0 && sourceActionFlag(*b.actor.data(),unsigned(clip.clip),clip.time,f);};
        move.follow_ground=move.fall_on_unsupported=!b.drops && !flag(kNoGravity) && (!b.flies || flag(kGravity));
        // The navigation mesh says where its way goes: the rocks at the edges do not stop c5250, 60 m tall on a body of 0.5 m,
        // and under one of them it does not fall.
        if(b.top>kColossal){move.walls=!b.route_count;move.fall_on_unsupported=false;}
        move.fall_dt=b.dt;move.gravity=player.settings().gravity;move.terminal_speed=player.settings().terminal_speed;
        // A boss the player can stand under is not stopped by them: its limbs push instead.
        if(b.npc->radius<=kLargeBody){move.bodies=&body;move.body_count=1;}
        move.turn=b.forced?0:b.command.turn;
        if(b.actor.falling()){move.root_motion=false;move.turn=0;}
        move.keep_to_floor=!b.forced && clip.clip>=0 && bossWalks(b.plainClip(clip.anim_id));
        const Vec3 before=b.actor.feet();
        const auto result=b.actor.update(collision.valid() && !flag(kNoMapCollision)?&collision:nullptr,CollisionFilter(),move);
        b.blocked=result.move.blocked;b.wall_normal=result.move.wall_normal;
        afterFall(A,b,result,before,lethal);
        if(b.actor.attacksEnabled())fire(A,b,foeOf(A,b.quarrel.foe,player,false).feet+Vec3(0,.9f,0));
    }
}

void scaleSourceBoss(SourceBoss& b,int phantoms) {
    const float rate=kPhantomHealthRate[std::clamp(phantoms,0,3)];
    if(b.prop || b.dead || rate==b.health_rate)return;
    b.controller.scaleHealth(rate/b.health_rate);b.health_rate=rate;
    logf("boss %lu health x%.1f for %d phantoms: %.0f",(unsigned long)b.npc->key,rate,phantoms,b.controller.maxHp());
}
SourceBoss* sourceBossOfEntity(Actors* A,int32_t entity) {
    for(int i=0;i<A->boss_count;++i)if(A->bosses[i].npc->entity==entity)return &A->bosses[i];
    return nullptr;
}
SourceBoss* sourceBossOfCombatant(const Actors* A,int combatant) {
    for(int i=0;i<A->boss_count && combatant>=0;++i)
        if(A->bosses[i].actor.active() && A->bosses[i].actor.combatant()==combatant)return &A->bosses[i];
    return nullptr;
}
SourceBoss* sourceBossOfLock(const Actors* A,int id) {
    const int i=id-kSourceBossLockId;
    return i>=0 && i<A->boss_count && A->bosses[i].actor.active()?&A->bosses[i]:nullptr;
}
void showSourceBoss(Actors* A,SourceBoss& b,bool on) {
    if(!b.actor.active() || b.present==on)return;
    b.present=on;
    A->world.setVisible(b.actor.handle(),on && !b.dead);
    b.actor.setHittable(on && !b.dead && !b.invincible);
    if(!on){b.actor.cancelAttacks();b.forced=b.looping=b.drops=false;}
}
float forceSourceBoss(Actors* A,SourceBoss& b,uint32_t clip,bool loop) {
    if(!b.actor.active() || b.dead)return 0;
    const auto& data=*b.actor.data();
    const int index=animationIndex(data,b.ownClip(clip));
    if(index<0)return 0;
    const float seconds=data.anims[index].duration;
    if(!b.present)return seconds;
    b.actor.stopAttacks();
    if(!b.play(clip,loop,.1f))return 0;
    enterPose(b,clip);
    Vec3 way;
    b.drops=rootMotionDelta(data,uint32_t(index),0,seconds,&way) && std::fabs(way.y)>kLeavesFloor;
    b.forced=true;b.looping=loop;
    A->world.setVisible(b.actor.handle(),true);
    return seconds;
}
void placeSourceBoss(SourceBoss& b,const Vec3& feet,float yaw) {
    if(b.actor.active())b.actor.setPlacement(feet,yaw);
}
void enableSourceBoss(SourceBoss& b,bool on) {
    b.ai_on=on;
    if(on && b.thinks)b.controller.resumeSourceEncounter();
    if(on && b.looping)b.forced=b.looping=b.drops=false;
}
void sleepSourceBoss(Actors* A,SourceBoss& b,bool asleep) {
    if(!b.actor.active() || b.asleep==asleep)return;
    b.asleep=asleep;b.walled=false;b.blind=0;
    if(asleep)b.actor.stopAttacks();
    A->anim.setForcedLod(b.actor.animation(),asleep?3:0);   // 0: volumes and windows need the pose of every frame
    A->world.setOccluded(b.actor.handle(),asleep);
}
bool sourceBossCalled(const SourceBoss& b) {
    return b.placed() && !b.dead && (b.bar>=0 || (b.forced && !b.looping) || b.actor.falling());
}
// ResetAnimation: the clip ends here, and with it the attack.
void haltSourceBoss(SourceBoss& b) {
    if(!b.actor.active() || b.dead)return;
    b.forced=b.looping=b.drops=false;
    b.actor.stopAttacks();
    if(b.prop || b.controller.state()==AsylumDemonState::Standby)b.play(b.standby,true,0);
    else {b.ai.replan();b.controller.replanSource();}
}
void killSourceBoss(Actors* A,SourceBoss& b) {
    if(b.dead)return;
    b.dead=true;b.bar=-1;b.forced=b.looping=false;
    if(!b.actor.active())return;
    b.controller.reset(true);
    b.actor.cancelAttacks();b.actor.setHittable(false);
    if(!b.present || !b.play(kDeathClip,false,.08f))A->world.setVisible(b.actor.handle(),false);
}
bool sourceBossPoint(const Actors* A,const SourceBoss& b,int32_t dummy,Vec3* out) {
    const auto* data=b.actor.data();
    if(!data)return false;
    const PoseSource pose{&A->anim,b.actor.animation(),nullptr};
    for(uint32_t i=0;i<data->dummy_count;++i)
        if(data->dummies[i].ref_id==dummy)return dummyWorldPosition(*data,i,pose,b.actor.worldMatrix(),out);
    return false;
}
uint32_t sourceBossBodies(const SourceBoss& b,const Vec3& player,Body* out,uint32_t most) {
    if(!b.placed() || b.dead || b.prop || b.controller.hp()<=0 || !most)return 0;
    if(b.npc->radius<=kLargeBody){out[0]={b.actor.feet(),b.npc->radius,b.npc->height};return 1;}
    const BodyPart* parts;const uint32_t count=b.actor.bodyParts(&parts);
    float far[8];uint32_t n=0;
    most=std::min<uint32_t>(most,8);
    for(uint32_t i=0;i<count;++i) {
        const auto& p=parts[i];
        const Vec3 way=p.b-p.a;
        if(std::min(p.a.y,p.b.y)-p.radius>player.y+kPlayerHeight || std::max(p.a.y,p.b.y)+p.radius<player.y)continue;
        // Its point nearest to the player, seen from above.
        const float flat=way.x*way.x+way.z*way.z;
        const float t=flat>0?std::clamp(((player.x-p.a.x)*way.x+(player.z-p.a.z)*way.z)/flat,0.f,1.f):0.f;
        const Vec3 at=p.a+way*t;
        if(at.y-p.radius>player.y+kPlayerHeight || at.y+p.radius<player.y)continue;
        const float d=std::sqrt((at.x-player.x)*(at.x-player.x)+(at.z-player.z)*(at.z-player.z))-p.radius;
        if(d>kLimbReach)continue;
        uint32_t to=n;
        while(to && far[to-1]>d)--to;
        if(to==most)continue;
        if(n<most)++n;
        for(uint32_t k=n-1;k>to;--k)far[k]=far[k-1],out[k]=out[k-1];
        far[to]=d;out[to]={Vec3(at.x,player.y,at.z),p.radius,kPlayerHeight};
    }
    return n;
}
bool sourceBossEvent(const SourceBoss& b,uint32_t type,int32_t id) {
    if(id && b.message==id)return true;
    const auto clip=b.actor.active()?b.actor.clipState():BossClipState();
    return clip.clip>=0 && clipEventNow(*b.actor.data(),clip.clip,clip.time,b.dt,type,id);
}
bool clipEventNow(const CharacterData& data,int clip,float time,float dt,uint32_t type,int32_t id) {
    if(clip<0)return false;
    uint32_t count;const auto* events=clipEvents(data,clip,&count);
    for(uint32_t i=0;i<count;++i) {
        int32_t first;std::memcpy(&first,events[i].params,4);
        // Since the frame before: an event of two frames is not lost when frames are long.
        if(events[i].type==type && first==id && time>=events[i].start && time-dt<events[i].end)return true;
    }
    return false;
}
} // namespace ds::runtime
