#pragma once
#include "../../engine/anim/animation.h"
#include "../../engine/core/finite.h"

namespace ds::gameplay {
// Idle/locomotion requests are repeated while a state remains active. Calling
// play() every frame resets the source clock, crossfade and time-zero TAE cues.
// Attack/action restarts deliberately continue to call AnimationSystem::play.
inline bool playActorLoop(AnimationSystem& animation,AnimHandle handle,int clip,float fade) {
    if(clip<0)return false;
    if(animation.clip(handle)==clip && animation.state(handle)==AnimState::Playing)return true;
    AnimPlayParams params;params.loop=AnimLoop::Loop;params.fade=fade;
    return animation.play(handle,clip,params);
}
// Movement must be admitted only after this succeeds. On a broken asset use a
// real idle clip while stationary; if idle is also absent, stop the stale clock.
inline bool playActorLocomotion(AnimationSystem& animation,AnimHandle handle,int clip,int idle,float fade) {
    if(playActorLoop(animation,handle,clip,fade))return true;
    if(!playActorLoop(animation,handle,idle,fade))animation.stop(handle);
    return false;
}
// Travel authored in the same root-locked clip interval the animation clock will
// consume. Navigation supplies heading/collision; it must not invent a stride speed.
// No fallback distance is available for missing root data.
inline bool actorLocomotionDistance(const CharacterData& data,int clip,float time,float elapsed,float* distance) {
    if(!distance)return false;
    *distance=0;
    if(clip<0 || uint32_t(clip)>=data.anim_count || !isFinite(time) || !isFinite(elapsed) || elapsed<0)return false;
    const auto& source=data.anims[clip];
    const float duration=source.duration;
    if(!(source.flags&dsf::kAnimRootLocked) || !(duration>0) || !isFinite(duration))return false;
    time=std::fmod(time,duration);if(time<0)time+=duration;
    const float end=time+elapsed;if(!isFinite(end))return false;
    Vec3 delta;
    if(end<=duration) {
        if(!rootMotionDelta(data,uint32_t(clip),time,end,&delta))return false;
    } else {
        Vec3 tail,cycle,head;
        if(!rootMotionDelta(data,uint32_t(clip),time,duration,&tail) ||
           !rootMotionDelta(data,uint32_t(clip),0,duration,&cycle) ||
           !rootMotionDelta(data,uint32_t(clip),0,std::fmod(end,duration),&head))return false;
        delta=tail+cycle*(std::floor(end/duration)-1)+head;
    }
    *distance=std::sqrt(delta.x*delta.x+delta.z*delta.z);
    return isFinite(*distance);
}
} // namespace ds::gameplay
