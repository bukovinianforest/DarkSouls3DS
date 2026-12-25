// Enemies that step off a ledge of their way: the navmesh's Wall polygons are open to every character of the original (native
// 0x606B90), which then falls like any body (enemyCommon.esd machine 0: 123 = clip 7060, 124 = 7061 until the floor, 125 =
// 7062; most creatures lack the three and keep the clip they play) and is hurt by the height (EnemyIns 0x348D30 -> 0x2DD920). KB gameplay_semantics 295, 296.
#include "actor_integration.h"
#include "engine/core/finite.h"
#include "gameplay/progression/map_encounters.h"
#include <cmath>
namespace ds::runtime {
using namespace ds::app;
namespace {
constexpr float kGravity=18,kTerminal=25;                       // as the player's (CharacterController)
constexpr float kDeepest=30,kLongest=8;                         // out of the world: the player's port rule (KB 76)
constexpr uint32_t kFallStart=7060,kFallLoop=7061,kFallLand=7062;

float fallLoss(float height,uint32_t flags) {
    if(height<5)return 0;
    if(height>=20)return 1;
    const float share=flags&dsf::kEncounterNoFall?0.f:flags&dsf::kEncounterSoftFall?.25f:1.f;
    return share>0?std::pow(height/15,1.8f)*share:0;
}
bool playFall(Actors* A,const Actor& a,uint32_t clip,bool loop,float fade) {
    const auto& c=A->models[a.model].data;const int index=animationIndex(c,actorAnimationId(a,c,clip));
    AnimPlayParams p;p.loop=loop?AnimLoop::Loop:AnimLoop::Once;p.fade=fade;
    return index>=0 && A->anim.play(A->world.animation(a.ch),index,p);
}
// The body of a falling character along `step`: walls and slopes too steep to stand on turn it aside, and its way with it.
Vec3 slideFall(const CollisionQuery& query,Vec3 feet,Vec3 step,Vec3* way) {
    constexpr float kRadius=.25f,kSkin=.01f;
    for(int i=0;i<4 && dot(step,step)>1e-8f;++i) {
        CollisionHit hit;const Vec3 low=feet+Vec3(0,kRadius+kSkin,0);
        if(!query.sweepCapsule(low,low+Vec3(0,.9f,0),kRadius,step,CollisionFilter(),&hit))return feet+step;
        const float into=dot(step,hit.normal),going=dot(*way,hit.normal);
        feet+=step*hit.fraction+hit.normal*(hit.start_penetrating?hit.penetration+kSkin:kSkin*.1f);
        step=step*(1-hit.fraction);
        if(into<0)step-=hit.normal*(into*(1-hit.fraction));
        if(going<0){*way-=hit.normal*going;way->y=0;}
    }
    return feet;
}
}
NavFilter enemyWays(const Actor& a) {
    NavFilter filter;filter.allow_ladder=filter.allow_drop=filter.allow_unknown=false;
    if(!map_encounter::byKey(a.progression_key))return filter;   // a hand-written map's
    const uint32_t flags=map_encounter::flags(a.progression_key);
    if(!(flags&dsf::kEncounterWays))return filter;
    filter.allow_drop=flags&dsf::kEncounterDrops;
    if(!(flags&dsf::kEncounterNavEdge))filter.exclude|=kNavFlagEdge;
    if(!(flags&dsf::kEncounterNavLargeSpace))filter.exclude|=kNavFlagLargeSpace;
    if(!(flags&dsf::kEncounterNavInSideWall))filter.exclude|=kNavFlagInsideWall;
    if(flags&dsf::kEncounterNavHole)filter.exclude&=~kNavFlagHole;
    return filter;
}
void startEnemyFall(Actors* A,EnemyAiRuntime& ai,const Vec3& feet,const Vec3& way) {
    Actor& a=A->actors[ai.actor];
    ai.fall.active=true;ai.fall.from=feet.y;ai.fall.speed=ai.fall.seconds=0;ai.fall.way=way;
    ai.path_valid=false;ai.path_phase=0;ai.replan=0;ai.stuck=ai.body_hold=0;
    A->world.setPosition(a.ch,feet);
    playFall(A,a,kFallStart,false,.05f);
    logf("AI fall entity=%ld from=(%.2f %.2f %.2f)",long(a.progression_key),feet.x,feet.y,feet.z);
}
void advanceEnemyFalls(Actors* A,ProgressionState& progression,const WorldCollision& collision,const CollisionQuery& query,float dt) {
    for(int n=0;n<A->enemy_ai_count;++n) {
        auto& ai=A->enemy_ai[n];auto& fall=ai.fall;
        if(!fall.active || !(dt>0))continue;
        const int index=ai.actor;Actor* a=index>=0 && index<A->actor_count?&A->actors[index]:nullptr;CharTransform t;
        if(!a || !a->ch || !A->world.getTransform(a->ch,&t)){fall.active=false;continue;}
        if(a->critical_reserved)continue;
        fall.seconds+=dt;fall.speed=std::fmin(kTerminal,fall.speed+kGravity*dt);
        const float down=fall.speed*dt;Vec3 feet=t.position;GroundHit floor;
        // Not the ledge it has just left: a floor counts from where the feet were in this step.
        bool landed=query.groundQuery(feet,.02f,down+.02f,0,&floor) || (fall.seconds>.2f && query.groundQuery(feet,.02f,down+.02f,.15f,&floor));
        if(landed)feet.y=floor.height;
        else {
            const Vec3 to=slideFall(query,feet,fall.way*dt-Vec3(0,down,0),&fall.way);
            // At rest on a face too steep to walk on, between two of them say: the way leads it on from there.
            landed=fall.seconds>.2f && feet.y-to.y<down*.05f && length(to-feet)<.01f;
            feet=to;
        }
        A->world.setPosition(a->ch,feet);
        const float height=fall.from-feet.y;const bool alive=a->aliveForGameplay() && a->health>0;
        if(!landed && height<kDeepest && fall.seconds<kLongest) {
            const int clip=A->anim.clip(A->world.animation(a->ch));const auto& c=A->models[a->model].data;
            if(alive && a->react<=0 && clip>=0 && c.anims[clip].id%10000==kFallStart &&
               A->anim.time(A->world.animation(a->ch))>=c.anims[clip].duration)playFall(A,*a,kFallLoop,true,.05f);
            continue;
        }
        fall.active=false;fall.way=Vec3();
        if(!alive)continue;
        const float loss=landed?fallLoss(height,map_encounter::flags(a->progression_key))*a->max_health:a->max_health,before=a->health;
        logf("AI fall entity=%ld ends height=%.2f landed=%u source_HP=%.2f HP=%.2f at=(%.2f %.2f %.2f)",long(a->progression_key),height,
             unsigned(landed),loss,before,feet.x,feet.y,feet.z);
        if(loss>0) {
            if(a->left(loss)>0)a->health=a->left(loss);
            else receiveNpcBlow(A,index,loss,NpcFlinch::None,progression,collision);
            a->health_feedback.hit(before,a->health);
        }
        if(a->health>0 && a->react<=0 && playFall(A,*a,kFallLand,false,.2f)) {
            const auto& c=A->models[a->model].data;
            a->react=c.anims[A->anim.clip(A->world.animation(a->ch))].duration;
        }
    }
}
}
