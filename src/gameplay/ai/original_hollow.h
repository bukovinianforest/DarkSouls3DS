#pragma once
#include "hollow_ai.h"
#include "original_ai.h"

namespace ds::gameplay {
// Translates only supported source GOALs to the existing Hollow FSM, retaining queue order.
// Unknown goals become an explicit unsupported-action notice, never substituted damage.
class OriginalHollow {
public:
    bool attach(OriginalAi& vm,uint32_t entity,uint32_t goal,uint32_t think,float attack_range,bool admirer=false,
                const char* map="m18_01_00_00",const char* part=nullptr);
    void configure(HollowAiSettings&);
    // Acknowledge the native action before FOV/loss can cancel the next FSM stage.
    bool completeAction(const HollowAiInput&);
    bool awaitingAction()const {return awaiting_action_;} // completeAction() does nothing for anybody else
    void setRoll(bool ready) {roll_=ready;}   // its model has the clip of ApproachStep
    void advance(float dt) {if(dt>0 && dt<1)seconds_+=dt;}
    uint32_t decisions()const{return decisions_;}
    uint32_t unsupported()const{return unsupported_;}
    uint32_t unsupportedGoal()const{return unsupported_goal_;}
    float unsupportedToken()const{return unsupported_token_;}
    uint32_t ifCalls()const{return if_calls_;}
    uint32_t ifFailures()const{return if_failures_;}
    int lastGoalResult()const{return last_result_;}
    uint32_t interruptCalls()const{return interrupt_calls_;}
    uint32_t interruptResponses()const{return interrupt_responses_;}
    const OriginalGoalCounters& goalCounters()const{return goal_counters_;}
    const OriginalGoalPlan& queuedGoals()const{return pending_;}
    uint8_t queuedCursor()const{return cursor_;}
    const char* error()const{return failed_ ? error_ : nullptr;}
    int vmActor()const{return actor_;} // OriginalAi actor slot, -1 before attach
    uint8_t magicSlot()const{return vm_?vm_->magicSlot(actor_):0;}
private:
    static bool next(void*,const HollowAiInput&,HollowMeleePlan&);
    static bool interrupt(void*,const HollowAiInput&,uint32_t,HollowMeleePlan&,bool&);
    static void reset(void*,bool full);
    static void complete(void*,int result);
    bool sample(const HollowAiInput&,HollowMeleePlan&);
    bool decode(const HollowAiInput&,HollowMeleePlan&);
    bool decodePlan(const HollowAiInput&,HollowMeleePlan&);
    bool movement(const HollowAiInput& in,HollowMeleePlan& out);
    bool conditionals(const HollowAiInput&);
    bool scriptGoal(const HollowAiInput&);
    OriginalAiInput observation(const HollowAiInput&)const;
    bool humanoid()const; // its requests are NPC_ATK_* tokens for its equipment, not clips
    OriginalAi* vm_=nullptr;
    const OriginalBinding* binding_=nullptr;
    uint32_t think_=0,entity_=0;
    int actor_=-1,last_result_=0;
    OriginalGoalPlan pending_{};
    OriginalGoalCounters goal_counters_{};
    uint8_t cursor_=0;
    bool roll_=false;
    float goal_since_=-1;           // when a goal that repeats itself (ApproachStep, TurnAround) began, <0: none
    float seconds_=0,attack_range_=2,approach_reach_=2;
    uint32_t decisions_=0,unsupported_=0;
    uint32_t unsupported_goal_=0;float unsupported_token_=0;
    uint32_t interrupt_calls_=0,interrupt_responses_=0;
    uint32_t if_calls_=0,if_failures_=0;
    bool failed_=false;
    bool activated_=false;
    bool admirer_=false;
    bool awaiting_action_=false;
    OriginalGoal script_goal_{};    // whose goals stand in the queue before the last `script_tail_` ones, id 0: none
    uint8_t script_tail_=0;
    bool script_failed_=false;      // one of them failed: its Update decides
    char error_[192]{};
};
} // namespace ds::gameplay
