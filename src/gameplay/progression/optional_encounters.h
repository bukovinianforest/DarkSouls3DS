#pragma once
#include "progression_state.h"
#include "optional_encounter_tables.h"

namespace ds::gameplay {
// Port resume policy for the already implemented first crow journey. Firelink
// activation records source constructor11020001. A persistent11810000 alone
// must not replay the first departure on every subsequent Asylum load.
inline bool firstAsylumDeparturePending(const ProgressionState& p) {
    return p.currentMap()==1801 && p.flag(kAsylumCompletionFlag) && !p.flag(11020001);
}
inline bool firstAsylumJourneyCompleted(const ProgressionState& p) {
    //11810000 is set at the departure region before REMO/MapManager transfers.
    //11020001 is recorded only by successful Firelink activation. A pending
    //first-transfer save must keep the initial actors/quest state on reload.
    return p.flag(kAsylumCompletionFlag) && p.flag(11020001);
}
enum class OscarVisitState : uint8_t { FirstVisit, FirstVisitDead, ReturnUnresolved, Hollow, Defeated };
inline OscarVisitState oscarVisitState(const ProgressionState& p) {
    if(p.flag(optional_encounter::kOscarDefeated))return OscarVisitState::Defeated;
    if(!firstAsylumJourneyCompleted(p))return p.flag(1073)?OscarVisitState::FirstVisitDead:OscarVisitState::FirstVisit;
    return p.flag(optional_encounter::kOscarHollow)?OscarVisitState::Hollow:OscarVisitState::ReturnUnresolved;
}
inline bool oscarActorEnabled(const ProgressionState& p,uint32_t entity) {
    // The first actor (including its lootable corpse) belongs only to the
    // initial journey. Clearing1073 when11810531 sets1061 must not resurrect
    // that actor beside the independently spawned return-visit character.
    if(entity==6023)return !firstAsylumJourneyCompleted(p);
    if(entity==6024)return oscarVisitState(p)==OscarVisitState::Hollow;
    return true;
}
// Source11810531 runs on loading Asylum, after the original Oscar has died and
// departure11810000 completed. In this port the first journey spans loading
// and cutscenes; wait for successful Firelink activation before restoring a
// return visit. Dialogue or a pending departure save cannot trigger it.
inline bool restoreOscarReturnState(ProgressionState& p) {
    if(p.currentMap()!=1801 || !firstAsylumJourneyCompleted(p) || !p.flag(1073) ||
       p.flag(optional_encounter::kOscarDefeated))return true;
    ProgressionState next=p;
    for(unsigned f=1060;f<=1074;++f)next.setFlag(f,false);
    if(!next.setFlag(optional_encounter::kOscarHollow) || !next.setFlag(11810531))return false;
    p=next;return true;
}
enum class OptionalEncounterSupport : uint8_t { SourceBound, HumanoidExecutorPending };
struct OptionalEncounterEntry {
    uint32_t map,entity,defeat_flag,reward_lot;
    OptionalEncounterSupport support;
};
// Metadata over the existing spawn/progression/loot registries, not another actor owner.
constexpr OptionalEncounterEntry kOptionalEncounters[]={
    {1001,optional_encounter::kBlackKnight,optional_encounter::kBlackKnightDefeated,27900000,OptionalEncounterSupport::SourceBound},
    {1801,optional_encounter::kHollowOscar,optional_encounter::kOscarDefeated,7020,OptionalEncounterSupport::HumanoidExecutorPending}
};
}
