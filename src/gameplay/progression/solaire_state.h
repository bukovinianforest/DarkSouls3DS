#pragma once
#include "progression_state.h"
#include "world_maps.h"
#include "solaire_loot_source.h"
#include <cmath>
#include <initializer_list>

namespace ds::gameplay {
// Bounded adapter for common50 and Burg50/11010510/20/30/31. Never
// initialize over an existing quest range or turn a hostile state into friendly.
struct SolaireState {
    static constexpr uint32_t kEntity=6001,kHostile=1004,kDead=1005;
    // c0000 machine0 states71..86: ordinary physical death then terminal pose.
    // 6065/state57 belongs to the ladder branch and is never a ground-death fallback.
    static uint32_t deathClip(uint8_t physical,bool rear,uint8_t damage_level=0) {
        if(damage_level==6)return 6055; // source ordinary plunge/jump damage level
        const uint32_t family=physical==1?6010:physical==2?6030:physical==3?6020:6000;
        return family+unsigned(rear);
    }
    static uint32_t deathHold(uint32_t clip) {
        if(clip==6055)return 6155;
        for(unsigned attribute=0;attribute<4;++attribute)for(bool rear:{false,true})
            if(clip==deathClip(attribute,rear))return clip+100;
        return 0;
    }
    static float facing(float yaw,Vec3 delta) {
        // CharacterController::update sets yaw=atan2(-wish.x,-wish.z).
        const float horizontal=std::sqrt(delta.x*delta.x+delta.z*delta.z);
        return horizontal>.0001f?(-std::sin(yaw)*delta.x-std::cos(yaw)*delta.z)/horizontal:1;
    }
    static bool initialize(ProgressionState& p) {
        ProgressionState next=p;
        bool any=false;for(unsigned f=1000;f<=1029;++f)any|=next.flag(f);
        if(!next.flag(909) && !any && !next.setFlag(1000))return false;
        if(!next.flag(kHostile) && next.flag(1000) && next.flag(11010591)) {
            if(!questState(next,1001))return false;
        }
        if(!next.flag(kHostile) && next.flag(1008) && next.flag(11510594)) {
            if(!questState(next,1007))return false;
        }
        p=next;return true;
    }
    static bool questState(ProgressionState& p,uint32_t flag) {
        ProgressionState next=p;
        for(unsigned f=1000;f<=1029;++f)if(f!=flag)next.setFlag(f,false);
        if(!next.setFlag(flag))return false;
        p=next;return true;
    }
    static bool present(const ProgressionState& p) {
        if(p.currentMap()!=world_maps::Burg || p.flag(kDead) ||
           p.flag(11015100) || p.flag(11015900) || p.flag(11015102))return false;
        if(!(p.flag(1000)||p.flag(1001)||p.flag(kHostile)||p.flag(1007)))return false;
        // An externally-set hostile flag waits for source absolution703 unless
        // this map's original hostile event already completed.
        return !p.flag(kHostile)||p.flag(11010510)||p.flag(703);
    }
    static bool canTalk(const ProgressionState& p) {
        return present(p) && !p.flag(kHostile) && !p.flag(11510594) &&
            (p.flag(1000)||p.flag(1001));
    }
    enum class Hit:uint8_t { Neutral,Hostile,Dead,Rejected };
    static Hit playerHit(float hp,float maximum,ProgressionState& p,const Vec3* ground=nullptr) {
        if(!present(p)||!std::isfinite(hp)||!std::isfinite(maximum)||maximum<=0||hp>maximum)return Hit::Rejected;
        ProgressionState next=p;
        if(hp<=0) {
            next.defeatEnemy(kEntity,ground);
            if(!next.flag(kDead))return Hit::Rejected;
            p=next;return Hit::Dead;
        }
        if(hp/maximum<=solaire_loot::kHostileRatio || p.flag(kHostile)) {
            if(!next.setFlag(kHostile)||!next.setFlag(11010510))return Hit::Rejected;
            p=next;return Hit::Hostile;
        }
        return Hit::Neutral;
    }
};

// Original t101600 first-platform states only. State IDs/flags retain source
// identity; completion is driven by the final ODLG line, never a guessed timer.
class SolaireDialogue {
public:
    bool active()const{return state_!=0;}
    bool choice()const{return state_==30||state_==36;}
    uint16_t state()const{return state_;}
    uint16_t line()const{return line_;}
    void cancel(){state_=line_=0;}
    bool interact(const ProgressionState& p) {
        if(active()||!SolaireState::canTalk(p))return false;
        uint16_t s=0;
        // Source state6 ordering matters after interrupted/declined branches.
        if(p.flag(71010053)&&p.flag(11010591)&&!p.flag(71010056))s=19;
        else if(p.flag(71010055)&&!p.flag(71010053))s=38;
        else if(p.flag(71010054)&&!p.flag(71010052))s=23;
        else if(p.flag(71010053)&&!p.flag(11010591))s=37;
        else if(p.flag(71010052)&&!p.flag(71010058))s=31;
        else if(p.flag(71010058)&&p.flag(71010052)&&!p.flag(71010055)&&!p.flag(71010053))s=41;
        else if(p.flag(71010056))s=21;
        else if(p.flag(71010050)&&!p.flag(71010054)&&!p.flag(71010052)&&!p.flag(50000000))s=17;
        else if(p.flag(71010050)&&p.flag(705)&&p.flag(50000000))s=73;
        else if(!p.flag(71010050))s=14;
        if(!s)return false;
        state_=s;line_=0;return true;
    }
    bool choose(bool yes,ProgressionState& p) {
        if(!choice())return false;
        const uint32_t flag=state_==30?(yes?71010052:71010054):(yes?71010053:71010055);
        if(!p.setFlag(flag))return false;
        state_=state_==30?(yes?31:32):(yes?37:40);line_=0;return true;
    }
    bool advance(ProgressionState& p,unsigned count) {
        if(!active()||choice()||!count||line_>=count)return false;
        if(line_+1<count){++line_;return true;}
        ProgressionState next=p;uint16_t target=0;
        switch(state_) {
        case 14:if(!next.setFlag(71010050))return false;break;
        case 17:if(!next.setFlag(71010051))return false;target=30;break;
        case 23:target=30;break;
        case 31:if(!next.setFlag(71010058))return false;target=36;break;
        case 38:case 41:target=36;break;
        case 32:case 40:break;
        case 37:
            // common911 waits for11010591 and awards ItemLot1000 once. Commit
            // gift/lot/quest flags together; inventory pressure keeps this line.
            if(!gift(next)||!next.setFlag(11010591)||!SolaireState::initialize(next))return false;
            target=19;break;
        case 19:if(!next.setFlag(71010056)||!next.setFlag(11010590))return false;break;
        case 21:if(!next.setFlag(71010057)||!next.setFlag(11010590))return false;break;
        case 73:
            if(!next.setFlag(11010590)||!next.setFlag(11010591)||!SolaireState::initialize(next))return false;
            break;
        default:return false;
        }
        p=next;state_=target;line_=0;return true;
    }
private:
    static bool gift(ProgressionState& p) {
        if(p.flag(11010591)||p.flag(50000000))return true;
        return p.add(100,1)&&p.setFlag(50000000);
    }
    uint16_t state_=0,line_=0;
};
}
