#include "firelink_lift.h"

#include "../../engine/core/finite.h"

namespace ds::gameplay::firelink_lift {

namespace {
using firelink_lift_source::kRegions;

// Region indices into kRegions: 0 = 1022000, 1 = 1022001, 2 = 1022002, 3 = 1022003.
bool in(int i, const Vec3& f) { return insideRegion(kRegions[i], f); }

struct Trigger {
    bool fired = false;
    uint32_t clip = 0;
    bool a_bottom = false;
    bool first = false;
};

Trigger findTrigger(Phase phase, bool a_bottom, const Vec3& f) {
    Trigger t;
    if (phase == Phase::Unarmed) {
        if (in(3, f)) t = {true, firelink_lift_source::kClipFirstDown, true, true};
    } else if (phase == Phase::Armed) {
        if (!a_bottom && (in(0, f) || in(3, f))) t = {true, firelink_lift_source::kClipADown, true, false};
        else if (a_bottom && (in(1, f) || in(2, f))) t = {true, firelink_lift_source::kClipAUp, false, false};
    }
    return t;
}
} // namespace

bool insideRegion(const firelink_lift_source::Region& r, const Vec3& feet) {
    if (!isFinite(feet)) return false;
    const float dx = feet.x - r.x, dz = feet.z - r.z, dy = feet.y - r.y;
    return dx >= -r.half_x && dx <= r.half_x && dz >= -r.half_z && dz <= r.half_z && dy >= 0.0f &&
           dy <= r.height;
}

Command Machine::restore(bool activated, bool a_bottom) {
    Command c;
    pending_ = false;
    activated_ = activated;
    a_bottom_ = activated && a_bottom;
    if (!activated) {
        phase_ = Phase::Unarmed;
        c.stop_pose = true;
        return c;
    }
    phase_ = Phase::Armed;
    c.pose_end_clip = a_bottom ? firelink_lift_source::kPoseS1 : firelink_lift_source::kPoseS0;
    return c;
}

Command Machine::commitPending() {
    Command c;
    pending_ = false;
    activated_ = true;
    a_bottom_ = pending_a_bottom_;
    clip_ = pending_clip_;
    phase_ = Phase::Riding;
    c.clip = static_cast<int32_t>(clip_);
    return c;
}

Command Machine::update(const Vec3& feet, bool player_present, bool clip_finished, bool flags_written) {
    Command c;
    if (phase_ == Phase::Unarmed || phase_ == Phase::Armed) {
        if (pending_ && flags_written) return commitPending();
        const bool valid = player_present && isFinite(feet);
        const Trigger t = valid ? findTrigger(phase_, a_bottom_, feet) : Trigger{};
        if (!t.fired) {
            pending_ = false;  // left the region (or absent) without a successful write: cancel
            return c;
        }
        pending_ = true;
        pending_clip_ = t.clip;
        pending_a_bottom_ = t.a_bottom;
        c.set_activated = t.first;
        c.set_a_bottom = t.a_bottom ? 1 : 0;
        return c;
    }
    if (phase_ == Phase::Riding) {
        if (clip_finished) phase_ = Phase::WaitLeave;
        return c;
    }
    if (phase_ == Phase::WaitLeave) {
        if (!player_present || !isFinite(feet)) return c;
        // clips 0 and 2 arrive at the bottom of shaft A (1022001) or B (1022002 for the top B landing);
        // clip 1 arrives at 1022000 / 1022003.
        const bool afterDown = clip_ != firelink_lift_source::kClipAUp;
        const bool inside = afterDown ? (in(1, feet) || in(2, feet)) : (in(0, feet) || in(3, feet));
        if (inside) return c;
        phase_ = Phase::Plates;
        c.clip = static_cast<int32_t>(afterDown ? firelink_lift_source::kPlatesS1
                                                : firelink_lift_source::kPlatesS0);
        return c;
    }
    if (clip_finished) phase_ = Phase::Armed;  // Plates
    return c;
}

} // namespace ds::gameplay::firelink_lift
