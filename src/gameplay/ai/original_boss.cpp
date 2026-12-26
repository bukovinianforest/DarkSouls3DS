#include "original_boss.h"
#include "common_goal_policy.h"
#include <cmath>
#include <cstdio>
namespace ds::gameplay {
namespace {
// GOAL_COMMON_SpinStep clips: the 701 backstep (Asylum Demon/Taurus) and the Gargoyle 702/703 steps and
// 711-713 jump-steps, each only when the owner reports the source clip.
bool stepClip(const AsylumDemonInput& in,float clip) {
    if(clip==701)return in.backstep_available;
    const float clips[]={702,703,711,712,713,700,710,720,721,722,723};
    for(unsigned i=0;i<sizeof(clips)/sizeof(clips[0]);++i)if(clip==clips[i])return (in.step_clips>>i)&1;
    return false;
}
}
bool OriginalBoss::attach(OriginalAi& vm,AsylumDemonController& c) {
    return attachSource(vm,c,"m18_01_00_00",1810800,223200,223200);
}
bool OriginalBoss::attachSource(OriginalAi& vm,AsylumDemonController& c,const char* map,uint32_t entity,uint32_t goal,uint32_t think) {
    vm_=&vm;entity_=entity;think_=think;actor_=vm.attach(map,entity,goal,think);
    if(actor_<0)return false;
    c.setSourceDecision(this,select,reset);c.setSourceInterrupt(interrupt);
    c.setSourceCompletion(complete);return true;
}
void OriginalBoss::reset(void* p) {
    auto& s=*static_cast<OriginalBoss*>(p);s.vm_->reset(s.actor_);s.seconds_=0;s.failed_=false;s.activated_=false;s.pending_={};s.cursor_=0;s.last_result_=0;
}
void OriginalBoss::complete(void* p,int result) {
    auto& s=*static_cast<OriginalBoss*>(p);
    if(result!=1&&result!=-1)return;
    s.last_result_=result;
    // A blocked/expired native stage cannot resume dependent attacks against a stale
    // target. Replan through the original Activate, not a substituted C++ attack.
    // This conservative failure policy does not claim the full native GOAL scheduler.
    if(result<0){s.pending_={};s.cursor_=0;}
}
OriginalAiInput OriginalBoss::observation(const AsylumDemonInput& in)const {
    OriginalAiInput o;const auto d=in.player_feet-in.boss_feet;
    o.distance=(in.target_distance_known||in.target_distance>=0)?in.target_distance:std::sqrt(d.x*d.x+d.z*d.z);
    o.distance_xz=in.target_distance_xz;o.distance_xz_known=in.target_distance_known;
    o.distance_y=d.y;o.seconds=seconds_;o.health_ratio=in.health_ratio;
    o.feet=in.boss_feet;o.player=in.player_feet;o.yaw=in.boss_yaw;o.positions_valid=true;
    o.target_angle=std::remainder(std::atan2(d.x,d.z)-in.boss_yaw,6.28318530718f);
    if(const auto* data=vm_->data())if(const auto* b=data->binding(entity_))o.home=Vec3(b->position[0],b->position[1],b->position[2]);
    o.observe[0]=in.observe_dummy3;o.observe[1]=in.observe_dummy4;
    o.observe[2]=in.observe_dummy_extra;o.observe_mask=in.observe_mask;
    o.known_parts=in.known_parts;o.broken_parts=in.broken_parts;
    o.event_request=in.source_event_request;
    o.stances=in.stances;o.stance_count=in.stance_count;o.stance=in.stance;
    o.effects=in.effects;o.target_effects=in.target_effects;
    if(in.source_home_known)o.home=in.source_home;
    o.friend_known=in.friend_known;o.friend_feet=in.friend_feet;o.friend_distance=in.friend_distance;
    const uint32_t ids[]={1812350,1812351,1812352,1812990,1812996};
    const uint8_t bits[]={Balcony,IndoorLeft,IndoorRight,Arena,Ground};
    for(unsigned i=0;i<5;++i)if(in.regions&bits[i])o.regions[o.region_count++]=ids[i];
    o.animation=in.clip_id;o.attack_finished=in.clip_finished;o.battle_state=2;
    o.can_combo=in.source_combo;o.hit_attack=in.attack_hit;
    o.attacking=attackClip(in.clip_id)&&!in.clip_finished;
    o.path_failed=in.movement_blocked;o.last_goal_result=last_result_;
    o.subgoal_count=pending_.count-cursor_;o.world_context=world_context_;o.world_query=world_query_;return o;
}
bool OriginalBoss::interrupt(void* p,const AsylumDemonInput& in,uint32_t mask,AsylumAttackPlan& out,bool& handled) {
    auto& s=*static_cast<OriginalBoss*>(p);handled=false;if(s.failed_)return false;
    if(!s.activated_)return true; // original Activate establishes attack-distance globals first
    auto o=s.observation(in);o.interrupts=mask|s.vm_->observe(s.actor_,o);
    if(!o.interrupts)return true;
    ++s.interrupt_calls_;
    OriginalGoalPlan plan;
    if(!s.vm_->decide(s.actor_,o,plan,true)) {
        s.failed_=true;std::snprintf(s.error_,sizeof(s.error_),"%s",s.vm_->error());return false;
    }
    handled=plan.handled;if(!handled)return true;
    ++s.interrupt_responses_;
    s.goal_counters_.received(plan);
    s.pending_=plan;s.cursor_=0;return s.decode(in,out);
}
bool OriginalBoss::select(void* p,const AsylumDemonInput& in,AsylumAttackPlan& out) {
    auto& s=*static_cast<OriginalBoss*>(p);if(s.failed_)return false;
    if(s.entity_==1810800 && (!in.source_regions_valid || !in.balcony_clips_available))return false;
    if(s.cursor_>=s.pending_.count) {
        if(!s.vm_->decide(s.actor_,s.observation(in),s.pending_)) {
            s.failed_=true;std::snprintf(s.error_,sizeof(s.error_),"%s",s.vm_->error());return false;
        }
        s.cursor_=0;s.activated_=true;++s.decisions_;
        s.goal_counters_.received(s.pending_);
    }
    return s.decode(in,out);
}
bool OriginalBoss::decode(const AsylumDemonInput& in,AsylumAttackPlan& out) {
    const bool ok=decodePlan(in,out);
    if(ok)goal_counters_.decoded+=out.count?out.count:out.source_goals[0]?1:0;
    return ok;
}
bool OriginalBoss::decodePlan(const AsylumDemonInput& in,AsylumAttackPlan& out) {
    if(!conditionals(in))return false;
    AsylumAttackPlan c;c.original=true;c.track_target=true;c.act=uint8_t(pending_.action);
    c.turn=pending_.action!=4&&pending_.action!=8&&pending_.action!=9&&pending_.action<12;
    if(cursor_>=pending_.count){c.kind=AsylumSourceAction::Wait;c.seconds=0;out=c;return true;}
    const auto& asked=pending_.goals[cursor_];
    auto attack=[](uint32_t id){return id==2100||id==2102||id==2103||id==2104||id==2210||id==2211||id==2220||id==2221||
                                       id==2230||id==2231||id==2250||id==2252||id==2253||id==2254;};
    if(pending_.goals[cursor_].id==2015) {
        const auto& g=pending_.goals[cursor_++];
        if(g.count<5||g.params[1]<0)goto unsupported;
        c.approach=g.params[1];c.track_target=g.params[0]==0;
        c.face_target=!c.track_target && g.params[2]==0;
        if(!c.track_target && !vm_->point(actor_,int(g.params[0]),observation(in),c.destination,g.event_target))goto unsupported;
        c.kind=AsylumSourceAction::Move;c.seconds=g.life;c.run=g.params[3]==0;
        c.source_life_success=originalGoalTruthy(g,6);
        c.source_goals[0]=g.id;out=c;return true;
    }
    while(cursor_<pending_.count && attack(pending_.goals[cursor_].id) && c.count<3) {
        const auto& g=pending_.goals[cursor_];
        // Independent Attack/ComboAttack children retain their own preparation.
        // Only Repeat/Final extend a currently decoded combo, as for Hollow.
        if(c.count && g.id!=2210 && g.id!=2211 && g.id!=2231 && g.id!=2252)break;
        if(g.count<2||!attackClip(g.params[0]))goto unsupported;
        if(g.params[1]!=0 && g.params[1]!=-2) {      // -2, TARGET_NONE: where it stands
            if(c.count || !vm_->point(actor_,int(g.params[1]),observation(in),c.destination,g.event_target))goto unsupported;
            c.point_target=true;
        }
        c.source_goals[c.count]=g.id;c.attack_lifetime[c.count]=g.life;
        const auto* profile=vm_->data()?vm_->data()->think(think_):nullptr;
        if(!(g.nil_mask&4) && !(g.boolean_mask&4) &&
           sourceAttackLimit(g.count>2?g.params[2]:0,profile?profile->distance:nullptr,c.attack_distance[c.count]))
            c.attack_distance_known|=uint8_t(1u<<c.count);
        const auto turn=sourceAttackTurn(g.id,g.params,g.count);
        c.attack_turn_seconds[c.count]=turn.seconds;c.attack_turn_radians[c.count]=turn.radians;
        c.clips[c.count++]=uint16_t(g.params[0]);++cursor_;
    }
    if(c.count){out=c;return true;}
    if(cursor_>=pending_.count)goto unsupported;
    {
        const auto& g=pending_.goals[cursor_++];c.seconds=g.life;c.source_goals[0]=g.id;
        if(g.id==2000)c.kind=AsylumSourceAction::Wait;
        else if(g.id==2001 && g.count) {
            if(g.params[0]!=0) {
                if(!vm_->point(actor_,int(g.params[0]),observation(in),c.destination,g.event_target))goto unsupported;
                c.point_target=true;
            }
            c.kind=AsylumSourceAction::Turn;c.turn_tolerance=sourceTurnTolerance(g.count>1?g.params[1]:0);
        }
        else if(g.id==2016 && g.count>=2 && g.params[0]==0 && g.params[1]>=0) {
            c.kind=AsylumSourceAction::Leave;c.approach=g.params[1];
        }
        else if(g.id==2018 && g.count>=3 && g.params[0]==0 && g.params[1]>=0 && g.params[2]>=g.params[1]) {
            // KeepDist, native 0x60CD10: to the target or away from it until the distance is between the two.
            const float distance=observation(in).distance;
            if(distance>=g.params[1] && distance<=g.params[2])return decodePlan(in,out);
            c.approach=g.params[distance>g.params[2]?2:1];
            if(distance>g.params[2])c.kind=AsylumSourceAction::Move,c.run=g.count>4 && !originalGoalTruthy(g,4);
            else c.kind=AsylumSourceAction::Leave;
        }
        else if(g.id==2017 && g.count>=3 && g.params[0]==0) {
            c.kind=AsylumSourceAction::Side;c.source_side=originalGoalPositive(g,1)?1:-1;
            c.source_life_success=originalGoalPositive(g,4);
        } else if(g.id==2020 && g.count && stepClip(in,g.params[0])) {
            c.kind=AsylumSourceAction::Step;c.clips[0]=uint16_t(g.params[0]);c.count=1;c.turn=false;
        } else goto unsupported;
    }
    out=c;return true;
unsupported:
    failed_=true;std::snprintf(error_,sizeof(error_),"entity %lu unsupported source GOAL at %u; no substituted attack (%lu, %.0f)",(unsigned long)entity_,unsigned(cursor_),
                              (unsigned long)asked.id,double(asked.count?asked.params[0]:0));
    pending_={};cursor_=0;return false;
}
}

