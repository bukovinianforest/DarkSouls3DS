// Firelink lift o1460 state machine: mirrors EMEVD 0 (restore) and 11020300/11020301 (rides). Pure and
// allocation-free; a driver feeds the player's feet every frame, performs the flag writes it asks for and
// plays the clips it reports. Sources and ids: firelink_lift_source.h.
#pragma once
#include <cstdint>

#include "../../engine/math3d.h"
#include "firelink_lift_source.h"

namespace ds::gameplay::firelink_lift {

// World y of the ceiling over the shaft. The model's rigid chains go on above it, over the roof of the tower; the lift
// is drawn up to here (m10_02 and its copy in m10_01 stand at the same place).
constexpr float kShaftCeiling = 33.9f;

// Axis-aligned, base-anchored: |dx| <= half_x && |dz| <= half_z && 0 <= feet.y - r.y <= height.
bool insideRegion(const firelink_lift_source::Region& r, const Vec3& feet);

enum class Phase : uint8_t { Unarmed, Armed, Riding, WaitLeave, Plates };

// What the driver must do. Fields are independent and at most one group is set per call:
//  - start a clip:    clip >= 0 (the machine has entered the clip; the flags are already committed);
//  - flag request:    set_activated and/or set_a_bottom >= 0 (clip stays -1; see Machine::update);
//  - restore:         stop_pose, or pose_end_clip != 0 (show the end pose of that clip).
struct Command {
    int32_t clip = -1;
    bool set_activated = false;
    int8_t set_a_bottom = -1;
    bool stop_pose = false;
    uint32_t pose_end_clip = 0;
    bool flagRequest() const { return set_activated || set_a_bottom >= 0; }
};

class Machine {
public:
    // EMEVD 0 on map load: not activated -> stop_pose, Unarmed; else pose 11 (a_bottom false) or 12, Armed.
    Command restore(bool activated, bool a_bottom);

    // Call once per frame. Flag-write protocol: when a trigger fires the machine returns a flag request and
    // changes no state. The driver writes the flags and, on success, calls update again in the same frame
    // with flags_written = true; only then the machine commits the flags, enters Riding and returns the
    // clip. With flags_written = false (write failed) the next update repeats the request while the
    // trigger still holds, and drops it (phase unchanged) once the player left or is absent.
    // flags_written is ignored while no request is pending. clip_finished: the running clip has ended.
    Command update(const Vec3& feet, bool player_present, bool clip_finished, bool flags_written);

    Phase phase() const { return phase_; }
    uint32_t clip() const { return clip_; }
    bool activated() const { return activated_; }
    bool aBottom() const { return a_bottom_; }
    bool requestPending() const { return pending_; }

private:
    Command commitPending();
    Phase phase_ = Phase::Unarmed;
    uint32_t clip_ = 0;
    bool activated_ = false;
    bool a_bottom_ = false;
    bool pending_ = false;
    uint32_t pending_clip_ = 0;
    bool pending_a_bottom_ = false;
};

} // namespace ds::gameplay::firelink_lift
