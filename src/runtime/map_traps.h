// What a map's event script hurts with by itself: dangerous objects (CreateHazard 2005[09]) and shots nobody fires
// (ShootProjectile 2003[05]). Two combatants nothing can hit own them; ScriptedMap (maps/scripted_traps.cpp) moves them,
// updateCombat (actor_combat.cpp) resolves their contacts.
#pragma once
#include "engine/combat/combat_world.h"
#include <cstdint>
namespace ds::runtime {
struct MapTraps {
    static constexpr int kHazards=24;    // 18 in Sen's Fortress, and its rolling balls
    static constexpr int kTargets=8;     // objects a script waits to be struck (5[01]): the 6 plates of Sen's Fortress
    int owner[2]={-1,-1};                // hurts the player's side; hurts everybody
    int swing[kHazards];
    uint32_t attack[kHazards]{};         // AtkParam_Npc row
    int target[kTargets];
    uint8_t struck=0;                    // a bit each; the script reads and clears them
    MapTraps() {
        for(int& s:swing)s=-1;
        for(int& t:target)t=-1;
    }
    bool owns(int combatant) const { return combatant>=0 && (combatant==owner[0] || combatant==owner[1]); }
    // Of a hazard's live swing, 0 for a shot.
    uint32_t attackOf(int of) const {
        for(int i=0;i<kHazards;++i)if(of>=0 && swing[i]==of)return attack[i];
        return 0;
    }
    bool strike(int combatant) {
        for(int i=0;i<kTargets;++i)if(combatant>=0 && target[i]==combatant){struck|=uint8_t(1u<<i);return true;}
        return false;
    }
    int ownerFor(CombatWorld& combat,bool both) {
        int& o=owner[both];
        if(!combat.valid(o)) {
            o=combat.add(CombatantDesc{.01f,.02f,uint8_t(both?2:1)},{});
            if(o>=0)combat.setPosition(o,Vec3(0,-10000,0));   // enabled, or nothing it throws could fly; far from any blow
        }
        return o;
    }
    void release(CombatWorld& combat) {
        for(int o:owner)if(o>=0)combat.remove(o);
        for(int t:target)if(t>=0)combat.remove(t);
        *this=MapTraps();
    }
};
} // namespace ds::runtime
