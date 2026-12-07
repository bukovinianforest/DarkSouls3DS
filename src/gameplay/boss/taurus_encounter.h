#pragma once
#include "taurus_source_tables.h"
#include "gameplay/progression/progression_state.h"
namespace ds::gameplay {
// Persistent EMEVD outcome uses the existing flag/save store. Runtime encounter clocks
// remain session-local; player death must not mark victory or reset permanent flags.
inline bool finishTaurusEncounter(ProgressionState& progression,Vec3 loot_ground) {
    if(progression.flag(taurus_source::kDefeated))return false;
    auto candidate=progression;
    if(!candidate.setFlag(taurus_source::kDefeated))return false;
    if(candidate.enemyDefeated(taurus_source::kEntity))return false;
    candidate.defeatEnemy(taurus_source::kEntity,&loot_ground);
    if(!candidate.enemyDefeated(taurus_source::kEntity))return false;
    progression=candidate;return true;
}
}
