#pragma once
#include <cmath>
#include <cstdint>
#include <limits>
#include "engine/math3d.h"

namespace ds::gameplay {
// aiCommon/turn.lua and Attack/Combo* wrappers. CommonAttack's native cancel
// scheduler is not in Lua: these are exposed parameters, not guessed hit/cancel windows.
inline float sourceTurnTolerance(float degrees) {
    return (degrees > 0 ? degrees : 10.0f) * 0.01745329251994329577f;
}
struct SourceAttackTurn { float seconds = 0, radians = 0; };
// CommonAttack param6 isComboAttack (zero based); aiCommon wrappers also supply
// a success angle, distinct from their pre-turn tolerance. Native RVA5c8540
// compares abs(wrapped yaw error) <= degrees*pi/180, without dividing by two.
inline bool sourceComboAttack(uint32_t goal) {
    // 2250 NonspinningComboAttack and 2253 ComboTunable_SuccessAngle180 pass isComboAttack=true.
    return goal==2102 || goal==2103 || goal==2210 || goal==2221 || goal==2230 || goal==2231 || goal==2254 ||
           goal==2250 || goal==2253;
}
inline float sourceAttackSuccessAngle(uint32_t goal) {
    return (goal==2102 || goal==2103 || goal==2210 || goal==2221 || goal==2254 ? 90.0f : 180.0f) *
           0.01745329251994329577f;
}
// Native RVA52c060: DIST_Near/Middle/Far/Out = -1/-2/-3/-4;
// -5 is DIST_None (FLT_MAX). Missing profiles/unsupported codes fail closed.
inline bool sourceAttackLimit(float type,const float* profile,float& out) {
    if(!std::isfinite(type))return false;
    if(type>=0){out=type;return true;}
    if(type<=-6)return false;
    const int code=int(type); // CommonAttack uses cvttss2si, including fractional negatives
    if(code==-5){out=std::numeric_limits<float>::max();return true;}
    if(code>=0 || !profile)return false;
    const float value=profile[-code-1];
    if(!std::isfinite(value)||value<0)return false;
    out=value;return true;
}
// Native GetDist (RVA5b2a30), target point mode6 (RVA5c6d4e): offset
// target toward self by target radius in XZ, using a normalized XYZ direction;
// then measure XYZ distance and subtract self radius. The caller binds actual
// runtime body radii. Unbound radii never silently become a guessed reach.
inline bool sourceAttackDistance(const Vec3& delta,float self_radius,float target_radius,float& out) {
    if(!std::isfinite(delta.x)||!std::isfinite(delta.y)||!std::isfinite(delta.z)||
       !std::isfinite(self_radius)||!std::isfinite(target_radius)||self_radius<0||target_radius<0)return false;
    const float distance=length(delta);
    if(!std::isfinite(distance))return false;
    const float scale=distance>0?1-target_radius/distance:1;
    const float value=length(Vec3(delta.x*scale,delta.y,delta.z*scale))-self_radius;
    if(!std::isfinite(value))return false;
    out=value;return true; // native permits a negative distance for overlapping bodies
}
inline bool sourceAttackSuccess(uint32_t goal,bool hit,bool distance_known,float distance,
                                bool limit_known,float limit,float target_angle) {
    if(hit)return true; // RVA60c243, before distance/angle comparisons
    return distance_known && limit_known && std::isfinite(distance) && std::isfinite(limit) &&
           std::isfinite(target_angle) && distance<=limit &&
           std::fabs(std::remainder(target_angle,6.2831853071795864769f))<=sourceAttackSuccessAngle(goal);
}
inline SourceAttackTurn sourceAttackTurn(uint32_t goal, const float* params, uint8_t count) {
    switch (goal) {
        case 2100: case 2102: case 2103: case 2230: return {1.5f, sourceTurnTolerance(20)};
        case 2210: case 2211: case 2231: return {0, sourceTurnTolerance(90)};
        // nonspinning_attack/_combo_attack/_combo_final.lua: turnTime 0, turnFaceAngle 180.
        case 2104: case 2250: case 2252: return {0, sourceTurnTolerance(180)};
        // aiCommon/gaurd_break_tunable.lua supplies the same tunable pre-turn
        // fields, combo=true and successAngle90 to CommonAttack. Damage and
        // guard pressure still come from the requested source clip's AtkParam.
        case 2220: case 2221: case 2253: case 2254:
            if (count < 5 || !std::isfinite(params[3]) || !std::isfinite(params[4])) return {};
            return {params[3] < 0 ? 1.5f : params[3],
                    (params[4] < 0 ? 20.0f : params[4]) * 0.01745329251994329577f};
        default: return {};
    }
}
} // namespace ds::gameplay
