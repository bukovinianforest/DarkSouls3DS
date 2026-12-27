#pragma once
#include "character_controller.h"
#include "combat_input.h"
#include "../../engine/anim/character.h"
#include <cmath>
#include <cstring>

namespace ds::gameplay {
// DS1 TAE0 and TAE300. Native handler RVA33ef00 compares a time-linear
// gradient strictly ABOVE an actor input, not a probability or blend weight.
// See native_damage.action_gradient in generated melee_equipment.json.
struct SourceActionInputs {
    float values[6]{};
    uint8_t known=1; // native InputType0 returns 0
    bool set(unsigned type,float value) {
        if(type>=6 || !std::isfinite(value))return false;
        values[type]=value;known|=uint8_t(1u<<type);return true;
    }
};
inline uint16_t sourceActionGate(int32_t flag) {
    using A=CharacterController::ActionClip;
    switch(flag) {
        case 1:return A::RightInput;
        case 4:return A::Attack;
        // Original roll TAE0 flag8 span. Mapping it to all supported CombatWorld HP
        // rejection is the port policy: native SpEffect/attack-mask qualifications
        // have not been fully recovered. Do not infer equipment-load variants here.
        case 8:return A::Invulnerable;
        case 9:return A::LeftInput;
        case 11:return A::Move;
        case 22:return A::Guard;
        case 26:return A::Evade;
        case 31:return A::Item;
        case 32:return A::WeaponSwitch;
        case 71:return A::PoiseResetHold;
        default:return 0;
    }
}
// Preserve the native strict threshold, including constant/descending gradients.
// No value is manufactured for an unavailable actor input.
inline bool sourceGradientWindow(const dsf::TaeEvent& e,const SourceActionInputs& inputs,
                                 uint16_t gate,CharacterController::ActionClip::Window* out) {
    *out={};
    if(e.param_size<12 || !std::isfinite(e.start)||!std::isfinite(e.end)||e.start<0||e.end<=e.start)return false;
    int16_t type;float from,to;
    std::memcpy(&type,e.params+2,2);std::memcpy(&from,e.params+4,4);std::memcpy(&to,e.params+8,4);
    if(!std::isfinite(from)||!std::isfinite(to)||!std::isfinite(to-from)||!std::isfinite(e.end-e.start))return false;
    if(type<0||type>=6||!(inputs.known&(1u<<type)))return true;
    const float threshold=inputs.values[type];
    if(!std::isfinite(threshold))return false;
    float start=e.start,end=e.end;bool exclusive=false;
    if(to==from) {if(from<=threshold)return true;}
    else if(to>from) {
        if(to<=threshold)return true;
        if(from<=threshold){start=e.start+(e.end-e.start)*((threshold-from)/(to-from));exclusive=true;}
    } else {
        if(from<=threshold)return true;
        if(to<=threshold)end=e.start+(e.end-e.start)*((threshold-from)/(to-from));
    }
    if(!std::isfinite(start)||!std::isfinite(end))return false;
    if(start<end)*out={start,end,gate,exclusive};
    return true;
}
inline bool sourceActionWindows(const CharacterData& data,unsigned animation,
                                CharacterController::ActionClip* clip,const SourceActionInputs& inputs={},bool allow_empty=false) {
    if(!clip || !data.anims || !characterHasEvents(data) || animation>=data.anim_count || !std::isfinite(clip->duration) || clip->duration<=0)return false;
    const auto& a=data.anims[animation];
    const dsf::TaeEvent* events=characterClipEvents(data,animation);
    if(a.event_count && !events)return false;
    auto result=*clip;result.source_windows=true;result.window_count=0;
    result.stamina={};result.stamina.bound=true;
    result.cancel_time=result.chain_time=-1;
    for(unsigned i=0;i<a.event_count;++i) {
        const auto& e=events[i];
        if(e.type==225) {
            if(e.param_size<1 || !std::isfinite(e.start)||!std::isfinite(e.end)||e.start<0||e.end<=e.start)return false;
            if(e.start>=clip->duration)continue;
            if(result.stamina.count==StaminaTrack::kMaxWindows)return false;
            result.stamina.windows[result.stamina.count++]={e.start,std::fmin(e.end,clip->duration),e.params[0]};
            continue;
        }
        if((e.type!=0 && e.type!=300) || e.param_size<4)continue;
        int32_t flag=0;
        if(e.type==300){int16_t value;std::memcpy(&value,e.params,2);flag=value;}
        else std::memcpy(&flag,e.params,4);
        // Active guard is not the flag22 permission to cancel into guard. Only
        // the reviewed TAE0/3 handler is bound here, not an assumed TAE300 output.
        const uint16_t gate=e.type==0 && flag==3 ?
            uint16_t(CharacterController::ActionClip::GuardActive) : sourceActionGate(flag);
        if(!gate)continue;
        CharacterController::ActionClip::Window window{e.start,e.end,gate};
        if(e.type==300 && !sourceGradientWindow(e,inputs,gate,&window))return false;
        if(!window.gate)continue;
        window.end=std::fmin(window.end,clip->duration);
        if(!std::isfinite(e.start)||!std::isfinite(e.end)||e.start<0||e.end<=e.start)return false;
        if(window.start>=window.end)continue;
        if(result.window_count==result.kMaxWindows)return false;
        result.windows[result.window_count++]=window;
    }
    // Some source actions (e.g. Estus startup7585) deliberately have no cancels.
    // Opt in explicitly; ordinary attack setup still requires supported gates.
    if((!result.window_count && !allow_empty) || !result.stamina.valid(clip->duration))return false;
    *clip=result;return true;
}
// The action the player is in accepts this attack key now (TAE0 flag 1 right hand, 9 left hand).
inline bool keepsPress(const CharacterController& player,CombatInputBuffer::Command command) {
    using C=CombatInputBuffer::Command;using A=CharacterController::ActionClip;
    switch(command) {
        case C::Light:case C::Heavy:case C::Kick:case C::JumpAttack:return player.canTransition(A::RightInput);
        case C::LeftLight:case C::Parry:return player.canTransition(A::LeftInput);
        default:return false;
    }
}
inline bool sourceActionFlag(const CharacterData& data,unsigned animation,float time,int32_t flag) {
    if(!data.anims||!characterHasEvents(data)||animation>=data.anim_count||!std::isfinite(time)||time<0)return false;
    const auto& a=data.anims[animation];
    const dsf::TaeEvent* events=characterClipEvents(data,animation);
    if(a.event_count && !events)return false;
    for(unsigned i=0;i<a.event_count;++i) {
        const auto& e=events[i];int32_t value;
        if(e.type!=0||e.param_size<4||time<e.start||time>=e.end)continue;
        std::memcpy(&value,e.params,4);if(value==flag)return true;
    }
    return false;
}
// The clip has set this flag at some time up to now.
inline bool sourceActionPassed(const CharacterData& data,unsigned animation,float time,int32_t flag) {
    if(!data.anims||!characterHasEvents(data)||animation>=data.anim_count)return false;
    const dsf::TaeEvent* events=characterClipEvents(data,animation);
    for(unsigned i=0;events && i<data.anims[animation].event_count;++i) {
        int32_t value;
        if(events[i].type!=0||events[i].param_size<4||!(events[i].start<=time))continue;
        std::memcpy(&value,events[i].params,4);if(value==flag)return true;
    }
    return false;
}
// TAE 193 has faded the character out by `time`.
inline bool sourceFadedOut(const CharacterData& data,unsigned animation,float time) {
    if(!data.anims||!characterHasEvents(data)||animation>=data.anim_count)return false;
    const dsf::TaeEvent* events=characterClipEvents(data,animation);
    bool out=false;
    for(unsigned i=0;events && i<data.anims[animation].event_count;++i) {
        const auto& e=events[i];float from,to;
        if(e.type!=193||e.param_size<8||time<e.start)continue;
        std::memcpy(&from,e.params,4);std::memcpy(&to,e.params+4,4);
        out=to<=0 && (time>=e.end || from<=0);
    }
    return out;
}
// How much of the character TAE 193 leaves to see at `time`: between the two values of the key it is in, and at the last
// value of a key that has passed. 1 without keys.
inline float sourceOpacity(const CharacterData& data,unsigned animation,float time) {
    if(!data.anims||!characterHasEvents(data)||animation>=data.anim_count)return 1;
    const dsf::TaeEvent* events=characterClipEvents(data,animation);
    float shown=1;
    for(unsigned i=0;events && i<data.anims[animation].event_count;++i) {
        const auto& e=events[i];float from,to;
        if(e.type!=193||e.param_size<8||time<e.start)continue;
        std::memcpy(&from,e.params,4);std::memcpy(&to,e.params+4,4);
        shown=time>=e.end || e.end<=e.start?to:from+(to-from)*(time-e.start)/(e.end-e.start);
    }
    return shown;
}
// Does this clip keep Chameleon up? Native 0x362687: TAE0 flag 64 has to be there and flag 83 not. Both cover their clips whole.
inline bool holdsDisguise(const CharacterData& data,int animation) {
    if(animation<0 || uint32_t(animation)>=data.anim_count)return false;
    const float middle=data.anims[animation].duration*.5f;
    return sourceActionFlag(data,unsigned(animation),middle,64) && !sourceActionFlag(data,unsigned(animation),middle,83);
}
// The falling attack of every weapon class (start, fall and landing: 3800, 3801, 3810; in both hands 4800, 4801, 4810)
// carries the same source TAE0/50 body separation flag as paired criticals. It never disables world collision or
// CombatWorld reception, and is not permission to admit an aerial attack.
inline bool sourceFallingBodySeparationDisabled(const CharacterData& data,uint32_t clip,float time) {
    const uint32_t hands=clip%10000/1000,phase=clip%1000;
    if((hands!=3 && hands!=4) || (phase!=800 && phase!=801 && phase!=810))return false;
    if(!data.anims)return false;
    for(uint32_t i=0;i<data.anim_count;++i)if(data.anims[i].id==clip)return sourceActionFlag(data,i,time,50);
    return false;
}
} // namespace ds::gameplay
