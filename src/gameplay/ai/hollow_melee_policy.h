#pragma once
#include <cstdint>
#include "engine/math3d.h"

namespace ds::gameplay {
// Supported source goals 250000 (sword) / 250004 (unarmed passive).
// 250000 chunk SHA256 d8b971f459784f02519daf606ae034aadc414537dbef9680e6d537688b138936.
// 250004 chunk SHA256 b5b6b3d1b7fe231dff8270a6f6124298b6b0ca18b40afa7072900c947cd10973.
// Native GOAL cancellation/post-action interrupts are not emulated; see gameplay report.
enum class HollowMeleePolicy : uint8_t { Legacy, Sword, Passive, Torch, Heavy };
enum class HollowTactic : uint8_t { Wait, Side, Leave, Step, MovePoint, Turn, ApproachPlayer, AnimationAction };
struct HollowMeleePlan {
    uint32_t clips[16]{};
    uint8_t count=0;
    float reach=1.7f,duration=1,angle=0;
    HollowTactic tactic=HollowTactic::Wait;
    bool then_side=false,guard=false;
    Vec3 destination;
    bool run=false,face_target=true;
    bool turn_in_action=false; // keeps facing the target through an animation action (a cast)
    bool movement_defined=false;
    bool turn_to_point=false;  // Turn faces `destination`, a place of the map
    bool around_host=false; // Approach, Leave and Side keep to a helper's host instead of the target
    bool source_life_success=false; // source child succeeds on lifetime end, not only on reaching its target
    uint32_t step_clip=0, unsupported_action=0, animation_action=0;
    float attack_lifetime[16]{}; // original child-GOAL lifetime; ignored for legacy plans
    float attack_turn_seconds[16]{}, attack_turn_radians[16]{}; // original CommonAttack wrapper
    bool source_timed_attacks=false;
    bool source_attack=false; // an explicit source ApproachTarget already owns locomotion
    uint32_t source_goal=0;
    uint32_t attack_goals[16]{};
    float attack_distance[16]{}; // resolved original distType, not the approach-ring radius
    uint16_t attack_distance_known=0;
    float turn_tolerance=0.05f; // legacy fallback; source Turn supplies its own degrees
};
inline HollowMeleePlan hollowSwordPlan(float distance,uint32_t action_roll,uint32_t fate_roll,uint32_t fate2_roll) {
    const unsigned action=1+action_roll%100,fate=1+fate_roll%100,fate2=1+fate2_roll%100;
    unsigned a=35,b=35,c=30;
    if(distance>=8){a=5;b=5;c=10;}
    else if(distance>=4){a=20;b=10;c=10;}
    else if(distance>=2.5f){a=30;b=30;c=20;}
    HollowMeleePlan p;p.count=1;
    if(action<=a){p.clips[0]=3008;p.reach=1;}
    else if(action<=a+b) {
        p.clips[0]=3000;p.reach=1.7f;
        if(fate>10){p.clips[1]=3001;p.count=2;}
        if(fate>30){p.clips[2]=fate<=80 ? 3002 : 3003;p.count=3;}
    } else if(action<=a+b+c){p.clips[0]=3003;p.reach=1.8f;}
    else {
        // Source Act07 reuses fate for the >=6 branch: <=20 also implies <=50, hence no combo there.
        if(distance>=6 && fate<=20){p.clips[0]=3006;p.reach=7.5f;}
        else {
            if(distance>=4 && fate2<=50){p.clips[0]=3005;p.reach=6;}
            else {p.clips[0]=3004;p.reach=4;}
            if(fate>50){p.clips[1]=3007;p.count=2;}
        }
    }
    return p;
}
inline HollowMeleePlan hollowPassivePlan(float distance,uint32_t action_roll,uint32_t time_roll,uint32_t side_roll) {
    unsigned wait=20,side=10;
    if(distance>=8){wait=100;side=0;}
    else if(distance>=4){wait=80;side=20;}
    else if(distance>=2.5f){wait=60;side=30;}
    const unsigned roll=1+action_roll%100;
    HollowMeleePlan p;p.duration=1+2*float(time_roll%10001)/10000;
    p.tactic=roll<=wait ? HollowTactic::Wait : roll<=wait+side ? HollowTactic::Side : HollowTactic::Leave;
    p.reach=5;
    p.angle=float(30+(side_roll/2)%16)*0.01745329251994329577f*(side_roll%2 ? 1 : -1);
    return p;
}
// Original 250001_battle + aiCommon HumanCommon_Approach_and_ComboAtk.
// Logical IDs are resolved through the actor's NpcParam.animIdOffset in the FSM output.
inline HollowMeleePlan hollowTorchPlan(float distance,uint32_t action_roll,uint32_t fate_roll,uint32_t fate2_roll) {
    unsigned a=30,b=70,c=0;
    if(distance>=9){a=15;b=0;c=25;}
    else if(distance>=6){a=20;b=5;c=40;}
    else if(distance>=3.5f){a=10;b=40;c=25;}
    const unsigned action=1+action_roll%100,fate=1+fate_roll%100,fate2=1+fate2_roll%100;
    HollowMeleePlan p;p.count=1;
    if(action<=a){p.clips[0]=3006;p.reach=1.6f;}
    else if(action<=a+b){p.clips[0]=3000;p.reach=2;if(fate>30){p.clips[1]=3001;p.count=2;}}
    else if(action<=a+b+c){p.clips[0]=3002;p.reach=6;}
    else if(distance>=6.7f && fate<=20){p.clips[0]=3005;p.reach=8.2f;}
    else if(distance>=4.6f && fate2<=50){p.clips[0]=3004;p.reach=6.1f;}
    else {p.clips[0]=3003;p.reach=3.9f;}
    return p;
}
// 255001_battle. Healing remains unsupported until its native HP event is recovered.
// NpcParam's PARAMDEF specifies base-ID fallback when offset+ID is absent.
inline HollowMeleePlan hollowHeavyPlan(float distance,bool guarding,bool low_hp,uint32_t action_roll,uint32_t fate_roll,uint32_t guard_roll=0) {
    unsigned a,b,c,kick,heal,far;
    if(low_hp) {
        if(distance>=4.5f){a=5;b=5;c=5;kick=0;heal=75;far=10;}
        else if(distance>=3){a=15;b=15;c=10;kick=0;heal=50;far=10;}
        else {a=15;b=20;c=20;kick=10;heal=35;far=0;}
    } else if(distance>=8){a=10;b=10;c=0;kick=0;heal=0;far=80;}
    else if(distance>=4){a=20;b=20;c=10;kick=0;heal=0;far=50;}
    else if(distance>=2.5f) {
        if(guarding){a=10;b=10;c=15;kick=50;heal=0;far=15;}
        else {a=30;b=30;c=10;kick=0;heal=0;far=30;}
    } else if(guarding){a=10;b=10;c=10;kick=70;heal=0;far=0;}
    else {a=20;b=40;c=40;kick=0;heal=0;far=0;}
    const unsigned action=1+action_roll%100,fate=1+fate_roll%100;
    HollowMeleePlan p;p.count=1;p.guard=1+guard_roll%100<=75;
    if(action<=a){p.clips[0]=3003;p.reach=2;}
    else if(action<=a+b) {
        p.clips[0]=3000;p.reach=2.1f;
        if(fate>10){p.clips[1]=3001;p.count=2;}
        if(fate>30){p.clips[2]=3002;p.count=3;}
        // Source's final `elseif fate<=80` follows `<=85`: unreachable, no invented combo.
        if(fate>85){p.count=0;p.duration=0.5f;p.unsupported_action=3000;}
    } else if(action<=a+b+c){p.clips[0]=3004;p.reach=2;}
    else if(action<=a+b+c+kick){p.clips[0]=3009;p.clips[1]=3004;p.count=2;p.reach=1.8f;}
    else if(action<=a+b+c+kick+heal){p.count=0;p.duration=0.5f;p.unsupported_action=3200;}
    else {p.clips[0]=3005;p.reach=4.1f;}
    (void)far; // weights sum to100; final branch is Act07
    return p;
}
inline bool sourceMelee(HollowMeleePolicy p) {
    return p==HollowMeleePolicy::Sword || p==HollowMeleePolicy::Torch || p==HollowMeleePolicy::Heavy;
}
inline HollowMeleePlan hollowAfterAttack(HollowMeleePolicy policy,uint32_t action_roll,uint32_t time_roll,uint32_t side_roll,unsigned friends) {
    HollowMeleePlan p;p.duration=0;
    const unsigned roll=1+action_roll%100;
    const unsigned none=policy==HollowMeleePolicy::Torch ? 50 : 60;
    const unsigned back=policy==HollowMeleePolicy::Torch ? 15 : 10;
    if(roll<=none)return p;
    p.angle=float(30+(side_roll/2)%16)*0.01745329251994329577f*(side_roll%2 ? 1 : -1);
    if(roll<=none+10 && friends<2){p.tactic=HollowTactic::Leave;p.reach=2;p.duration=2.5f;p.then_side=true;}
    else if(roll<=none+10+back){p.tactic=HollowTactic::Leave;p.reach=3;p.duration=2.5f;}
    else if(policy!=HollowMeleePolicy::Heavy){p.duration=0.5f+0.5f*float(time_roll%10001)/10000;}
    else {p.tactic=HollowTactic::Step;p.step_clip=roll<=90 ? 701 : side_roll%2 ? 702 : 703;p.duration=5;}
    return p;
}
} // namespace ds::gameplay
