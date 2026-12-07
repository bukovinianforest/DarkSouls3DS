#pragma once

#include <cmath>

#include "engine/scene/door_system.h"

namespace ds::gameplay {

// A door whose source ObjAct dummy is on the far side of a route can use the
// same player clip from the near side. The caller must opt in for a specific
// source door; this does not change DoorSystem's one-sided default.
inline bool routeSideDoorAction(const DoorAction& source, const float* box_min, const float* box_max,
                                float valid_distance, float player_angle_deg, const Vec3& feet,
                                const Vec3& facing, DoorAction* out) {
    if (!box_min || !box_max || !out) return false;
    const Vec3 center(0.5f * (box_min[0] + box_max[0]), 0.0f,
                      0.5f * (box_min[2] + box_max[2]));
    const float stand_side = (source.stand.x - center.x) * source.facing.x +
                             (source.stand.z - center.z) * source.facing.z;
    const float feet_side = (feet.x - center.x) * source.facing.x +
                            (feet.z - center.z) * source.facing.z;
    if (!std::isfinite(stand_side) || !std::isfinite(feet_side) || stand_side >= 0.0f || feet_side <= 0.0f ||
        feet.y < box_min[1] - 1.0f || feet.y > box_max[1]) return false;
    DoorAction action = source;
    action.stand = source.stand - source.facing * (2.0f * stand_side);
    action.facing = source.facing * -1.0f;
    const float dx = feet.x - action.stand.x, dz = feet.z - action.stand.z;
    const float reach = valid_distance + DoorConfig().action_slack;
    const float aim = facing.x * action.facing.x + facing.z * action.facing.z;
    if (!std::isfinite(reach) || !std::isfinite(aim) || !std::isfinite(dx) || !std::isfinite(dz) ||
        !std::isfinite(player_angle_deg) || reach <= 0.0f || dx * dx + dz * dz > reach * reach ||
        aim < std::cos(player_angle_deg * 0.017453293f)) return false;
    *out = action;
    return true;
}

} // namespace ds::gameplay
