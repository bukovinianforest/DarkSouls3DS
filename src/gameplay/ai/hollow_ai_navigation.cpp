#include "hollow_ai_navigation.h"
#include "hollow_ai.h"
#include "../core/world_collision.h"

#include <cmath>
#include <initializer_list>

namespace ds::gameplay {

bool useHollowApproachGoal(const HollowAiOutput& output,bool ranged,const Vec3& last_known,
                          const Vec3& player,Vec3* anchor) {
    if(anchor)*anchor=(ranged || output.source_retreat || !output.target_visible)?last_known:player;
    const bool retreat=(ranged && output.state==HollowAiState::Retreat)||output.source_retreat;
    const bool approach=output.state==HollowAiState::Approach||output.source_approach;
    return output.move && (retreat || (ranged && output.state==HollowAiState::Chase) || output.source_approach ||
        (output.target_visible && (output.state==HollowAiState::Chase || approach)));
}

bool locateHollowGoal(const NavMesh& navmesh,const Vec3& requested,const NavFilter& filter,NavLocateResult* result,float beside) {
    NavLocateResult located;
    const auto how=locateOnNavmesh(navmesh,requested,2,4,0.75f,filter,&located);
    const Vec3 delta=located.point.pos-requested;
    bool ok=how!=NavLocate::None && located.distance<=0.75f &&
            delta.x*delta.x+delta.z*delta.z<=0.25f && std::fabs(delta.y)<=0.65f;
    if(!ok && beside>0 && navmesh.nearestPoly(requested,beside,filter,&located.point)) {
        located.how=NavLocate::Nearest;located.tested+=navmesh.lastPolysTested();
        located.distance=length(located.point.pos-requested);ok=true;
    }
    if(result)*result=located;
    return ok;
}

namespace {
constexpr float kNearStart=0.75f;

// Whether a body can walk straight from `feet` to the navmesh point `to`, with the limits of stepAlongPath: a floor
// from 0.5 m above to 1 m below the last one, and at the end the navmesh within 1.5 m of that floor.
bool walksStraight(const WorldCollision& collision,Vec3 feet,const Vec3& to) {
    const Vec3 way(to.x-feet.x,0,to.z-feet.z);
    const float distance=length(way);
    const int steps=int(std::ceil(distance/0.5f));
    for(int i=0;i<steps;++i) {
        SurfaceHit floor;
        const Vec3 next=feet+way*(1.0f/float(steps));
        if(!collision.ground(next+Vec3(0,0.5f,0),1.5f,&floor))return false;
        for(const float y:{0.5f,1.3f}) {
            const Vec3 from=feet+Vec3(0,y,0),line=Vec3(next.x,floor.point.y+y,next.z)-from;
            const float far=length(line);SurfaceHit hit;
            if(collision.raycast(from,line*(1/far),far,&hit))return false;
        }
        feet=Vec3(next.x,floor.point.y,next.z);
    }
    return std::fabs(to.y-feet.y)<=1.5f;
}
}  // namespace

bool locateHollowStart(const NavMesh& navmesh,const WorldCollision& collision,const Vec3& feet,const NavFilter& filter,
                       NavLocateResult* result) {
    NavLocateResult located;
    bool found=locateOnNavmesh(navmesh,feet,1.5f,2.0f,kNearStart,filter,&located)!=NavLocate::None &&
               located.distance<=kNearStart && std::fabs(located.point.pos.y-feet.y)<=0.65f;
    NavPoint point;
    if(!found && navmesh.nearestPoly(feet,kHollowStartReach,filter,&point) &&
       walksStraight(collision,feet,point.pos)) {
        located.point=point;located.how=NavLocate::Nearest;located.distance=length(point.pos-feet);
        found=true;
    }
    if(result)*result=located;
    return found;
}

void beginHollowPathAt(const Vec3& feet,NavPath* path) {
    if(!path || !path->point_count || path->point_count>=NavPath::kMaxPoints)return;
    const Vec3 way=path->points[0]-feet;
    if(way.x*way.x+way.z*way.z<=kNearStart*kNearStart)return;
    for(uint32_t k=path->point_count;k>0;--k) {
        path->points[k]=path->points[k-1];
        if(k>1)path->segments[k-1]=path->segments[k-2];
    }
    path->segments[0]=NavSegment();
    path->segments[0].from_poly=path->segments[0].to_poly=path->poly_count?path->polys[0]:-1;
    path->points[0]=feet;path->length+=length(way);++path->point_count;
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
    if(!locateHollowStart(navmesh,collision,actor,filter,&start))return false;
    const float dx=actor.x-target.x,dz=actor.z-target.z,current=std::sqrt(dx*dx+dz*dz);
    constexpr float tau=6.28318530718f;
    // Use stable world angle IDs so a rejected path remains rejected until its anchor changes.
    const int nearest=int(std::floor(std::atan2(dx,dz)*12/tau+0.5f)+12)%12;
    // A flight far past the target (a script's LeaveTarget of 100 m) goes as far as the ground lets it, in stages.
    const float close=std::fmin(radius,std::fmax(4.0f,current+2.0f));
    const bool flight=retreat && radius>current+8;
    const float radii[]={flight?std::fmin(radius,current+16):radius,flight?current+8:close,flight?current+4:close,close};
    for(float r:radii) {
        const float height=flight?std::fmin(6.0f,0.65f+0.5f*std::fabs(r-current)):0.65f; // a slope may rise that much on the way
        bool found=false;float best=0;
        for(int i=0;i<12;++i) {
            const int candidate_slot=(nearest+i)%12;
            if(rejected_slots&(uint16_t(1u)<<candidate_slot))continue;
            const float theta=tau*float(candidate_slot)/12;
            Vec3 candidate(target.x+std::sin(theta)*r,actor.y,target.z+std::cos(theta)*r);
            NavLocateResult located;
            if(locateOnNavmesh(navmesh,candidate,flight?height:2,flight?height:4,0.5f,filter,&located)==NavLocate::None ||
               located.distance>std::fmax(0.75f,flight?height:0) || std::fabs(located.point.pos.y-actor.y)>height ||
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
