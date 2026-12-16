#pragma once
#include "engine/anim/character.h"
#include "engine/core/finite.h"
#include <cstring>

namespace ds::gameplay {
struct NpcVariantMode {
    uint32_t clip,effect,animation_offset,draw_mask;
    float commit;
    bool ranged;
};
struct NpcVariantProfile {
    NpcVariantMode modes[2];
    uint8_t initial;
};
// A bounded action on the existing animation clock. Source TAE66/233 commits a
// mode; an interrupted tail retains a committed mode. This is not an ESD or
// general SpEffect interpreter. Profile and CharacterData outlive the adapter.
class NpcVariantAction {
public:
    enum class Result:uint8_t { None,Running,Completed,Failed };
    bool configure(const NpcVariantProfile& profile,const CharacterData& data) {
        profile_=nullptr;
        if(!data.anims || !characterHasEvents(data) || profile.initial>1 || profile.modes[0].clip==profile.modes[1].clip ||
           profile.modes[0].effect==profile.modes[1].effect)return false;
        for(unsigned mode=0;mode<2;++mode) {
            const auto& p=profile.modes[mode];const dsf::CharAnim* clip=nullptr;const dsf::TaeEvent* events=nullptr;
            for(unsigned i=0;i<data.anim_count;++i)if(data.anims[i].id==p.clip){clip=&data.anims[i];events=characterClipEvents(data,i);}
            if(!clip || (clip->event_count && !events) ||
               !ds::isFinite(clip->duration) || clip->duration<=0 ||
               !ds::isFinite(p.commit) || p.commit<0 || p.commit>=clip->duration)return false;
            unsigned effects=0,masks=0;
            for(unsigned i=0;i<clip->event_count;++i) {
                const auto& event=events[i];
                if(event.type==66) {
                    uint32_t id=0;if(event.param_size>=4)std::memcpy(&id,event.params,4);
                    if(id!=p.effect || event.start!=p.commit)return false;
                    ++effects;
                }
                if(event.type==233) {
                    if(event.param_size<8 || event.start!=p.commit)return false;
                    uint32_t mask=0;
                    for(unsigned bit=0;bit<8;++bit){if(event.params[bit]>1)return false;mask|=uint32_t(event.params[bit])<<bit;}
                    if(mask!=p.draw_mask)return false;
                    ++masks;
                }
                // A mode transition itself cannot silently acquire attack contacts.
                if(event.type==1 || event.type==2)return false;
            }
            if(effects!=1 || masks!=1)return false;
            duration_[mode]=clip->duration;
        }
        profile_=&profile;reset();return true;
    }
    bool ready()const{return profile_!=nullptr;}
    bool running()const{return result_==Result::Running;}
    Result result()const{return result_;}
    const NpcVariantMode* mode()const{return ready()?&profile_->modes[mode_]:nullptr;}
    uint32_t effect()const{return ready()&&has_effect_?mode()->effect:0;}
    void reset(){mode_=ready()?profile_->initial:0;has_effect_=false;result_=Result::None;previous_=elapsed_=0;}
    void cancel(){if(running())result_=Result::Failed;}
    bool start(uint32_t clip,float lifetime) {
        if(!ready() || running() || !ds::isFinite(lifetime) || (lifetime<=0 && lifetime!=-1))return false;
        unsigned selected=2;for(unsigned i=0;i<2;++i)if(profile_->modes[i].clip==clip)selected=i;
        if(selected==2 || selected==mode_)return false;
        target_=uint8_t(selected);previous_=elapsed_=0;lifetime_=lifetime;committed_=false;result_=Result::Running;return true;
    }
    // Returns true exactly once when the source events commit. Caller updates
    // the existing actor mask/motion/AI observation in the same simulation step.
    bool sample(uint32_t clip,float time,bool finished,float dt) {
        if(!running())return false;
        const auto& p=profile_->modes[target_];
        if(clip!=p.clip || !ds::isFinite(time) || !ds::isFinite(dt) || dt<0 ||
           time<previous_ || time>duration_[target_]+.001f ||
           (finished && time+.001f<duration_[target_])){cancel();return false;}
        elapsed_+=dt;previous_=time;
        if(!ds::isFinite(elapsed_) || (lifetime_>0 && elapsed_>=lifetime_)){cancel();return false;}
        const bool commit=!committed_ && time>=p.commit;
        if(commit){mode_=target_;has_effect_=committed_=true;}
        if(finished)result_=Result::Completed;
        return commit;
    }
private:
    const NpcVariantProfile* profile_=nullptr;
    float duration_[2]{},previous_=0,elapsed_=0,lifetime_=0;
    Result result_=Result::None;
    uint8_t mode_=0,target_=0;
    bool has_effect_=false,committed_=false;
};
} // namespace ds::gameplay
