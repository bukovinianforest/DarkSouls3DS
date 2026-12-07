#pragma once
#include "engine/combat/boss_actor.h"
#include "engine/nav/nav_query.h"
namespace ds::runtime {
// Map-owned bounded observations, never an input to movement or AI. No heap/SD
// activity in add(). Unavailable clearance/LOS/hit-filter data remain UNKNOWN.
struct TaurusMovementSample {
    uint64_t step=0;uint32_t frame=0,clip=0,goal=0,state=0,completion=0;
    float dt=0,time=0,yaw=0,radius=0,height=0,player_hp=0,player_sp=0,boss_hp=0;
    Vec3 before,after,player,root,destination;
    bool blocked=false,grounded=false,boss_grounded=false,has_destination=false,model_resident=false;
    uint8_t boss_regions=0,player_regions=0;
    LargeBodyDiagnostics physical{};
    NavStatus nav_status=NavStatus::InvalidMesh;
    int32_t start_poly=-1,end_poly=-1;
    uint32_t replans=0,path_count=0,segment=0;
    uint32_t decisions=0,linear_free=0,heap_used=0;
    Vec3 points[8]{};
    char part[16]{};
};
class TaurusMovementTrace {
public:
    static constexpr unsigned kCapacity=16;
    static constexpr unsigned kMilestones=8;
    void clear(){head_=size_=events_=repeat_=milestone_mask_=0;have_previous_=have_first_block_=false;}
    void add(const TaurusMovementSample& sample) {
        // Retain the first up/down lifecycle independently of the rolling tail.
        // Repeated attacks cannot overwrite these observations; no actor writes.
        const auto pin=[&](unsigned n,bool condition) {
            if(condition && !(milestone_mask_&(1u<<n))){milestones_[n]=sample;milestone_mask_|=1u<<n;}
        };
        pin(0,sample.clip==3009);
        pin(1,sample.clip==3009 && !sample.boss_grounded && length(sample.after-sample.before)>.001f);
        pin(2,(milestone_mask_&1u) && sample.clip!=3009 && (sample.boss_regions&8u) && sample.boss_grounded);
        pin(3,(milestone_mask_&4u) && sample.decisions>milestones_[2].decisions && (sample.boss_regions&8u));
        pin(4,sample.clip==3008);
        pin(5,sample.clip==3008 && !sample.boss_grounded && length(sample.after-sample.before)>.001f);
        pin(6,(milestone_mask_&16u) && sample.clip!=3008 && (sample.boss_regions&4u) && sample.boss_grounded);
        pin(7,(milestone_mask_&64u) && sample.decisions>milestones_[6].decisions && (sample.boss_regions&4u));
        if(sample.blocked && !have_first_block_){first_block_=sample;have_first_block_=true;}
        uint32_t triangle=~0u;
        for(unsigned i=0;i<sample.physical.sweep_count;++i)if(sample.physical.sweeps[i].contact){triangle=sample.physical.sweeps[i].hit.surface.triangle;break;}
        const bool changed=!have_previous_ || sample.clip!=previous_clip_ || sample.goal!=previous_goal_ ||
            sample.state!=previous_state_ || triangle!=previous_triangle_ || sample.boss_regions!=boss_regions_ ||
            sample.player_regions!=player_regions_ || sample.completion!=0;
        repeat_=sample.blocked?repeat_+1:0;
        if(changed || (sample.blocked && (repeat_==1 || repeat_%60==0))) {
            samples_[(head_+size_)%kCapacity]=sample;
            if(size_<kCapacity)++size_;else head_=(head_+1)%kCapacity;
            ++events_;
        }
        have_previous_=true;previous_clip_=sample.clip;previous_goal_=sample.goal;
        previous_state_=sample.state;previous_triangle_=triangle;
        boss_regions_=sample.boss_regions;player_regions_=sample.player_regions;
    }
    unsigned count()const{return size_;}unsigned events()const{return events_;}
    unsigned overwritten()const{return events_>size_?events_-size_:0;}
    const TaurusMovementSample* milestone(unsigned n)const{return n<kMilestones && (milestone_mask_&(1u<<n))?&milestones_[n]:nullptr;}
    const TaurusMovementSample& at(unsigned i)const{return samples_[(head_+i)%kCapacity];}
    const TaurusMovementSample* firstBlock()const{return have_first_block_?&first_block_:nullptr;}
private:
    TaurusMovementSample samples_[kCapacity]{};
    TaurusMovementSample milestones_[kMilestones]{};
    TaurusMovementSample first_block_{};bool have_first_block_=false;
    unsigned head_=0,size_=0,events_=0,repeat_=0,milestone_mask_=0;
    uint32_t previous_clip_=0,previous_goal_=0,previous_state_=0,previous_triangle_=~0u;
    uint8_t boss_regions_=0,player_regions_=0;bool have_previous_=false;
};
} // namespace ds::runtime