namespace ds::gameplay {
bool OriginalBoss::conditionals(const AsylumDemonInput& in) {
    for(unsigned budget=0;cursor_<pending_.count && pending_.goals[cursor_].id==1000;++budget) {
        if(budget>=24){failed_=true;std::snprintf(error_,sizeof(error_),"boss If callback budget exceeded");return false;}
        const auto g=pending_.goals[cursor_++];
        if(g.count!=1 || !std::isfinite(g.params[0]) || std::floor(g.params[0])!=g.params[0] || g.params[0]<0 || g.params[0]>1000){failed_=true;return false;}
        OriginalGoalPlan add;++if_calls_;
        if(!vm_->onIf(actor_,observation(in),int(g.params[0]),add)){failed_=true;std::snprintf(error_,sizeof(error_),"%s",vm_->error());return false;}
        goal_counters_.received(add);
        const unsigned tail=add.cleared||add.replan?0:pending_.count-cursor_;
        if(add.front_count>add.count || unsigned(add.count)+tail>24){failed_=true;return false;}
        OriginalGoalPlan next=add;next.count=next.front_count=0;
        for(unsigned j=0;j<add.front_count;++j)next.goals[next.count++]=add.goals[j];
        for(unsigned j=0;j<tail;++j)next.goals[next.count++]=pending_.goals[cursor_+j];
        for(unsigned j=add.front_count;j<add.count;++j)next.goals[next.count++]=add.goals[j];
        pending_=next;cursor_=0;
    }
    return true;
}
}
