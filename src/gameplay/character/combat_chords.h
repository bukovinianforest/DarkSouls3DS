#pragma once
#include "combat_input.h"
namespace ds::gameplay {
// Old3DS port bindings. No analog-flick timing is claimed to be a native DS1
// constant. Constituents are consumed before A-interactions or ordinary attacks.
// A chord fires once and rearms only after all its buttons have been released.
class CombatChords {
public:
    struct Keys {uint32_t a,r,y,l;};
    struct Result {CombatInputBuffer::Command command=CombatInputBuffer::Command::None;uint32_t consumed=0;};
    void reset(){latched_=0;}
    Result decode(uint32_t down,uint32_t held,uint32_t up,const Keys& k) {
        if(latched_ && !(held&latched_))latched_=0;
        const uint32_t active=held|down;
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
}
