#pragma once
#include <cstdint>

namespace ds::gameplay {
// c0000 machine1, ordinary right-hand straight sword states. This is a motion
// selector, not a second controller: GOAL/TAE still own admission and timing.
// Do not infer a weapon mode from a queued SwitchWep request. The caller must
// supply the completed equipment state, otherwise NPC_ATK remains unsupported.
enum class HumanoidWeaponMode : uint8_t { Unbound, OneHand, RightTwoHand };
struct HumanoidMotion {
    uint32_t clip=0;
    uint16_t esd_state=0;
    explicit operator bool()const{return clip!=0;}
};
inline HumanoidMotion straightSwordNpcMotion(uint32_t request,HumanoidWeaponMode mode,
                                             uint32_t previous=0,bool chain=false) {
    if(mode==HumanoidWeaponMode::Unbound)return {};
    const bool two=mode==HumanoidWeaponMode::RightTwoHand;
    if(mode!=HumanoidWeaponMode::OneHand && !two)return {};
    // NPC_ATK_NormalR=0, LargeR=1 (unmodified ai_define.lua). The resolved
    // a23 motion category belongs to this source equipment, not every c0000.
    if(request>1)return {};
    if(previous==695 || (previous>=700 && previous<=733))return {}; // post-evasion has distinct ESD motions
    if(!chain)return request==0 ? HumanoidMotion{two?234000u:233000u,uint16_t(two?107:46)} :
                                  HumanoidMotion{two?234300u:233300u,uint16_t(two?115:89)};
    if(request==0) {
        if(!two) {
            if(previous==233000 || previous==233002 || previous==233300 || previous==233301)
                return {233001,48};
            if(previous==233001)return {233002,49};
        } else {
            if(previous==234000 || previous==234002 || previous==234300 || previous==234301)
                return {234001,109};
            if(previous==234001)return {234002,110};
        }
    }
    // Roll/backstep, kick, hand/slot switching and unreviewed ESD transitions
    // cannot silently become an ordinary first swing or a successful no-op.
    return {};
}
} // namespace ds::gameplay
