#pragma once
#include "original_ai.h"
#include "gameplay/boss/asylum_demon_controller.h"
namespace ds::gameplay {
class OriginalBoss {
public:
    bool attach(OriginalAi& vm,AsylumDemonController& controller);
    bool attachSource(OriginalAi&,AsylumDemonController&,const char* map,uint32_t entity,uint32_t goal,uint32_t think);
    uint32_t ifCalls()const{return if_calls_;}
    void advance(float dt){if(dt>0&&dt<1)seconds_+=dt;}
    const char* error()const{return failed_?error_:nullptr;}
    uint32_t decisions()const{return decisions_;}
    uint32_t interruptCalls()const{return interrupt_calls_;}
    uint32_t interruptResponses()const{return interrupt_responses_;}
    const OriginalGoalCounters& goalCounters()const{return goal_counters_;}
    const OriginalGoalPlan& queuedGoals()const{return pending_;}
    uint8_t queuedCursor()const{return cursor_;}
    int actor()const{return actor_;}
    // EMEVD 2004[18] (native 0x4867B0): the place its goals name POINT_EVENT, until the next one or a reset.
    void setEventPoint(uint32_t region){if(vm_)vm_->setEventPoint(actor_,region);}
    void replan(){pending_={};cursor_=0;last_result_=0;}
    // Source attack clips accepted from GOAL params (Asylum Demon/Taurus 3000-3023).
    void setAttackClips(uint16_t first,uint16_t last){attack_first_=first;attack_last_=last;}
    // 8200, 8210: goal 520000 grows an arm and the tail again through an attack goal.
    bool attackClip(double clip) const { return (clip>=attack_first_ && clip<=attack_last_) || clip==8200 || clip==8210; }
    // Spatial questions of the goals (OriginalAiWorld::query), as the common enemies ask them.
    void setWorld(void* context,bool (*query)(void*,OriginalAiCall&)){world_context_=context;world_query_=query;}
private:
    static bool select(void*,const AsylumDemonInput&,AsylumAttackPlan&);
    static bool interrupt(void*,const AsylumDemonInput&,uint32_t,AsylumAttackPlan&,bool&);
    static void reset(void*);
    static void complete(void*,int);
    OriginalAiInput observation(const AsylumDemonInput&)const;
    bool decode(const AsylumDemonInput&,AsylumAttackPlan&);
    bool decodePlan(const AsylumDemonInput&,AsylumAttackPlan&);
    bool conditionals(const AsylumDemonInput&);
    OriginalAi* vm_=nullptr;
    int actor_=-1,last_result_=0;
    uint32_t entity_=1810800,think_=223200,if_calls_=0;
    void* world_context_=nullptr;
    bool (*world_query_)(void*,OriginalAiCall&)=nullptr;
    float seconds_=0;
    bool failed_=false;
    bool activated_=false;
    uint32_t decisions_=0;
    uint32_t interrupt_calls_=0,interrupt_responses_=0;
    char error_[192]{};
    OriginalGoalPlan pending_{};
    OriginalGoalCounters goal_counters_{};
    uint8_t cursor_=0;
    uint16_t attack_first_=3000,attack_last_=3023;
};
}
