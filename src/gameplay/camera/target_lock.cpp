#include "target_lock.h"

#include <cmath>

namespace ds::gameplay {

const char* lockLossName(LockLoss loss) {
    switch (loss) {
        case LockLoss::None: return "none";
        case LockLoss::Manual: return "released";
        case LockLoss::TargetDead: return "target dead";
        case LockLoss::TargetInactive: return "target inactive";
        case LockLoss::TooFar: return "too far";
        case LockLoss::Occluded: return "hidden";
        case LockLoss::Reset: return "reset";
    }
    return "?";
}

namespace {
bool finite(const Vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
}  // namespace

bool TargetLock::lineOfSight(const Vec3& player_feet, const Vec3& target_feet, const WorldCollision* world) {
    if (!world || !world->valid()) return true;
    const Vec3 a = player_feet + Vec3(0, settings_.eye_height, 0);
    const Vec3 d = target_feet + Vec3(0, settings_.target_height, 0) - a;
    const float len = length(d);
    if (len < 1e-3f) return true;
    SurfaceHit hit;
    rays_++;
    return !world->raycast(a, d * (1.0f / len), len, &hit);
}

int TargetLock::acquire(const LockCandidate* candidates, uint32_t count, const Vec3& player_feet, const Vec3& eye,
                        const Vec3& view_dir, const WorldCollision* world) {
    return select(0,candidates,count,player_feet,eye,view_dir,world);
}

int TargetLock::switchTarget(int direction,const LockCandidate* candidates,uint32_t count,
                             const Vec3& player_feet,const Vec3& eye,const Vec3& view_dir,
                             const WorldCollision* world) {
    rays_=0;
    if(!locked() || (direction!=-1 && direction!=1))return -1;
    return select(direction,candidates,count,player_feet,eye,view_dir,world);
}

int TargetLock::select(int direction,const LockCandidate* candidates,uint32_t count,const Vec3& player_feet,
                       const Vec3& eye,const Vec3& view_dir,const WorldCollision* world) {
    rays_ = 0;
    const float view_len = length(view_dir);
    if (!candidates || !(view_len > 1e-4f) || !finite(view_dir) || !finite(player_feet) || !finite(eye)) return -1;
    const Vec3 fwd = view_dir * (1.0f / view_len);
    Vec3 right;
    float current_angle=0;
    if(direction) {
        right=cross(fwd,Vec3(0,1,0));
        const float right_length=length(right);
        const Vec3 current=targetPoint()-eye;
        if(!(right_length>1e-4f) || !(dot(current,fwd)>0))return -1;
        right=right*(1.0f/right_length);
        current_angle=std::atan2(dot(current,right),dot(current,fwd));
    }
    struct Ranked {
        float score;
        int id;
        Vec3 feet;
        uint32_t identity;
    };
    Ranked ranked[kMaxCandidates];
    uint32_t n = 0;
    for (uint32_t i = 0; i < count && i < kMaxCandidates; i++) {
        const LockCandidate& c = candidates[i];
        if (c.id<0 || !finite(c.feet) || (direction && c.id==target_)) continue;
        const float dist = length(c.feet - player_feet);
        if (!(dist <= settings_.acquire_range)) continue;
        const Vec3 to = c.feet + Vec3(0, settings_.target_height, 0) - eye;
        const float to_len = length(to);
        if (to_len < 1e-3f) continue;
        const float cosine = dot(to, fwd) / to_len;
        if (!(cosine > 0)) continue;  // behind the camera
        float angle=std::acos(std::fmin(1.0f, cosine));
        if(direction) {
            const float offset=std::atan2(dot(to,right),dot(to,fwd))-current_angle;
            if(!(float(direction)*offset>1e-5f))continue;
            angle=std::fabs(offset);
        }
        const Ranked r{angle + settings_.distance_weight * dist, c.id, c.feet, c.identity};
        // insertion in rank order; equal scores (within 1e-5) keep the lower id first, so the pick is stable
        uint32_t k = n++;
        while (k > 0 && (ranked[k - 1].score > r.score + 1e-5f ||
                         (std::fabs(ranked[k - 1].score - r.score) <= 1e-5f && ranked[k - 1].id > r.id))) {
            ranked[k] = ranked[k - 1];
            k--;
        }
        ranked[k] = r;
    }
    for (uint32_t k = 0, tested = 0; k < n && tested < settings_.max_rays; k++, tested++) {
        if (!lineOfSight(player_feet, ranked[k].feet, world)) continue;
        target_ = ranked[k].id;
        identity_ = ranked[k].identity;
        feet_ = ranked[k].feet;
        distance_ = length(feet_ - player_feet);
        occluded_ = false;
        hidden_time_ = check_time_ = 0;
        last_loss_ = LockLoss::None;
        return target_;
    }
    return -1;
}

bool TargetLock::update(LockTargetState state, const Vec3& target_feet, const Vec3& player_feet, float dt,
                        const WorldCollision* world, uint32_t identity) {
    rays_ = 0;
    if (target_ < 0) return false;
    if(identity!=identity_) {release(LockLoss::TargetInactive);return false;}
    if (state == LockTargetState::Dead) { release(LockLoss::TargetDead); return false; }
    if (state == LockTargetState::Inactive || !finite(target_feet)) { release(LockLoss::TargetInactive); return false; }
    feet_ = target_feet;
    distance_ = length(target_feet - player_feet);
    if (!(distance_ <= settings_.break_range)) { release(LockLoss::TooFar); return false; }
    if (!(dt > 0) || !std::isfinite(dt)) dt = 0;
    check_time_ += dt;
    if (check_time_ >= settings_.check_interval) {
        check_time_ = std::fmod(check_time_, std::fmax(1e-3f, settings_.check_interval));
        occluded_ = !lineOfSight(player_feet, target_feet, world);
    }
    hidden_time_ = occluded_ ? hidden_time_ + dt : 0.0f;
    if (hidden_time_ >= settings_.lost_time) { release(LockLoss::Occluded); return false; }
    return true;
}

void TargetLock::release(LockLoss reason) {
    if (target_ < 0) return;
    target_ = -1;
    identity_ = 0;
    last_loss_ = reason;
    occluded_ = false;
    hidden_time_ = check_time_ = 0;
}

}  // namespace ds::gameplay
