#pragma once
#include "combat_input.h"
namespace ds::gameplay {
// Old3DS port bindings. No analog-flick timing is claimed to be a native DS1
// constant. Constituents are consumed before A-interactions or ordinary attacks.
// A chord fires once and rearms only after all its buttons have been released.
class CombatChords {
public:
    // parry: a dedicated parry button (ZL on New 3DS / Circle Pad Pro), 0 = none.
    struct Keys {uint32_t a,r,y,l,parry=0;};
    struct Result {CombatInputBuffer::Command command=CombatInputBuffer::Command::None;uint32_t consumed=0;};
    void reset(){latched_=0;}
    Result decode(uint32_t down,uint32_t held,uint32_t up,const Keys& k) {
        if(latched_ && !(held&latched_))latched_=0;
        const uint32_t active=held|down;
        // The dedicated parry button is the original's L2: one press, one parry request.
        if(k.parry && (down&k.parry))return {CombatInputBuffer::Command::Parry,k.parry};
        // Parry keeps precedence even when a combat chord is pressed with L.
        if((active&k.l) && (down&k.y)) {
            const uint32_t used=k.y|((active&k.r)?k.r:0)|((active&k.a)?k.a:0);
            return {CombatInputBuffer::Command::Parry,used};
        }
        if(latched_)return {CombatInputBuffer::Command::None,(down|held|up)&latched_};
        uint32_t used=0;auto command=CombatInputBuffer::Command::None;
        if((active&(k.r|k.y))==(k.r|k.y) && (down&(k.r|k.y))){used=k.r|k.y;command=CombatInputBuffer::Command::WeaponSwitch;}
        else if((active&(k.a|k.r))==(k.a|k.r) && (down&(k.a|k.r))){used=k.a|k.r;command=CombatInputBuffer::Command::Kick;}
        else if((active&(k.a|k.y))==(k.a|k.y) && (down&(k.a|k.y))){used=k.a|k.y;command=CombatInputBuffer::Command::JumpAttack;}
        latched_=used;return {command,used};
    }
private:uint32_t latched_=0;
};
// The left item's hand facts (equipment_combat.h leftHandRules): a weapon the left hand may hold
// (EquipParamWeapon leftHandEquipable, not a shield), enableGuard, enableParry.
struct LeftHandRules {bool weapon=false,guard=false,parry=false;};
// Left-hand bindings. Native PadManipulator slot 8 (DSR 0x397260, KB gameplay_semantics 66): the
// guard button guards with an enableGuard left item and otherwise requests the left attack; the
// parry button parries with an enableParry left item and otherwise requests the left attack; ESD
// 1:55 admits that attack only one-handed. Port buttons: L is the guard button (held: guard), the
// L+Y chord (decoded as Parry) the parry button. A shield (or an empty left hand) and two-handing
// keep the existing bindings: `decoded` passes through and L press adds nothing.
inline CombatInputBuffer::Command leftHandCommand(CombatInputBuffer::Command decoded,bool guard_button_down,
                                                  const LeftHandRules& left,bool two_hand) {
    using C=CombatInputBuffer::Command;
    if(two_hand || !left.weapon)return decoded;
    if(decoded==C::Parry)return left.parry?C::Parry:C::LeftLight;
    if(decoded==C::None && guard_button_down && !left.guard)return C::LeftLight;
    return decoded;
}
// L+Y stands in for the original's L2 on an Old 3DS without ZL (ZL is the parry button where present). With a left weapon that parries but
// cannot guard, L's attack waits kWindow for Y: Y inside it parries (no attack, no stamina); the
// window ending, or L released first, gives one LeftLight. Shields, guard-capable left weapons, Y
// pressed first and two-handing are unchanged (leftHandCommand). Port timing, not a native constant:
// 0.1 s = 3 frames at 30 FPS.
class LeftHandChord {
public:
    static constexpr float kWindow=.1f;
    void reset(){pending_=false;age_=0;}
    bool pending() const {return pending_;}
    CombatInputBuffer::Command update(CombatInputBuffer::Command decoded,bool l_down,bool l_held,float dt,
                                      const LeftHandRules& left,bool two_hand) {
        using C=CombatInputBuffer::Command;
        if(two_hand || !left.weapon || left.guard || !left.parry){reset();return leftHandCommand(decoded,l_down,left,two_hand);}
        if(decoded!=C::None){reset();return leftHandCommand(decoded,false,left,two_hand);}
        if(l_down && !pending_){pending_=true;age_=0;return C::None;}
        if(!pending_)return C::None;
        age_+=dt>0?dt:0;
        if(!l_held || age_>=kWindow){reset();return C::LeftLight;}
        return C::None;
    }
private:
    bool pending_=false;float age_=0;
};
}
