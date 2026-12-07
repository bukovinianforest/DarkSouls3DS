#pragma once
#include "progression_state.h"
#include "neutral_npc_source_tables.h"
#include <cmath>

namespace ds::gameplay {
struct NeutralNpcState {
    enum class Hit:uint8_t { Neutral,Hostile,Dead,Rejected };
    static bool hostile(const ProgressionState& p){return p.flag(neutral_source::kHostile);}
    static bool dead(const ProgressionState& p){return p.flag(neutral_source::kDead);}
    static bool present(const ProgressionState& p) {
        return p.currentMap()==neutral_source::kMap && !dead(p) && !p.flag(neutral_source::kLast) &&
            (!hostile(p) || p.flag(neutral_source::kHostileEvent) || p.flag(703));
    }
    static bool canTalk(const ProgressionState& p){return present(p) && !hostile(p);}
    // Called only for accepted CombatWorld player weapon contacts, after the
    // source defense/guard evaluation. Collision or a missed attack cannot call it.
    static Hit playerHit(float hp,float maximum,ProgressionState& p) {
        if(!present(p) || !std::isfinite(hp) || !std::isfinite(maximum) || maximum<=0 || hp>maximum)
            return Hit::Rejected;
        ProgressionState next=p;
        if(hp<=0) {
            next.defeatEnemy(neutral_source::kEntity);
            if(!dead(next))return Hit::Rejected;
            p=next;return Hit::Dead;
        }
        if(hp/maximum<=neutral_source::kHostileRatio || hostile(p)) {
            if(!next.setFlag(neutral_source::kHostile) || !next.setFlag(neutral_source::kHostileEvent))return Hit::Rejected;
            p=next;return Hit::Hostile;
        }
        return Hit::Neutral;
    }
};
}
