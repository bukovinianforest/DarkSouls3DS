#include "hollow_ai_navigation.h"
#include "hollow_ai.h"
#include "../core/world_collision.h"

#include <cmath>

namespace ds::gameplay {

bool useHollowApproachGoal(const HollowAiOutput& output,bool ranged,const Vec3& last_known,
                          const Vec3& player,Vec3* anchor) {
    if(anchor)*anchor=(ranged || output.source_retreat || !output.target_visible)?last_known:player;
    const bool retreat=(ranged && output.state==HollowAiState::Retreat)||output.source_retreat;
    const bool approach=output.state==HollowAiState::Approach||output.source_approach;
    return output.move && (retreat || (ranged && output.state==HollowAiState::Chase) || output.source_approach ||
        (output.target_visible && (output.state==HollowAiState::Chase || approach)));
}

bool locateHollowGoal(const NavMesh& navmesh,const Vec3& requested,const NavFilter& filter,NavLocateResult* result) {
    NavLocateResult located;
    const auto how=locateOnNavmesh(navmesh,requested,2,4,0.75f,filter,&located);
    if(result)*result=located;
    const Vec3 delta=located.point.pos-requested;
    return how!=NavLocate::None && located.distance<=0.75f &&
           delta.x*delta.x+delta.z*delta.z<=0.25f && std::fabs(delta.y)<=0.65f;
}

bool HollowGoalFailure::blocks(const Vec3& goal,uint32_t revision) const {
    return active && revision==mesh_revision && goal.x==point.x && goal.y==point.y && goal.z==point.z;
}

void HollowGoalFailure::remember(const Vec3& goal,uint32_t revision) {
    active=std::isfinite(goal.x) && std::isfinite(goal.y) && std::isfinite(goal.z);
    point=goal;mesh_revision=revision;
}

bool findHollowRangedGoal(const NavMesh& navmesh,const WorldCollision& collision,Vec3 actor,Vec3 target,
                         float radius,bool retreat,uint16_t rejected_slots,
                         const Vec3* assigned,int assigned_count,NavPoint* goal,uint8_t* slot) {
    if(!goal || !slot || !std::isfinite(radius) || radius<=0 ||
       !std::isfinite(actor.x)||!std::isfinite(actor.y)||!std::isfinite(actor.z)||
       !std::isfinite(target.x)||!std::isfinite(target.y)||!std::isfinite(target.z))return false;
    NavFilter filter;filter.allow_ladder=filter.allow_drop=filter.allow_unknown=false;
    NavLocateResult start;
    if(locateOnNavmesh(navmesh,actor,1.5f,2.0f,0.75f,filter,&start)==NavLocate::None ||
       start.distance>0.75f || std::fabs(start.point.pos.y-actor.y)>0.65f)return false;
    const float dx=actor.x-target.x,dz=actor.z-target.z,current=std::sqrt(dx*dx+dz*dz);
    constexpr float tau=6.28318530718f;
    // Use stable world angle IDs so a rejected path remains rejected until its anchor changes.
    const int nearest=int(std::floor(std::atan2(dx,dz)*12/tau+0.5f)+12)%12;
    const float radii[]={radius,std::fmin(radius,std::fmax(4.0f,current+2.0f))};
    for(float r:radii) {
        bool found=false;float best=0;
        for(int i=0;i<12;++i) {
            const int candidate_slot=(nearest+i)%12;
            if(rejected_slots&(uint16_t(1u)<<candidate_slot))continue;
            const float theta=tau*float(candidate_slot)/12;
            Vec3 candidate(target.x+std::sin(theta)*r,actor.y,target.z+std::cos(theta)*r);
            NavLocateResult located;
            if(locateOnNavmesh(navmesh,candidate,2,4,0.5f,filter,&located)==NavLocate::None ||
               located.distance>0.75f || std::fabs(located.point.pos.y-actor.y)>0.65f ||
               navmesh.component(located.point.poly)!=navmesh.component(start.point.poly))continue;
            const Vec3 delta=located.point.pos-target;
            if(retreat && delta.x*delta.x+delta.z*delta.z<(current+0.5f)*(current+0.5f))continue;
            bool occupied=false;
            for(int n=0;assigned && n<assigned_count;++n) {
                const Vec3 d=assigned[n]-located.point.pos;
                if(d.x*d.x+d.z*d.z<0.36f && std::fabs(d.y)<1.0f){occupied=true;break;}
            }
            if(occupied)continue;
            if(!retreat) {
                const Vec3 from=located.point.pos+Vec3(0,1.2f,0),ray=target+Vec3(0,1.2f,0)-from;
                const float distance=length(ray);SurfaceHit hit;
                if(distance>0.05f && collision.raycast(from,ray*(1/distance),distance,&hit))continue;
            }
            const Vec3 travel=located.point.pos-actor;
            const float cost=travel.x*travel.x+travel.z*travel.z;
            if(!found || cost<best){found=true;best=cost;*goal=located.point;*slot=uint8_t(candidate_slot);}
        }
        if(found)return true;
    }
    return false;
}

bool findHollowApproachGoal(const NavMesh& navmesh, const Vec3& player, float radius, int actor_order, uint8_t first_slot,
                            uint16_t rejected_slots, const Vec3* assigned_goals, int assigned_count,
                            NavPoint* goal, uint8_t* slot) {
    if (!goal || !slot || !std::isfinite(player.x) || !std::isfinite(player.y) || !std::isfinite(player.z))
        return false;
    constexpr float tau = 6.28318530718f;
    NavFilter filter;
    filter.allow_ladder = filter.allow_drop = filter.allow_unknown = false;
    for (int offset = 0; offset < 12; offset++) {
        const int candidate_slot = (actor_order + first_slot + offset) % 12;
        if (rejected_slots & (uint16_t(1u) << candidate_slot)) continue;
        const float theta = tau * float(candidate_slot) / 12.0f;
        const Vec3 candidate = player + Vec3(std::sin(theta) * radius, 0.0f, std::cos(theta) * radius);
        NavLocateResult located;
        if (locateOnNavmesh(navmesh, candidate, 2.0f, 4.0f, 0.5f, filter, &located) == NavLocate::None ||
            located.distance > 0.75f || std::fabs(located.point.pos.y - candidate.y) > 0.65f)
            continue;
        bool occupied = false;
        for (int i = 0; assigned_goals && i < assigned_count; i++) {
            const float dx = assigned_goals[i].x - located.point.pos.x;
            const float dz = assigned_goals[i].z - located.point.pos.z;
            if (dx * dx + dz * dz < 0.36f) { // at least 0.6 m between planned goals
                occupied = true;
                break;
            }
        }
        if (occupied) continue;
        *goal = located.point;
        *slot = uint8_t(candidate_slot);
        return true;
    }
    return false;
}

HollowMoveRecovery updateHollowMoveProgress(NavMoveResult result, int32_t blocker, float moved, float dt,
                                            bool can_reassign_goal, HollowMoveProgress* progress) {
    if (!progress || !std::isfinite(moved) || moved < 0.0f || !std::isfinite(dt) || dt <= 0.0f)
        return HollowMoveRecovery::None;

    if (result == NavMoveResult::Reached || result == NavMoveResult::OffMesh || result == NavMoveResult::Invalid ||
        moved >= 0.005f) {
        progress->no_progress_seconds = 0.0f;
        progress->body_hold_seconds = 0.0f;
        return HollowMoveRecovery::None;
    }

    if (result == NavMoveResult::Separated && blocker >= 0) {
        // A crowded path has its own longer recovery. Do not let the generic stuck timer cancel and
        // restart the same route first (the 0.75 s timer used to make the 1.0 s body recovery unreachable).
        progress->no_progress_seconds = 0.0f;
        if (!can_reassign_goal) {
            progress->body_hold_seconds = 0.0f;
            return HollowMoveRecovery::None;
        }
        progress->body_hold_seconds += dt;
        if (progress->body_hold_seconds >= 1.0f) {
            progress->body_hold_seconds = 0.0f;
            return HollowMoveRecovery::ReassignGoal;
        }
        return HollowMoveRecovery::None;
    }

    progress->body_hold_seconds = 0.0f;
    progress->no_progress_seconds += dt;
    if (progress->no_progress_seconds > 0.75f) {
        progress->no_progress_seconds = 0.0f;
        return HollowMoveRecovery::RetryPath;
    }
    return HollowMoveRecovery::None;
}

}  // namespace ds::gameplay
