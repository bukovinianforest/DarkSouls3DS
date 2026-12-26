#pragma once
// State 199 ("HP drain", native 0x32D6F0): every death processed while the player lives gives him SpEffect 2241
// (+30 HP) when the Ring of the Evil Eye is worn or a drain weapon's effect (6720, 6730, 6990) still runs on him.
// Runtime only; nothing here is saved.
#include "gameplay/combat/loadout_source_tables.h"
#include "gameplay/progression/equipment_upgrade.h"
#include "gameplay/progression/progression_state.h"
namespace ds::gameplay {
// Sees a character go from alive to dead once. One that was never seen alive (dead from a save or from the start
// of the map) is no death of this run.
struct DeathWatch {
    bool alive=false;
    bool observe(bool dead) {
        if(!dead){alive=true;return false;}
        const bool edge=alive;alive=false;return edge;
    }
};
class EvilEye {
public:
    // A melee hit with a drain weapon (6720, 6730, 6990): the state runs on for the effect's seconds. The HP the hit
    // gives the wielder are ailment_source::kBlows own_hp (applied by blowStatus), not repeated here.
    bool hit(uint32_t weapon) {
        const auto* d=loadout_source::eyeDrain(weaponBase(weapon));
        if(!d)return false;
        if(d->seconds>window_)window_=d->seconds;
        return true;
    }
    void update(float dt) {window_-=dt;if(window_<0)window_=0;}
    bool active(const ProgressionState& state) const {
        return window_>0 || state.equipped(EquipmentSlot::Ring1)==loadout_source::kEvilEyeRing ||
               state.equipped(EquipmentSlot::Ring2)==loadout_source::kEvilEyeRing;
    }
    // HP for `deaths` deaths processed this update; nothing while the player is dead.
    float deaths(const ProgressionState& state,unsigned deaths,bool player_alive) const {
        return player_alive && active(state)?float(deaths)*loadout_source::kEvilEyeHeal:0.f;
    }
    float window() const {return window_;}
private:
    float window_=0;
};
}
