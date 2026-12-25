// The skeletons of a living necromancer (SpEffect 5451, stateInfo 143): enemyCommon.esd lets one that has no health left fall
// apart (6100) instead of dying, lie (6110) while SpEffect 5452 lasts and rise whole (6120, SpEffect 5450). A blow "versus
// divine" ends it at once, the death of its necromancer (event 11305100 takes 5451 away) lets one that lies perish (6130).
// KB gameplay_semantics 359; the times are the TAE's of c2900.
#include "actor_integration.h"
namespace ds::runtime {
using namespace ds::app;
namespace {
constexpr uint32_t kFallApart=6100,kLie=6110,kRise=6120,kPerish=6130;
constexpr float kShutFrom=.8f;     // of 6100: no lock holds it (no blow counts either: its last point of health stays)
constexpr float kLies=5;           // SpEffect 5452, given until the end of 6100
constexpr float kWhole=2.2f;       // of 6120: SpEffect 5450
constexpr float kOpen=2.5f;        // of 6120: blows reach it again
constexpr float kHold=1;           // seconds of `react` kept ahead, so that nothing else moves it

float part(Actors* A,Actor& a,Actor::Revival next,uint32_t clip,bool loop) {
    const auto& c=A->models[a.model].data;const int index=animationIndex(c,actorAnimationId(a,c,clip));
    AnimPlayParams p;p.loop=loop?AnimLoop::Loop:AnimLoop::Once;p.fade=.1f;
    if(index<0 || !A->anim.play(A->world.animation(a.ch),index,p))return 0;
    a.revival=next;a.revival_time=0;a.react=kHold;
    return c.anims[index].duration;
}
float length(const Actors* A,const Actor& a,uint32_t clip) {
    const auto& c=A->models[a.model].data;const int index=animationIndex(c,actorAnimationId(a,c,clip));
    return index<0?0:c.anims[index].duration;
}
void close(Actors* A,Actor& a,bool shut) {
    if(a.shut==shut)return;
    a.shut=shut;A->combat.setEnabled(a.combat,a.touchable());
}
}
void advanceRevivals(Actors* A,ProgressionState& progression,const WorldCollision& collision,float dt) {
    for(int i=0;i<A->actor_count;++i) {
        Actor& a=A->actors[i];
        if(!(a.nature&gameplay::weapon_versus::Undying) || !a.aliveForGameplay())continue;
        const int ai=enemyAiForActor(A,i);
        a.revival_time+=dt;
        switch(a.revival) {
        case Actor::Revival::None:
            if(a.unbound || a.health>1 || a.critical_reserved || a.held || (ai>=0 && A->enemy_ai[ai].fall.active))break;
            A->npc_attacks.interrupt(i);endNpcSwing(A,a);A->world.setExternalSkinMatrices(a.ch,nullptr,0);
            a.ailments.reset();
            if(!part(A,a,Actor::Revival::Falls,kFallApart,false)){a.unbound=true;logf("skeleton %ld has no clip %lu: it dies",long(a.progression_key),(unsigned long)kFallApart);break;}
            if(ai>=0)A->enemy_ai[ai].guard_reacting=false;
            logf("skeleton %ld falls apart",long(a.progression_key));
            break;
        case Actor::Revival::Falls:
            a.react=kHold;
            if(a.revival_time>=kShutFrom)close(A,a,true);
            if(a.revival_time>=length(A,a,kFallApart))part(A,a,Actor::Revival::Lies,kLie,true);
            break;
        case Actor::Revival::Lies:
            a.react=kHold;
            if(a.unbound && !a.immortal) {
                const auto blow=receiveNpcBlow(A,i,a.health+1,NpcFlinch::None,progression,collision);
                part(A,a,Actor::Revival::None,kPerish,false);a.react=0;
                logf("skeleton %ld perishes with its necromancer, souls=%lu",long(a.progression_key),(unsigned long)blow.reward);
            } else if(a.revival_time>=kLies)part(A,a,Actor::Revival::Rises,kRise,false);
            break;
        case Actor::Revival::Rises: {
            const float before=a.health,whole=length(A,a,kRise);
            if(a.revival_time>=kWhole && a.revival_time-dt<kWhole){a.health=a.max_health;a.health_feedback.hit(before,a.health);}
            if(a.revival_time>=kOpen)close(A,a,false);
            if(a.revival_time<whole){a.react=kHold;break;}
            close(A,a,false);
            a.revival=Actor::Revival::None;a.react=dt*.5f;    // the idle and its AI from the next frame
            logf("skeleton %ld stands again",long(a.progression_key));
        }
        }
    }
}
}
