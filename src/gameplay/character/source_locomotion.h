#pragma once
#include "character_controller.h"
#include "locomotion_source_tables.h"
#include "../../engine/anim/character.h"
#include <cstring>
#include "../../engine/core/finite.h"

namespace ds::gameplay {
// Reuses the controller's bounded sampled-root path and CharacterData ownership.
// No key copy, animation instance, event side effect or allocation occurs here.
inline bool bindSourceLocomotion(const CharacterData& data,CharacterController& player,
                                 unsigned weight,bool two_hand,uint32_t* missing=nullptr) {
    const locomotion_source::Family* family=nullptr;
    for(const auto& f:locomotion_source::kFamilies)if(f.weight==weight)family=&f;
    if(!family)return false;
    CharacterController::LocomotionClip clips[9]{};
    const unsigned count=family->sprint<0?4:9;
    for(unsigned slot=0;slot<count;++slot) {
        if(slot>=4 && slot<8 && family->dash[slot-4]<0)continue;
        const uint32_t id=uint32_t(slot<4?family->walk[slot]:slot<8?family->dash[slot-4]:family->sprint)+(two_hand?100000u:0u);
        const dsf::CharAnim* source=nullptr;unsigned index=0;
        for(unsigned i=0;i<data.anim_count;++i)if(data.anims[i].id==id){source=data.anims+i;index=i;break;}
        if(missing)*missing=id;
        if(!source || !(source->flags&dsf::kAnimLooping) || !(source->flags&dsf::kAnimRootLocked))return false;
        Vec3 total;
        if(!rootMotionDelta(data,index,0,source->duration,&total))return false;
        const float length=std::sqrt(total.x*total.x+total.z*total.z);
        if(!ds::isFinite(length) || length<=.05f)return false;
        auto& c=clips[slot];c.id=id;c.duration=source->duration;c.stamina.bound=true;
        for(int i=0;i<c.kMaxSamples;++i) {
            Vec3 d;
            if(!rootMotionDelta(data,index,0,c.duration*float(i)/float(c.kMaxSamples-1),&d))return false;
            c.distance[i]=(d.x*total.x+d.z*total.z)/length;
        }
        const dsf::TaeEvent* events=characterClipEvents(data,index);
        if(source->event_count && !events)return false;
        for(unsigned i=0;i<source->event_count;++i) {
            const auto& e=events[i];
            if(e.type!=225)continue;
            const float start=std::fmax(0.f,e.start),end=std::fmin(c.duration,e.end);
            if(start>=end)continue; // original TAE windows may extend beyond a short loop
            if(c.stamina.count>=c.stamina.kMaxWindows)return false;
            c.stamina.windows[c.stamina.count++]={start,end,e.params[0]};
        }
        // All reviewed superDash clips suppress regen over their complete cycle.
        if(slot==8 && family->dash[0]>=0 && (c.stamina.percent(0)!=0 || c.stamina.percent(c.duration-.0001f)!=0))return false;
    }
    if(missing)*missing=0;
    return player.setLocomotionClips(clips,count,locomotion_source::kDashThreshold+locomotion_source::kDashHysteresis,
                                    locomotion_source::kDashThreshold-locomotion_source::kDashHysteresis,
                                    locomotion_source::kSprintInterval);
}
} // namespace ds::gameplay
