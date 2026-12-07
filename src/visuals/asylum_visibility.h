#pragma once
#include <cstdint>

namespace ds::visuals {
struct AsylumVisualFlags {
    bool cp1_passed=false,oscar_wall_broken=false,arena_floor_broken=false,boulder_finished=false;
};
// Rendering only: no event-state mutation. EMEVD 11810200 slot 1 disables 1811211 before
// ObjectDestroyed(1811210); 11810220 disables 1811201 before the return-visit floor trigger.
// Their intact FLVER poses overlap 1811210/1811200 exactly. DestroyObject fragment poses are
// not converted, so alternate destroyed instances stay hidden rather than showing an intact clone.
inline bool asylumStaticObjectHidden(int32_t entity,const AsylumVisualFlags& f) {
    if(entity==1811211 || entity==1811201)return true;
    if(entity==1811700 && f.cp1_passed)return true;
    if((entity==1811210 || entity==1811212) && f.oscar_wall_broken)return true;
    if((entity==1811200 || entity==1811202) && f.arena_floor_broken)return true;
    return entity==1811217 && !f.boulder_finished;
}
} // namespace ds::visuals
