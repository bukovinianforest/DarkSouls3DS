#pragma once
#include <cmath>
#include <cstdint>
#include "npc_attack.h"

namespace ds::gameplay {
// Source Wait/Side and animation recovery are not lost scheduler work.
// Optional diagnostics only; existing gameplay CSV semantics stay unchanged.
enum class CombatDelay : uint8_t {
    Inactive, Perception, SourceWait, SourceMove, SourceTurn, SourceSide, SourceStep,
    Preparation, Animation, Recovery, Slot, Navigation, EmptyGoal, Unsupported, Stagger, Count
};
inline const char* combatDelayName(CombatDelay d) {
    static const char* names[]={"inactive","perception","source-wait","source-move","source-turn",
        "source-side","source-step","preparation","animation","recovery","slot","navigation",
        "empty-goal","unsupported","stagger"};
    return unsigned(d)<unsigned(CombatDelay::Count)?names[unsigned(d)]:"invalid";
}
inline const char* combatDelayOwner(CombatDelay d) {
    switch(d) {
        case CombatDelay::SourceWait: case CombatDelay::SourceMove: case CombatDelay::SourceTurn:
        case CombatDelay::SourceSide: case CombatDelay::SourceStep:return "Lua-GOAL";
        case CombatDelay::Animation: case CombatDelay::Recovery: case CombatDelay::Stagger:return "animation";
        case CombatDelay::Slot:return "group";
        case CombatDelay::Navigation:return "navigation";
        case CombatDelay::EmptyGoal: case CombatDelay::Unsupported:return "scheduler";
        default:return "gameplay-policy";
    }
}
struct CombatDecisionSample {
    uint32_t goal=0,child=0,animation=0,decisions=0,responses=0,windows=0;
    uint32_t completed_goal=0;
    uint32_t frame=0;
    unsigned state=0;
    int result=0;
    NpcAdmission admission=NpcAdmission::None;
    CombatDelay delay=CombatDelay::Inactive;
    bool los=false,fov=false;
    float seconds=0,distance=0,angle=0,remaining=-1;
};
// Optional aggregated diagnostics. No IO, allocation, scheduling or AI decisions.
// Reject counters are episodes (reason changes), seconds count every observed tick.
struct CombatPressure {
    CombatDecisionSample decision_input{},previous_decision{};
    float delay_seconds[unsigned(CombatDelay::Count)]{};
    bool decision_seen=false;
    // Emit discrete transitions, not every change of distance or countdown.
    bool decisionChanged(const CombatDecisionSample& s,float dt) {
        if(dt>0 && std::isfinite(dt) && unsigned(s.delay)<unsigned(CombatDelay::Count))
            delay_seconds[unsigned(s.delay)]+=dt;
        const auto& p=previous_decision;
        const bool changed=!decision_seen || s.goal!=p.goal || s.child!=p.child || s.animation!=p.animation ||
            s.decisions!=p.decisions || s.responses!=p.responses || s.windows!=p.windows || s.state!=p.state ||
            s.completed_goal!=p.completed_goal || s.result!=p.result || s.admission!=p.admission ||
            s.delay!=p.delay || s.los!=p.los || s.fov!=p.fov;
        previous_decision=s;decision_seen=true;return changed;
    }
    float state_seconds[16]{}, visible_seconds=0, idle_visible_seconds=0;
    float draw_visible_seconds=0, opportunity_seconds=0, nav_failure_seconds=0, slot_seconds=0;
    float decision_gap_seconds=0,total_decision_gap_seconds=0,max_decision_gap_seconds=0,damage=0;
    uint32_t opportunities=0,admissions=0,animation_starts=0,animation_failures=0,hit_windows=0;
    uint32_t goals_completed=0,goals_failed=0,goals_interrupted=0,losses=0;
    uint32_t rejections[unsigned(NpcAdmission::Count)]{},choices[24]{},played[24]{};
    uint32_t punished_attacks=0,punished_items=0,blocks=0,guard_breaks=0;
    uint32_t decisions_seen=0,decision_gaps=0;
    bool previous_opportunity=false,previous_visible=false,awaiting_decision=false;
    NpcAdmission previous_rejection=NpcAdmission::None;
    void sample(unsigned state,float dt,bool visible,bool justified,bool opportunity,
                NpcAdmission reason,bool nav_failed,uint32_t decisions) {
        if(!(dt>0)||!std::isfinite(dt))return;
        if(state<16)state_seconds[state]+=dt;
        if(visible){visible_seconds+=dt;if(!justified)idle_visible_seconds+=dt;}
        if(previous_visible&&!visible)++losses;
        previous_visible=visible;
        if(opportunity){opportunity_seconds+=dt;if(!previous_opportunity)++opportunities;}
        previous_opportunity=opportunity;
        if(opportunity && reason!=NpcAdmission::Admitted && reason!=NpcAdmission::None) {
            if(unsigned(reason)<unsigned(NpcAdmission::Count) && reason!=previous_rejection)++rejections[unsigned(reason)];
            if(reason==NpcAdmission::Slots)slot_seconds+=dt;
            previous_rejection=reason;
        } else previous_rejection=NpcAdmission::None;
        if(nav_failed)nav_failure_seconds+=dt;
        if(awaiting_decision) {
            decision_gap_seconds+=dt;
            if(decisions!=decisions_seen){
                ++decision_gaps;total_decision_gap_seconds+=decision_gap_seconds;
                max_decision_gap_seconds=std::fmax(max_decision_gap_seconds,decision_gap_seconds);
                awaiting_decision=false;decision_gap_seconds=0;
            }
        }
        decisions_seen=decisions;
    }
    void completed(int result,uint32_t goal=0) {
        if(result>0)++goals_completed;else ++goals_failed;
        // Last completed source attack -> next Activate. A queued source Wait /
        // side movement is intentionally included, never labelled an artificial delay.
        if(goal>=2100 && goal<=2231){awaiting_decision=true;decision_gap_seconds=0;}
    }
    void contact(float applied,bool blocked,bool broken,bool attack,bool item) {
        if(std::isfinite(applied)&&applied>0) {
            damage+=applied;if(attack)++punished_attacks;if(item)++punished_items;
        }
        if(blocked)++blocks;
        if(broken)++guard_breaks;
    }
    void started(uint32_t clip,uint32_t source_offset=0) {
        ++animation_starts;
        if(clip>=source_offset) {
            const uint32_t logical=clip-source_offset;
            if(logical>=3000&&logical<3024)++played[logical-3000];
        }
    }
};
} // namespace ds::gameplay
