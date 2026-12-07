#pragma once
#include <cstddef>
#include <cstdint>
#include "original_ai_data.h"

namespace ds::gameplay {
// Source GOAL queue emitted by the original Lua 5.0 functions. The gameplay adapter explicitly
// accepts/rejects native goals; the VM never moves actors, deals damage, or changes progression.
struct OriginalGoal {
    uint32_t id=0;
    float life=0, params[12]{};
    uint8_t count=0;
    bool dash=false;
    uint16_t nil_mask=0,boolean_mask=0; // retain Lua nil/false/0 distinction for native adapters
    uint32_t event_target=0; // POINT_EVENT identity when the source child was queued
};
// Lua wrappers use truthiness (numeric0 is true), while native goals commonly
// read GetParam()>0. Preserve the distinction retained by the existing VM pack.
inline bool originalGoalTruthy(const OriginalGoal& g,unsigned index) {
    return index<12 && index<g.count && !(g.nil_mask&(1u<<index)) &&
        (!(g.boolean_mask&(1u<<index)) || g.params[index]!=0);
}
inline bool originalGoalPositive(const OriginalGoal& g,unsigned index) {
    return index<12 && index<g.count && !(g.nil_mask&(1u<<index)) && g.params[index]>0;
}
struct OriginalGoalPlan {
    OriginalGoal goals[24]{};
    uint8_t count=0,front_count=0; // callback additions before/after the existing remaining queue
    int action=0;
    bool handled=false,cleared=false,replan=false;
};
struct OriginalGoalCounters {
    uint32_t queued=0,decoded=0,repeated=0,last_goal=0,last_clip=0,choices[24]{};
    void received(const OriginalGoalPlan& plan) {
        queued+=plan.count;
        for(unsigned i=0;i<plan.count;++i) {
            const auto& g=plan.goals[i];
            const uint32_t clip=g.count && g.params[0]>=3000 && g.params[0]<3024?uint32_t(g.params[0]):0;
            if(g.id==last_goal && clip==last_clip)++repeated;
            last_goal=g.id;last_clip=clip;
            if(g.id>=2100 && g.id<=2231 && g.count && g.params[0]>=3000 && g.params[0]<3024)
                ++choices[unsigned(g.params[0])-3000];
        }
    }
};
struct OriginalAiValue {
    enum class Type:uint8_t {Nil,Number,Boolean,String};
    Type type=Type::Nil;
    double number=0;
    const char* string=nullptr;
};
struct OriginalAiCall {
    const char* method=nullptr;
    OriginalAiValue args[16]{};
    uint8_t count=0;
    OriginalAiValue result{};
};
struct OriginalAiInput {
    float distance=0, distance_y=0, health_ratio=1, target_angle=0, seconds=0;
    float distance_xz=0;
    bool distance_xz_known=false; // a bound XYZ GetDist must not change the existing XZ observation
    uint32_t interrupts=0;
    int event_request=0, friends=0, role=0;
    bool target_guarding=false, observe[3]{};
    uint8_t known_parts=0,broken_parts=0;
    bool admirer=false;
    uint32_t regions[8]{};
    uint8_t region_count=0;
    Vec3 feet,player,home;
    float yaw=0,player_yaw=0;
    float player_health_ratio=1;
    bool positions_valid=false,equipment_valid=false,nav_valid[2]{};
    bool two_handed[2]{};
    uint8_t weapon_slot[2]{}; // current primary/secondary selection, ARM_L / ARM_R
    uint16_t nav_flags[2]{};
    uint32_t animation=0;
    // Explicit runtime-owned overrides of one reviewed, exclusive effect group.
    // Zero IDs leave the immutable NpcParam effects unchanged.
    uint32_t effect_group[2]{},active_group_effect=0;
    bool attacking=false,attack_finished=false,hit_attack=false,can_combo=false,can_move_cancel=false;
    int battle_state=0; // 0 idle, 1 caution, 2 battle; current existing controller state
    bool state_changed=false,path_failed=false;
    uint8_t subgoal_count=0;
    int last_goal_result=0;
    void* world_context=nullptr;
    bool (*world_query)(void*,OriginalAiCall&)=nullptr;
};
class OriginalAi {
public:
    OriginalAi()=default;
    ~OriginalAi();
    OriginalAi(const OriginalAi&)=delete;
    OriginalAi& operator=(const OriginalAi&)=delete;
    bool load(const char* path);
    bool load(const char* path,uint32_t actor_capacity); // bounded map roster; old API keeps 24 slots
    bool prepareMap(const char* map); // precompile source modules before gameplay; no lazy SD IO
    bool loadData(const char* path,const char* map);
    const OriginalAiData* data()const;
    void shutdown();
    int attach(const char* map,uint32_t entity,uint32_t goal,uint32_t think,const char* part=nullptr);
    void reset(int actor);
    // Residency: drop the actor's script environment (its globals and its copy of the module
    // functions become garbage for collect()); slot, binding and seed stay. The next reset()
    // rebuilds it.
    void release(int actor);
    bool released(int actor)const;
    void collect(); // one full collection, then the garbage bound re-armed
    bool decide(int actor,const OriginalAiInput&,OriginalGoalPlan&,bool interrupt=false);
    bool onIf(int actor,const OriginalAiInput&,int code,OriginalGoalPlan&);
    bool point(int actor,int target,const OriginalAiInput&,Vec3&,uint32_t event_target=0)const;
    uint32_t observe(int actor,const OriginalAiInput&); // original region/area observation edges
    // Host audit: compile/validate every unique chunk without running its native calls.
    bool validateAll(uint32_t& count);
    const char* error()const{return error_;}
    size_t memoryBytes()const;
    size_t actorStorageBytes()const;
    // Lua 5.0 reports both values in whole KiB, including not-yet-collected garbage.
    // This is an allocation sample, not a live-object or process heap high-water mark.
    size_t collectionThresholdBytes()const;
    // Garbage the VM may keep between full collections, in bytes (whole KiB). Lua 5.0 collects
    // stop-the-world over every retained source prototype and environment, about 40 ms on an
    // Old 3DS with the Burg roster. Zero, the default, collects after every decide/onIf call,
    // the only safe choice on a nearly full normal heap; the runtime raises it while the heap
    // has room. A lowered budget takes effect at the next call boundary.
    void setGarbageBudget(size_t bytes);
    size_t garbageBudget()const;
    uint32_t sourceCalls()const; // decide/onIf calls that reached the Lua VM
    // Full collections seen at call and environment boundaries; one Lua ran by itself inside a
    // call is counted at the boundary that follows it.
    uint32_t collections()const;
    uint32_t records()const;
    bool script(uint32_t record,char* map,size_t map_size,uint32_t* battle_goal)const;
private:
    struct Impl;
    Impl* impl_=nullptr;
    char error_[192]{};
};
} // namespace ds::gameplay
