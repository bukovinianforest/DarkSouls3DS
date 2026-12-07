#pragma once
#include "hellkite_battle_source.h"
#include "gameplay/progression/persistent_reward.h"

namespace ds::gameplay {
// EMEVD owns phase changes. The existing OriginalBoss adapter owns only the
// ground GOAL queue; neither may replay a persistent reward.
class HellkiteBattle {
public:
    enum class Phase:uint8_t {Perched,Descending,Ground,Returning,CutPerched,CutGround,Dying,Defeated};
    void reset(const ProgressionState& p) {
        phase_=p.flag(hellkite_source::kDead)?Phase::Defeated:p.flag(11015310)?Phase::Dying:
            p.flag(hellkite_source::kGroundFlag)?Phase::Ground:Phase::Perched;
        hp_=(phase_==Phase::Defeated || phase_==Phase::Dying)?0:hellkite_source::kHp;
        tail_.reset(hellkite_source::kTailPart,p.flag(hellkite_source::kTailSevered));
        protected_=attacked_=false;clock_=0;
    }
    Phase phase()const{return phase_;}
    float hp()const{return hp_;}
    float tailHp()const{return tail_.health();}
    bool tailSevered()const{return tail_.broken();}
    bool alive()const{return phase_!=Phase::Dying && phase_!=Phase::Defeated;}
    bool ground()const{return phase_==Phase::Ground || phase_==Phase::CutGround;}
    void protect(bool value){protected_=value;}
    float receive(float defended,int source_part) {
        if(!alive() || source_part<0 || source_part>=64 || !ds::isFinite(defended) || !(defended>0))return 0;
        const bool tail=(hellkite_source::kTailVolumes&(uint64_t{1}<<source_part))!=0;
        if(tail && tail_.broken())return 0;
        float damage=defended*hellkite_source::kPartMultipliers[source_part];
        if(tail)damage=tail_.receive(damage);
        const float before=hp_;
        hp_=std::max(1.f,hp_-damage); // 11010899 EnableImmortality; event owns death
        attacked_=true;return before-hp_;
    }
    // Return an original reaction clip once. The permanent death transaction
    // precedes any player-death/reset path, including simultaneous contacts.
    uint32_t resolve(ProgressionState& p) {
        const bool attacked=attacked_;attacked_=false;
        if(!alive() || protected_)return 0;
        if(hp_/hellkite_source::kHp<hellkite_source::kDefeatRatio) {
            const bool on_bridge=p.flag(hellkite_source::kGroundFlag);
            auto next=p;
            if(!next.setFlag(11015310))return 0; // source death in progress, durable across unload
            // Ground Kill awards immediately. Perch7007 reaches ChrActionFlag12
            // at its authored time; retain its pending death until that signal.
            if(on_bridge && !finishSoulEvent(next,hellkite_source::kDead,hellkite_source::kSouls))return 0;
            p=next;
            enter(Phase::Dying);hp_=0;
            return on_bridge?2200:7007;
        }
        if(attacked && !tail_.broken() && tail_.health()<=0 &&
           phase_!=Phase::CutPerched && phase_!=Phase::CutGround) {
            const bool on_bridge=p.flag(hellkite_source::kGroundFlag);
            enter(on_bridge?Phase::CutGround:Phase::CutPerched);
            return on_bridge?8010:8000;
        }
        return 0;
    }
    bool deathAtSignal(ProgressionState& p) {
        return phase_==Phase::Dying && finishSoulEvent(p,hellkite_source::kDead,hellkite_source::kSouls);
    }
    bool severAtSignal(ProgressionState& p) {
        if(tail_.broken() || (phase_!=Phase::CutPerched && phase_!=Phase::CutGround))return false;
        if(!p.setFlag(hellkite_source::kTailSevered))return false;
        tail_.finish();return true;
    }
    bool descend(ProgressionState& p) {
        if(phase_!=Phase::Perched || hp_/hellkite_source::kHp<=hellkite_source::kDefeatRatio ||
           !p.setFlag(hellkite_source::kGroundFlag))return false;
        enter(Phase::Descending);return true;
    }
    void returnToPerch(){if(phase_==Phase::Ground)enter(Phase::Returning);}
    void advance(float dt){if(ds::isFinite(dt)&&dt>0)clock_+=dt;}
    bool phaseReady()const {
        return phase_==Phase::Descending?clock_>=hellkite_source::kDescentSeconds:
               phase_==Phase::Returning?clock_>=hellkite_source::kReturnSeconds:false;
    }
    void finishPhase(ProgressionState& p) {
        if(phase_==Phase::Descending)enter(Phase::Ground);
        else if(phase_==Phase::Returning){p.setFlag(hellkite_source::kGroundFlag,false);enter(Phase::Perched);}
        else if(phase_==Phase::CutGround && tail_.broken())enter(Phase::Ground);
        else if(phase_==Phase::CutPerched && tail_.broken())enter(Phase::Perched);
        else if(phase_==Phase::Dying && p.flag(hellkite_source::kDead))enter(Phase::Defeated);
        protected_=false;
    }
private:
    void enter(Phase phase){phase_=phase;clock_=0;}
    Phase phase_=Phase::Perched;
    PartDamage tail_;
    float hp_=hellkite_source::kHp,clock_=0;
    bool protected_=false,attacked_=false;
};
}
