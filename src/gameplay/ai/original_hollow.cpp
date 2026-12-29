#include "original_hollow.h"
#include "common_goal_policy.h"
#include "crossbow_variant_source.h"
#include "gameplay/combat/equipment_combat.h"
#include "gameplay/combat/people_source.h"
#include "gameplay/progression/black_knights.h"
#include "gameplay/progression/burg_encounters.h"
#include "gameplay/progression/map_encounters.h"
#include "gameplay/progression/parish_special_tables.h"
#include "gameplay/progression/world_maps.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

namespace ds::gameplay {
namespace {
bool attack(uint32_t id) {return id==2100||id==2102||id==2210||id==2211||id==2220||id==2221||id==2230||id==2231||id==2103||id==2104||id==2254;}
bool oscarMotionBinding(const OriginalBinding* b) {
    return b && !std::strcmp(b->model,"c0000") && b->category_right==0 &&
           ((b->entity==6024 && b->weapon_right==209008) ||
            (b->entity==6270 && b->weapon_right==201010) ||
            (b->entity==6001 && b->npc==6000 && b->initial==6000 && b->goal==6000 &&
             b->weapon_right==206003 && b->weapon_left==1472003)); // reviewed DSAP straight swords only
}
}
bool OriginalHollow::humanoid()const { return oscarMotionBinding(binding_) || people::byKey(entity_); }
bool OriginalHollow::attach(OriginalAi& vm,uint32_t entity,uint32_t goal,uint32_t think,float range,bool admirer,const char* map,const char* part) {
    think_=think;entity_=entity;
    vm_=&vm;actor_=vm.attach(map,entity,goal,think,part);attack_range_=range;failed_=false;
    approach_reach_=range;admirer_=admirer;
    binding_=vm.data()?(part?vm.data()->bindingByPart(part):vm.data()->binding(entity)):nullptr;return actor_>=0;
}
void OriginalHollow::configure(HollowAiSettings& s) {
    s.source_context=this;s.source_plan=next;s.source_interrupt=interrupt;s.source_reset=reset;s.source_complete=complete;
    s.source_body_radius=-1;
    if(binding_)s.source_body_radius=binding_->radius;
    // Enemies of the data-driven maps keep a target they no longer see for NpcThinkParam.SightTargetForgetTime (native 0x52C230,
    // 0x61A0D0: thirtieths of a second, 600 for nearly all).
    if(const auto* t=map_encounter::byKey(entity_) && vm_->data()?vm_->data()->think(think_):nullptr;t && t->sense[5]>0) {
        s.lose_target_seconds=t->sense[5]/30;s.as_original=true;
        s.vertical_range=std::fmax(s.vertical_range,t->sense[0]); // the cone of its eyes limits the height, not a band of metres
    }
    // Use source pursuit distances only for reviewed map and part bindings.
    const auto* knight=binding_?black_knights::byKey(binding_->entity):nullptr;
    const auto* special=binding_?parish_special::byKey(binding_->entity):nullptr;
    const auto* profile=knight?black_knights::profile(knight->key):special;
    if(!profile && binding_ && world_maps::is(binding_->map,world_maps::Burg))
        profile=parishGarrisonByPart(binding_->part);
    const uint32_t map=knight?knight->map:world_maps::Burg;
    if(profile && binding_->think==profile->profile.think && binding_->goal==profile->profile.goal &&
       binding_->npc==profile->profile.npc && !std::strcmp(binding_->model,profile->model) &&
       !std::strcmp(binding_->part,profile->part) && world_maps::is(binding_->map,map)) {
        if(special) {
            // The standalone tower anibnd contains the original weapon family at local
            // IDs, even though NpcParam offsets the same family in the shared archive.
            for(unsigned k=0;k<special->count;++k) {
                const auto clip=special->clips[k];
                if(clip>=3000 && clip<=3014)s.melee_clips[clip-3000]=clip;
            }
        }
        const auto* t=vm_->data()->think(think_);
        if(t && (t->excel_mask & 5u)==5u && t->excel[2]>0 && t->excel[0]>0) {
            s.retained_target_range=t->excel[2];
            s.retained_home_range=t->excel[0];
        }
    }
}
void OriginalHollow::reset(void* ptr,bool full) {
    auto& s=*static_cast<OriginalHollow*>(ptr);s.pending_={};s.cursor_=0;s.script_goal_={};s.script_failed_=false;
    s.last_result_=full?0:-1;
    s.awaiting_action_=false;
    s.approach_reach_=s.attack_range_;
    s.goal_since_=-1;
    if(full){s.seconds_=0;s.failed_=false;s.activated_=false;s.vm_->reset(s.actor_);}
}
void OriginalHollow::complete(void* ptr,int result) {
    auto& s=*static_cast<OriginalHollow*>(ptr);
    if(result!=-1&&result!=1)return;
    s.last_result_=result;
    // Same conservative child-failure policy as OriginalBoss: a failed movement
    // cannot run its dependent attack or a success-only If callback.
    s.script_failed_=result<0 && s.script_goal_.id && s.pending_.count-s.cursor_>=s.script_tail_;
    if(s.script_failed_)s.awaiting_action_=false;
    else if(result<0){s.goal_since_=-1;s.pending_={};s.cursor_=0;s.awaiting_action_=false;s.approach_reach_=s.attack_range_;}
}
bool OriginalHollow::next(void* ptr,const HollowAiInput& in,HollowMeleePlan& out) {
    return static_cast<OriginalHollow*>(ptr)->sample(in,out);
}
OriginalAiInput OriginalHollow::observation(const HollowAiInput& in)const {
    OriginalAiInput o;const Vec3 d=in.player-in.feet;
    o.distance=std::sqrt(d.x*d.x+d.z*d.z);o.distance_y=d.y;
    o.distance_xz=o.distance;o.distance_xz_known=true;
    if(const auto* binding=binding_) {
        float native=0;
        const float radius=humanoid() && in.self_radius>=0 ? in.self_radius : binding->radius;
        if(sourceAttackDistance(d,radius,in.player_radius,native))o.distance=native;
    }
    o.target_angle=std::remainder(std::atan2(d.x,d.z)-in.yaw,6.28318530718f);
    o.health_ratio=in.health_ratio;o.target_guarding=in.player_guarding;
    o.player_health_ratio=in.player_health_ratio;
    o.friends=in.friends();o.role=in.attack_role;o.seconds=seconds_;o.admirer=admirer_;
    o.event_request=in.event_request;
    o.stances=in.stances;o.stance_count=in.stance_count;o.stance=in.stance;o.target_effects=in.target_effects;
    o.feet=in.feet;o.player=in.player;o.home=in.home;o.on_route=in.on_route;o.yaw=in.yaw;o.player_yaw=in.player_yaw;
    o.positions_valid=true;o.equipment_valid=true;
    if((o.escort=in.escort)) {
        const Vec3 to=in.host-in.feet;
        o.host=in.host;o.host_distance=length(to);o.host_health_ratio=in.host_health_ratio;
        if(binding_)sourceAttackDistance(to,humanoid() && in.self_radius>=0?in.self_radius:binding_->radius,in.host_radius,o.host_distance);
    }
    // Only a source-bound humanoid caller can report a completed hand-mode
    // transition. Legacy NPCs retain their previous one-hand observation.
    if(humanoid()) {
        o.weapon_slot[1]=in.weapon_slot;
        // After a change of weapons its script asks what it holds now, or it would change them again and again.
        const auto* person=in.weapon_slot?people::byKey(entity_):nullptr;
        if(person && person->source->weapons[1]) {
            const uint32_t held=person->source->weapons[1];const auto* launcher=rangedWeapon(held);
            o.category_right=launcher?launcher->bow?2:3:person->caster==held?4:0;
        }
        o.equipment_valid=in.humanoid_weapon_mode==HumanoidWeaponMode::OneHand ||
                          in.humanoid_weapon_mode==HumanoidWeaponMode::RightTwoHand;
        o.two_handed[0]=in.humanoid_weapon_mode==HumanoidWeaponMode::RightTwoHand;
    }
    for(int i=0;i<2;++i){o.nav_flags[i]=in.nav_flags[i];o.nav_valid[i]=in.nav_valid[i];}
    o.animation=in.animation;o.attacking=in.attack_active;o.attack_finished=in.attack_finished;
    if(crossbow_variant_source::supports(binding_) && in.variant_action_available) {
        o.effect_group[0]=5401;o.effect_group[1]=5402;o.active_group_effect=in.variant_effect;
    }
    o.can_combo=in.source_combo;o.can_move_cancel=in.source_move_cancel;o.hit_attack=in.attack_hit;
    o.path_failed=in.navigation_failed;o.battle_state=in.player_alive && !in.no_target?2:0;
    o.last_goal_result=last_result_;
    o.subgoal_count=pending_.count-cursor_;o.world_context=in.source_world;o.world_query=in.source_query;return o;
}
bool OriginalHollow::interrupt(void* ptr,const HollowAiInput& in,uint32_t mask,HollowMeleePlan& out,bool& handled) {
    auto& s=*static_cast<OriginalHollow*>(ptr);handled=false;
    if(s.failed_||!s.vm_||s.actor_<0)return false;
    if(!s.activated_)return true;
    auto o=s.observation(in);o.interrupts=mask|s.vm_->observe(s.actor_,o);
    if(!o.interrupts)return true;
    ++s.interrupt_calls_;
    OriginalGoalPlan p;
    if(!s.vm_->decide(s.actor_,o,p,true)) {
        s.failed_=true;std::snprintf(s.error_,sizeof(s.error_),"%s",s.vm_->error());return false;
    }
    handled=p.handled;
    if(handled) {++s.interrupt_responses_;s.script_goal_={};s.script_failed_=false;s.goal_counters_.received(p);s.pending_=p;s.cursor_=0;s.goal_since_=-1;s.awaiting_action_=false;
        s.approach_reach_=s.attack_range_;return s.decode(in,out);}
    return true;
}
bool OriginalHollow::sample(const HollowAiInput& in,HollowMeleePlan& out) {
    if(failed_||!vm_||actor_<0)return false;
    if(script_failed_) {
        // The script's own goal ends well (the queue goes on behind it) or takes its battle goal with it.
        script_failed_=false;goal_since_=-1;
        const bool well=vm_->childFailed(actor_,observation(in),script_goal_)==1;
        if(well)cursor_=uint8_t(pending_.count-script_tail_);
        else pending_={},cursor_=0,approach_reach_=attack_range_;
        last_result_=well?1:-1;script_goal_={};
    }
    if(cursor_>=pending_.count) {
        script_goal_={};goal_since_=-1;
        if(!vm_->decide(actor_,observation(in),pending_)){failed_=true;std::snprintf(error_,sizeof(error_),"%s",vm_->error());return false;}
        cursor_=0;activated_=true;++decisions_;
        goal_counters_.received(pending_);
        approach_reach_=attack_range_;
    }
    return decode(in,out);
}
bool OriginalHollow::completeAction(const HollowAiInput& in) {
    if(failed_ || !awaiting_action_ || !in.action_finished || in.action_failed || in.dead || in.staggered)return false;
    awaiting_action_=false;last_result_=1;
    if(cursor_>=pending_.count || pending_.goals[cursor_].id!=1000)return false;
    return conditionals(in);
}
// GOAL_COMMON_If=1000 (source ai_define/goal_list). Called at a confirmed native
// action completion or when the FSM requests its next action, never during the preceding clip.
// No new scheduler, recursion, allocations, or VM/source-bytecode edits are required.
bool OriginalHollow::conditionals(const HollowAiInput& in) {
    for(unsigned budget=0;cursor_<pending_.count && pending_.goals[cursor_].id==1000;++budget) {
        auto fail=[&](const char* why){
            ++if_failures_;failed_=true;pending_={};cursor_=0;
            std::snprintf(error_,sizeof(error_),"source If: %.180s",why);return false;
        };
        if(budget>=24)return fail("callback chain exceeded 24-goal budget");
        const OriginalGoal goal=pending_.goals[cursor_++];
        if(goal.count!=1 || (goal.nil_mask&1) || (goal.boolean_mask&1) ||
           !std::isfinite(goal.params[0]) || std::floor(goal.params[0])!=goal.params[0] ||
           double(goal.params[0])<std::numeric_limits<int>::min() ||
           double(goal.params[0])>std::numeric_limits<int>::max())return fail("invalid callback code");
        OriginalGoalPlan additions;
        ++if_calls_;
        if(!vm_->onIf(actor_,observation(in),int(goal.params[0]),additions))return fail(vm_->error());
        goal_counters_.received(additions);
        const unsigned tail=additions.cleared||additions.replan?0:pending_.count-cursor_;
        if(additions.front_count>additions.count || unsigned(additions.count)+tail>24)
            return fail("callback queue exceeded 24-goal capacity");
        OriginalGoalPlan merged=additions;
        merged.count=0;merged.front_count=0;
        for(unsigned i=0;i<additions.front_count;++i)merged.goals[merged.count++]=additions.goals[i];
        for(unsigned i=0;i<tail;++i)merged.goals[merged.count++]=pending_.goals[cursor_+i];
        for(unsigned i=additions.front_count;i<additions.count;++i)merged.goals[merged.count++]=additions.goals[i];
        pending_=merged;cursor_=0;
    }
    return true;
}
// A goal of the map's script inside its battle goal (the crystal lizard's flight and burrow): its goals take its place.
bool OriginalHollow::scriptGoal(const HollowAiInput& in) {
    const OriginalGoal goal=pending_.goals[cursor_];OriginalGoalPlan children;
    if(!vm_->expand(actor_,observation(in),goal,children))return false;
    const unsigned tail=pending_.count-cursor_-1;
    if(children.count+tail>24)return false;
    for(unsigned i=0;i<tail;++i)children.goals[children.count+i]=pending_.goals[cursor_+1+i];
    children.count=uint8_t(children.count+tail);children.cleared=children.replan=false;children.front_count=0;
    pending_=children;cursor_=0;script_goal_=goal;script_tail_=uint8_t(tail);
    goal_counters_.received(pending_);
    return true;
}
bool OriginalHollow::decode(const HollowAiInput& in,HollowMeleePlan& out) {
    const bool ok=decodePlan(in,out);
    if(ok)goal_counters_.decoded+=out.count?out.count:out.source_goal?1:0;
    return ok;
}
// Goals that only move it. True: `out` holds what to do now, or, left empty, the goal is over.
bool OriginalHollow::movement(const HollowAiInput& in,HollowMeleePlan& out) {
    const OriginalGoal g=pending_.goals[cursor_];
    const auto over=[&]{++cursor_;goal_since_=-1;out={};out.reach=approach_reach_;out.duration=0;return true;};
    const auto lost=[&]{pending_={};cursor_=0;goal_since_=-1;out.source_goal=g.id;out.tactic=HollowTactic::Wait;out.duration=0;return true;};
    if(g.id==2018 && g.count>=5 && g.params[0]==0 && g.params[1]>=0 && g.params[2]>=g.params[1]) {
        // KeepDist, native 0x60CD10: to the target or away from it until the distance is between the two.
        const float distance=observation(in).distance;
        if(distance>=g.params[1] && distance<=g.params[2])return over();
        const bool far=distance>g.params[2];
        out.tactic=far?HollowTactic::ApproachPlayer:HollowTactic::Leave;out.reach=g.params[far?2:1];
        out.movement_defined=true;out.run=!originalGoalPositive(g,4);out.guard=g.count>5 && g.params[5]>0;
        out.face_target=g.params[3]==0;out.duration=g.life;out.source_goal=g.id;++cursor_;return true;
    }
    if(g.id==2101 && g.count>=2 && g.params[0]>0 && g.params[1]==0) {
        // Guard, native 0x60C670: stands behind its shield for the goal's life. The end of it is a failure unless param 3 says
        // otherwise, and nothing the script queued behind a failed goal runs.
        out.tactic=HollowTactic::Wait;out.guard=true;out.movement_defined=true;out.duration=g.life;out.source_goal=g.id;++cursor_;
        if(g.count<4 || g.params[3]<=0)pending_.count=cursor_;
        return true;
    }
    if(g.id==2002 && g.count>=5 && g.params[0]==0) {
        // TurnAround (turnaround.lua): sideways round the target until it stands on that side of it. The way round is the
        // shorter one (GetTurnAroundOptimizedDirection, native 0x5B2590, compares the two).
        static constexpr float kSide[]={0,0,3.14159265f,-1.57079633f,1.57079633f}; // AI_DIR_TYPE: centre, front, back, left, right
        const int side=int(g.params[1]);
        if(side<1 || side>4)return false;
        const Vec3 from=in.feet-in.player;
        const float off=std::remainder(std::atan2(from.x,from.z)-in.player_yaw-kSide[side],6.28318531f);
        if(goal_since_<0)goal_since_=seconds_;
        if(std::fabs(off)<=g.params[2]*0.00872664626f)return over();
        const float left=g.life-(seconds_-goal_since_);
        if(left<=0)return originalGoalPositive(g,4)?over():lost();
        out.tactic=HollowTactic::Side;out.angle=off>0?-0.785398163f:0.785398163f;out.source_life_success=true;
        out.movement_defined=true;out.run=!originalGoalPositive(g,3);out.guard=g.count>5 && g.params[5]>0;
        out.duration=std::fmin(left,1.f);out.source_goal=g.id;return true;
    }
    if(g.id==2107 && roll_ && g.count>=3 && g.params[0]==700 && g.params[1]==0) {
        // ApproachStep, native 0x60B0F0: one step after another, without turning first, until the target is nearer than that.
        if(goal_since_<0)goal_since_=seconds_;
        if(observation(in).distance<g.params[2])return over();
        if(seconds_-goal_since_>=g.life)return lost();
        out.clips[0]=700;out.count=1;out.attack_goals[0]=2104;out.attack_lifetime[0]=g.life-(seconds_-goal_since_);
        out.attack_distance[0]=std::numeric_limits<float>::max();out.attack_distance_known=1;
        out.attack_turn_radians[0]=sourceTurnTolerance(180);
        out.source_timed_attacks=out.source_attack=true;out.source_goal=g.id;return true;
    }
    if(g.id==2019 && in.on_route && g.count>=5 && g.params[0]==103 && g.params[1]==0 && g.params[2]>=0 && binding_) {
        // MoveToSomewhere, native 0x60D590: over within its own radius and the goal's distance of the point.
        out.tactic=HollowTactic::MovePoint;out.destination=in.home;out.reach=binding_->radius+g.params[2];
        out.movement_defined=true;out.run=!originalGoalPositive(g,4);out.face_target=g.params[3]==0;
        out.duration=g.life;out.source_goal=g.id;++cursor_;return true;
    }
    return false;
}
bool OriginalHollow::decodePlan(const HollowAiInput& in,HollowMeleePlan& out) {
    out={};out.reach=approach_reach_;out.duration=0;
    if(!conditionals(in))return false;
    if(cursor_>=pending_.count)return true; // empty callback: next scheduler tick, no synthetic Wait
    if(pending_.goals[cursor_].id>=10000 && scriptGoal(in) && cursor_>=pending_.count)return true;
    if(crossbow_variant_source::supports(binding_) && in.variant_action_available) {
        const auto& g=pending_.goals[cursor_];
        if(g.id==2100 && g.count>=3 && !(g.nil_mask&7) && !(g.boolean_mask&7) &&
           (g.params[0]==3010 || g.params[0]==3011) && g.params[1]==-1) {
            ++cursor_;out.source_goal=g.id;out.duration=g.life;
            out.tactic=HollowTactic::AnimationAction;out.animation_action=uint32_t(g.params[0]);
            out.face_target=false;awaiting_action_=true;return true;
        }
    }
    const auto* person=people::byKey(entity_);
    if(person) {
        // Actions of its equipment. A change of hands or weapons is queued without a target (common_func2.lua).
        const auto& g=pending_.goals[cursor_];
        const uint32_t token=g.count && g.params[0]>=0 && g.params[0]<32?uint32_t(g.params[0]):~0u;
        const bool change=token==people::kSwitchHands || (token>=people::kChangeRight1 && token<=people::kChangeRight2);
        if(in.action_available && (attack(g.id) || g.id==2250) && (change || token==people::kMagicRight)) {
            ++cursor_;out.source_goal=g.id;out.duration=g.life;
            out.tactic=HollowTactic::AnimationAction;out.animation_action=token;
            out.turn_in_action=!change;
            awaiting_action_=true;return true;
        }
    }
    if(humanoid()) {
        const auto& g=pending_.goals[cursor_];
        // Original common_func2 NPC_{KATATE,RYOUTE}_Switch queues
        // NonspinningComboAttack(10, NPC_ATK_SwitchWep, TARGET_ENE_0, DIST_None,0).
        if(g.id==2250 && g.count>=4 && g.params[0]==8 && g.params[1]==0 &&
           g.params[3]==0 && in.action_available) {
            ++cursor_;out.source_goal=g.id;out.duration=g.life;
            out.tactic=HollowTactic::AnimationAction;out.animation_action=8;
            awaiting_action_=true;return true;
        }
        // Source NPC action tokens select the character's MoveParam motions,
        // not animations numbered9..18. The reviewed Oscar equipment is class3.
        if((attack(g.id)||g.id==2020) && g.count>=2 && g.params[1]==0) {
            const float token=g.params[0];uint32_t step=0;
            const uint32_t roll=person?person->roll:720;
            if(token==9)step=roll;else if(token==10)step=roll+1;
            else if(token==11)step=roll+2;else if(token==12)step=roll+3;
            else if(token==18)step=695;
            if(step) {
                ++cursor_;out.source_goal=g.id;out.duration=g.life;
                out.tactic=HollowTactic::Step;out.step_clip=step;return true;
            }
        }
    }
    if(pending_.goals[cursor_].id==2015) {
        const auto& g=pending_.goals[cursor_];
        out.source_life_success=originalGoalTruthy(g,6); // ApproachTarget_Update: Lua if isLifeSuccessGuard
        out.around_host=in.escort && g.count && g.params[0]==21;
        if(g.count>=5 && g.params[1]>=0 && g.params[0]!=0 && !out.around_host && vm_->point(actor_,int(g.params[0]),observation(in),out.destination)) {
            out.tactic=HollowTactic::MovePoint;out.duration=g.life;out.reach=g.params[1];
            out.run=g.params[3]==0;out.guard=g.params[4]>0;out.face_target=g.params[2]==0;
            out.source_goal=g.id;
            ++cursor_;return true;
        }
        // GetDist_Point measures from the body's side (KB 257): -1.8 m means that much inside of it.
        if(g.count>=5 && g.params[1]<0 && g.params[0]!=0 && !out.around_host && binding_ && binding_->radius+g.params[1]>0 &&
           vm_->point(actor_,int(g.params[0]),observation(in),out.destination)) {
            out.tactic=HollowTactic::MovePoint;out.duration=g.life;out.reach=binding_->radius+g.params[1];
            out.run=g.params[3]==0;out.guard=g.params[4]>0;out.face_target=false;
            out.source_goal=g.id;++cursor_;return true;
        }
        if(g.count<5||(g.params[0]!=0&&!out.around_host)||g.params[1]<0) {out.duration=0.5f;out.unsupported_action=g.id;++unsupported_;pending_={};cursor_=0;return true;}
        out.reach=g.params[1];out.guard=g.params[4]>0;
        out.face_target=g.params[2]==0;
        out.movement_defined=true;out.run=g.params[3]==0;out.duration=g.life;++cursor_;
        out.source_goal=g.id;
        if(!out.around_host)approach_reach_=out.reach;
        out.tactic=HollowTactic::ApproachPlayer;return true;
    }
    if(movement(in,out))return out.count || out.source_goal ? true : decodePlan(in,out);
    // The throws of the fortress' giant strike nobody and are aimed at a place of the map: neither sight nor distance matters.
    if(const auto& g=pending_.goals[cursor_];think_==286001 && g.id==2104 && g.count && g.params[0]>=3010 && g.params[0]<=3012) {
        ++cursor_;out.source_goal=g.id;out.duration=g.life;
        out.tactic=HollowTactic::Step;out.step_clip=uint32_t(g.params[0]);return true;
    }
    while(cursor_<pending_.count && attack(pending_.goals[cursor_].id) && out.count<16) {
        const auto& g=pending_.goals[cursor_];
        // Only Repeat/Final children extend the current combo. Another Attack or
        // ComboAttack starts a new preparation stage and must not bypass its own
        // pre-turn/cooldown admission by being flattened into a continuation.
        if(out.count && g.id!=2210 && g.id!=2211 && g.id!=2231)break;
        // -1, TARGET_SELF: a change of weapon, a blessing, a mimic that shuts. Nothing to turn to and nothing to reach.
        const bool own=g.count>=2 && g.params[1]==-1;
        if(g.count<2||(g.params[1]!=0 && !own))break;
        uint32_t motion=0;
        if(person) {
            const auto* resolved=g.params[0]>=0 && g.params[0]<32?people::motion(*person,people::Hand(in.weapon_slot?people::kRightSecond:people::kRight),
                uint32_t(g.params[0]),in.humanoid_weapon_mode,out.count?out.clips[out.count-1]:in.animation,
                out.count>0 || (in.attack_active && in.source_combo)):nullptr;
            if(!resolved)break;
            motion=resolved->clip;
        } else if(oscarMotionBinding(binding_)) {
            // This first profile is backed by Oscar's actual equipped sword.
            // Other humanoids/motion categories never acquire it by resemblance.
            if(!std::isfinite(g.params[0]) || g.params[0]<0 || std::floor(g.params[0])!=g.params[0] ||
               g.params[0]>1)break;
            const bool chain=out.count>0 || (in.attack_active && in.source_combo);
            const auto resolved=straightSwordNpcMotion(uint32_t(g.params[0]),in.humanoid_weapon_mode,
                                                       out.count?out.clips[out.count-1]:in.animation,chain);
            if(!resolved)break;
            motion=resolved.clip;
        } else {
            if(g.params[0]<3000||g.params[0]>3014)break;
            motion=uint32_t(g.params[0]);
        }
        if((g.id==2220||g.id==2221||g.id==2254) &&
           (g.count<5 || (g.nil_mask&24) || (g.boolean_mask&24)))break;
        out.attack_lifetime[out.count]=g.life;
        out.attack_goals[out.count]=g.id;
        const auto* profile=vm_->data()?vm_->data()->think(think_):nullptr;
        if(!(g.nil_mask&4) && !(g.boolean_mask&4) &&
           sourceAttackLimit(g.count>2?g.params[2]:0,profile?profile->distance:nullptr,out.attack_distance[out.count]))
            out.attack_distance_known|=uint16_t(1u<<out.count);
        if(own) {
            out.attack_distance[out.count]=std::numeric_limits<float>::max();
            out.attack_distance_known|=uint16_t(1u<<out.count);
        }
        const auto turn=own?SourceAttackTurn{0,sourceTurnTolerance(180)}:sourceAttackTurn(g.id,g.params,g.count);
        out.attack_turn_seconds[out.count]=turn.seconds;
        out.attack_turn_radians[out.count]=turn.radians;
        out.source_timed_attacks=true;
        out.source_attack=true;
        if(!out.count)out.source_goal=g.id;
        out.clips[out.count++]=motion;++cursor_;
    }
    if(out.count)return true;
    if(cursor_>=pending_.count)return true;
    const auto& g=pending_.goals[cursor_++];out.duration=g.life;out.source_goal=g.id;
    // A weapon-mode resource does not grant the separate ESD heal capability.
    // The source crossbow low-HP heal remains unsupported by this narrow adapter.
    if(g.id==2104 && g.count>=2 && g.params[0]==3200 && g.params[1]==0 && in.action_available &&
       !crossbow_variant_source::supports(binding_)) {
        out.tactic=HollowTactic::AnimationAction;out.animation_action=3200;
        awaiting_action_=true;return true;
    }
    if(g.id==2000) {out.tactic=HollowTactic::Wait;return true;}
    const bool host=in.escort && g.count && g.params[0]==21;
    out.around_host=host && (g.id==2016 || g.id==2017);
    if(g.id==2001 && g.count && g.params[0]==0) {
        out.tactic=HollowTactic::Turn;
        out.turn_tolerance=sourceTurnTolerance(g.count>1?g.params[1]:0);return true;
    }
    if(g.id==2001 && g.count && vm_->point(actor_,int(g.params[0]),observation(in),out.destination,g.event_target)) {
        out.tactic=HollowTactic::Turn;out.turn_to_point=true;
        out.turn_tolerance=sourceTurnTolerance(g.count>1?g.params[1]:0);return true;
    }
    if(g.id==2016 && g.count>=2 && (g.params[0]==0 || host)) {
        out.tactic=HollowTactic::Leave;out.reach=g.params[1];
        out.guard=g.count>=5&&g.params[4]>0;out.run=g.count>=4&&g.params[3]==0;return true;
    }
    if(g.id==2017 && g.count>=3 && (g.params[0]==0 || host)) {
        out.tactic=HollowTactic::Side;
        out.angle=g.params[2]*0.01745329251994329577f*(originalGoalPositive(g,1)?1:-1);
        out.guard=g.count>=6&&g.params[5]>0;out.run=g.count>=4&&g.params[3]==0;
        out.source_life_success=originalGoalPositive(g,4); // native SidewayMove_Update RVA60dd90
        return true;
    }
    if(g.id==2020 && g.count>=1 && (g.params[0]==701||g.params[0]==702||g.params[0]==703)) {
        out.tactic=HollowTactic::Step;out.step_clip=uint32_t(g.params[0]);return true;
    }
    // Unresolved effects/other native goals are never successful actions. In particular,
    // do not run a following If callback that would incorrectly set a heal-success cooldown.
    // Abandon this dependent source queue and expose a bounded unsupported-action wait.
    out.tactic=HollowTactic::Wait;out.duration=0.5f;
    out.unsupported_action=humanoid() ? g.id : attack(g.id)&&g.count ? uint32_t(g.params[0]) : g.id;++unsupported_;
    unsupported_goal_=g.id;unsupported_token_=g.count?g.params[0]:-1;
    pending_={};cursor_=0;awaiting_action_=false;
    return true;
}
} // namespace ds::gameplay
