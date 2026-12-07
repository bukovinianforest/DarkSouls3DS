#pragma once
#include "hellkite_repeat_source.h"
#include "engine/core/finite.h"
#include "gameplay/progression/progression_state.h"
#include <algorithm>
#include <cmath>

namespace ds::gameplay {
// Persistent first appearances. Transient perch choices have a separate owner
// below and never clear these completion flags on death/rest/unload.
class HellkiteEncounter {
public:
    enum class State : uint8_t { WaitingFlyby,Flyby,WaitingBridge,Entering,Perched,Absent };
    void reset(const ProgressionState& p) {
        state_=p.flag(hellkite_source::kDead)?State::Absent:
            p.flag(hellkite_source::kEntrySeen)?State::Perched:
            p.flag(hellkite_source::kFlybySeen)?State::WaitingBridge:State::WaitingFlyby;
    }
    State state()const{return state_;}
    bool beginFlyby(ProgressionState& p,bool in_region) {
        if(state_!=State::WaitingFlyby || !in_region || !p.setFlag(hellkite_source::kFlybySeen))return false;
        state_=State::Flyby;return true;
    }
    void finishFlyby(){if(state_==State::Flyby)state_=State::WaitingBridge;}
    bool beginEntry(ProgressionState& p,bool in_region,bool excluded) {
        if(state_!=State::WaitingBridge || !in_region || excluded)return false;
        const auto before=p.snapshot();
        if(!p.setFlag(hellkite_source::kEntrySeen)||!p.setFlag(11010780)) {p.restore(before);return false;}
        state_=State::Entering;return true;
    }
    void finishEntry(){if(state_==State::Entering)state_=State::Perched;}
private:
    State state_=State::Absent;
};

// EMEVD11015302/11010805, single-player perch subset. Geometry is supplied by
// the existing OriginalAiData region query, not approximate distance circles.
class HellkitePerch {
public:
    void reset(){action_=nullptr;elapsed_=dwell_=0;conditions_=0;deferred_=false;}
    void observe(float dt,unsigned regions,bool shortcut) {
        const bool dwelling=shortcut&&(regions&((1u<<2)|(1u<<5)|(1u<<6)));
        if(!dwelling)dwell_=0;
        else if(ds::isFinite(dt)&&dt>0)dwell_=std::min(hellkite_source::kGroundWait,dwell_+dt);
        conditions_=(shortcut&&(regions&1)?1:0)|((regions&2)?2:0)|
                    (shortcut&&(regions&4)?4:0)|((regions&8)?8:0)|
                    (dwell_>=hellkite_source::kGroundWait?16:0);
        // Unsupported ground/overlapping requests are not rerolled every frame.
        // Leaving all request regions rearms this bounded perch-only adapter.
        if(!conditions_)deferred_=false;
    }
    bool ready()const{return conditions_&&!action_&&!deferred_;}
    unsigned conditions()const{return conditions_;}
    const EventChoice* choice(unsigned ticket)const {
        if(!ready()||ticket>=hellkite_source::kPerchTickets)return nullptr;
        return selectEventChoice(hellkite_source::kPerchChoices,conditions_,ticket);
    }
    void defer(){deferred_=true;}
    bool begin(const EventChoice* choice) {
        if(!ready()||!choice||!choice->frames)return false;
        action_=choice;elapsed_=0;return true;
    }
    bool advance(float dt) {
        if(!action_||!ds::isFinite(dt)||dt<=0)return false;
        elapsed_+=dt;
        if(elapsed_<float(action_->frames)/30.f)return false;
        action_=nullptr;elapsed_=0;return true;
    }
    bool active()const{return action_!=nullptr;}
    uint32_t clip()const{return action_?action_->action:7006;}
private:
    const EventChoice* action_=nullptr;
    float elapsed_=0,dwell_=0;
    unsigned conditions_=0;
    bool deferred_=false;
};

// Fixed storage for the native o1060 path construction. The converter retains
// every dummy; this adapter admits exactly those inside7005's front/back radii.
// Native evidence: 3ba250 -> 3b83d0/3b8df0; update3b7e50, shared5200 parent.
class HellkiteFire {
public:
    static constexpr unsigned kDummyCount=sizeof(hellkite_source::kDummies)/sizeof(hellkite_source::kDummies[0]);
    static constexpr unsigned kMainPaths=36;
    void reset(){active_=false;count_=side_count_=radial_count_=0;time_=previous_=0;}
    bool start(Vec3 mouth,float yaw,const hellkite_source::Breath& profile=hellkite_source::kEntryBreath) {
        reset();if(!std::isfinite(mouth.x)||!std::isfinite(mouth.z)||!std::isfinite(yaw))return false;
        profile_=&profile;
        mouth.y=hellkite_source::kHeight;mouth_=mouth;yaw_=yaw;
        const Vec3 forward(std::sin(yaw),0,std::cos(yaw));
        for(unsigned i=0;i<kDummyCount;++i) {
            const auto& d=hellkite_source::kDummies[i];const auto delta=d.point-mouth;
            const float distance=std::sqrt(delta.x*delta.x+delta.z*delta.z);
            const bool front=dot(delta,forward)>0;
            const uint16_t ref=d.ref;
            if(ref==200) {
                if(!(distance<profile.radial_range) || !(profile.radial_divisor>0))continue;
                point_[count_]=uint8_t(i);delay_[count_]=distance/profile.radial_divisor*profile.radial_time_scale;
                front_[count_]=front;++count_;++radial_count_;continue;
            }
            if(distance>=(front?profile.front:profile.back))continue;
            if(ref!=10 && ref!=11 && !(ref>=151 && ref<=162) && !(ref>=201 && ref<=204))continue;
            point_[count_]=uint8_t(i);delay_[count_]=distance/hellkite_source::kSpeed;front_[count_]=front;++count_;
            if(ref>=151&&ref<=162)++side_count_;
        }
        // Native ordered tree is keyed by dummy delay. Stable ordering retains
        // MSB/FLVER identity when two source points have equal time.
        for(unsigned i=1;i<count_;++i)for(unsigned j=i;j && delay_[j]<delay_[j-1];--j) {
            std::swap(delay_[j],delay_[j-1]);std::swap(point_[j],point_[j-1]);std::swap(front_[j],front_[j-1]);
        }
        active_=count_>0;return active_;
    }
    void advance(float dt) {
        previous_=time_;if(active_&&std::isfinite(dt)&&dt>0)time_+=dt;
        bool any=false;Vec3 p;
        if(time_>0)for(unsigned i=0;i<pathCount()&&!any;++i)any=sample(i,time_,p);
        active_=active_&&any;
    }
    bool active()const{return active_;}
    const hellkite_source::Breath& profile()const{return *profile_;}
    float time()const{return time_;}
    float previousTime()const{return previous_;}
    unsigned selectedDummies()const{return count_;}
    unsigned pathCount()const{return count_?kMainPaths+(side_count_+radial_count_)*6:0;}
    // Each path is a source5200 sphere moving through source dummy transforms.
    // No map-wide damage region or synthetic bridge plane is used.
    bool sample(unsigned path,float seconds,Vec3& out)const {
        if(path>=pathCount()||!std::isfinite(seconds)||seconds<0)return false;
        Vec3 prior=mouth_;float t0=0;
        if(path<kMainPaths) {
            const bool front=path/18==0;const unsigned row=(path%18)/3;
            const float lateral=float(path%3)*2.5f-2.5f,offset=float(row+1)*hellkite_source::kRowDelay;
            for(unsigned i=0;i<count_;++i) {
                const auto& p=hellkite_source::kDummies[point_[i]];
                if(front_[i]!=front || (p.ref!=10 && p.ref!=11))continue;
                // Native3b9444 ends the side lanes at ref11; only the centre
                // lane continues. Source dummy orientation is reversed when
                // behind the mouth (3b8770/3b8a8c), not the dragon's MSB yaw.
                if(p.ref==11 && path%3!=1)return false;
                const float sign=front?1.f:-1.f;
                const float t1=offset+delay_[i];
                const Vec3 target=p.point+(p.right*lateral+p.forward*6.f)*sign;
                if(seconds<=t1){out=lerpPoint(prior,target,t0,t1,seconds);return true;}
                prior=target;t0=t1;
            }
            return false;
        }
        if(path>=kMainPaths+side_count_*6) {
            const unsigned ordinal=(path-kMainPaths-side_count_*6)/6,row=path%6;unsigned found=0;
            for(unsigned i=0;i<count_;++i) {
                const auto& p=hellkite_source::kDummies[point_[i]];if(p.ref!=200 || found++!=ordinal)continue;
                const float end=float(row+1)*hellkite_source::kRowDelay+delay_[i];
                if(seconds>end)return false;
                // Native3b9b00 uses the endpoint's authored height for both
                // ends; six delayed paths fan from dummy10 to o1060 dummy200.
                out=lerpPoint(Vec3(mouth_.x,p.point.y,mouth_.z),p.point,0,end,seconds);return true;
            }
            return false;
        }
        const unsigned ordinal=(path-kMainPaths)/6,row=(path-kMainPaths)%6;unsigned found=0;
        for(unsigned i=0;i<count_;++i) {
            const auto& p=hellkite_source::kDummies[point_[i]];
            if(p.ref<151||p.ref>162)continue;
            if(found++!=ordinal)continue;
            const uint16_t endpoint=200+p.ref%10;
            for(unsigned j=0;j<count_;++j) {
                const auto& end=hellkite_source::kDummies[point_[j]];
                if(end.ref!=endpoint)continue;
                const float t1=float(row)*hellkite_source::kRowDelay+hellkite_source::kSideDelay+delay_[i];
                const float t2=delay_[j]+hellkite_source::kSideHold;
                if(seconds<=t1){out=lerpPoint(mouth_,p.point,0,t1,seconds);return true;}
                if(seconds<=t2){out=lerpPoint(p.point,end.point,t1,t2,seconds);return true;}
                return false;
            }
            return false;
        }
        return false;
    }
private:
    static Vec3 lerpPoint(Vec3 a,Vec3 b,float t0,float t1,float t) {
        const float f=t1>t0?std::clamp((t-t0)/(t1-t0),0.f,1.f):1.f;return a+(b-a)*f;
    }
    Vec3 mouth_{};
    const hellkite_source::Breath* profile_=&hellkite_source::kEntryBreath;
    uint8_t point_[kDummyCount]{};
    float delay_[kDummyCount]{};
    bool front_[kDummyCount]{};
    unsigned count_=0,side_count_=0,radial_count_=0;
    float yaw_=0,time_=0,previous_=0;
    bool active_=false;
};
} // namespace ds::gameplay
