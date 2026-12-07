#pragma once

#include <cstdint>

namespace ds::gameplay {

// Supported policy from DSR m18_01_00_00.luabnd.dcx / 250005_battle.lua.
// Chunk SHA256 b06653499e2572a936b660686eba20a3d95d21fd9bd66b793f64ada2d6658831.
// The last Act02 definition replaces the earlier definition in the source Lua chunk.
// Native Shoot_Act/GOAL cancellation and damaged-step interrupts are not emulated here.
struct HollowBowPlan {
    uint8_t action=1, shots=1;
    float wait=0.5f, leave_seconds=0;
    static constexpr float leave_distance=20;
};

// Explicit rolls keep the source weights independent from the runtime PRNG.
inline HollowBowPlan hollowBowPlan(float distance,uint32_t action_roll,uint32_t shots_roll,uint32_t wait_roll) {
    const unsigned roll=1+(action_roll%100);
    unsigned shot_only=0,shot_leave=40;
    if(distance>=15){shot_only=100;shot_leave=0;}
    else if(distance>=8){shot_only=80;shot_leave=20;}
    else if(distance>=4){shot_only=20;shot_leave=60;}
    HollowBowPlan p;
    p.action=roll<=shot_only ? 1 : roll<=shot_only+shot_leave ? 2 : 3;
    p.shots=p.action==3 ? 1 : uint8_t(1+shots_roll%2);
    p.wait=0.5f+float(wait_roll%10001)/10000.0f;
    p.leave_seconds=p.action==2 ? 2.0f : p.action==3 ? 5.0f : 0;
    return p;
}

} // namespace ds::gameplay
