#include "npc_action.h"
#include <cmath>

namespace ds::gameplay {
bool NpcAction::configure(const NpcActionProfile& p,const float durations[3]) {
    ready_=false;reset();
    if(!p.request||!p.startup||!p.success||!p.blocked||!p.effect||
       !std::isfinite(p.effect_time)||p.effect_time<0||!std::isfinite(p.heal_fraction)||
       p.heal_fraction<=0||p.heal_fraction>1||!std::isfinite(p.blend)||p.blend<0)return false;
    for(int i=0;i<3;++i)if(!std::isfinite(durations[i])||durations[i]<=0)return false;
    if(p.effect_time>durations[1])return false;
    profile_=p;for(int i=0;i<3;++i)durations_[i]=durations[i];
    ready_=true;return true;
}
NpcActionCommand NpcAction::start(uint32_t request,float lifetime) {
    reset();
    if(!ready_||request!=profile_.request||!std::isfinite(lifetime)||lifetime==0||
       (lifetime<0&&lifetime!=-1)) {
        result_=NpcActionResult::Failed;return {};
    }
    elapsed_=previous_=0;lifetime_=lifetime;phase_=0;applied_=false;
    result_=NpcActionResult::Running;return {profile_.startup,0,0};
}
NpcActionCommand NpcAction::sample(uint32_t clip,float time,bool finished,bool blocked,float dt) {
    NpcActionCommand out;
    if(!running())return out;
    const uint32_t expected=phase_==0?profile_.startup:phase_==1?profile_.success:profile_.blocked;
    if(clip!=expected||!std::isfinite(time)||time<0||!std::isfinite(dt)||dt<0||
       time+0.0001f<previous_||time>durations_[phase_]+0.001f||
       (finished&&time+0.001f<durations_[phase_])) {
        cancel();return out;
    }
    elapsed_+=dt;
    if(!std::isfinite(elapsed_)||(lifetime_>0&&elapsed_>=lifetime_)){cancel();return out;}
    if(phase_==1&&!applied_&&time>=profile_.effect_time) {
        applied_=true;out.effect=profile_.effect;out.heal_fraction=profile_.heal_fraction;
    }
    previous_=time;
    if(finished) {
        if(phase_==0) {phase_=blocked?2:1;previous_=0;out.clip=blocked?profile_.blocked:profile_.success;}
        else result_=NpcActionResult::Completed;
    }
    return out;
}
void NpcAction::cancel() {
    if(running())result_=NpcActionResult::Failed;
    elapsed_=previous_=0;phase_=0;applied_=false;
}
void NpcAction::reset() {
    result_=NpcActionResult::None;elapsed_=previous_=0;phase_=0;applied_=false;
}
}
