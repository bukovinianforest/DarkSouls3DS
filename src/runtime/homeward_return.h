#pragma once
#include "map_manager.h"
#include "gameplay/progression/progression_state.h"
#include "gameplay/progression/world_maps.h"
namespace ds::runtime {
// Source bonfire identity is independent of the current travel placement.
inline uint32_t homewardDestination(const ds::gameplay::ProgressionState& state) {
    using namespace ds::gameplay;
    const auto bonfire=state.restedBonfire();
    if(!bonfire)return homeward_source::kFallbackSpawn;
    if(!state.flag(BonfireController::flagFor(bonfire)))return 0;
    return BonfireController::spawnFor(bonfire);
}
inline bool homewardArrival(uint32_t destination,const MapRequest& request) {
    return destination && request.spawn_entity==destination && !request.has_position &&
        ds::gameplay::world_maps::place(ds::gameplay::world_maps::id(request.id))==ds::gameplay::world_maps::checkpointMap(destination);
}
// Reuse the transport's one rollback snapshot. It already includes the committed
// item debit. Provisional map/respawn mutations cannot escape a failed load.
inline bool stageHomewardMap(ds::gameplay::ProgressionState& state,
                            const ds::gameplay::ProgressionState& departure,
                            uint32_t destination,const MapRequest& request) {
    using namespace ds::gameplay;
    if(!destination)return false;
    auto next=departure;
    if(homewardArrival(destination,request)) {
        if(!next.enterMap(world_maps::id(request.id)))return false;
        if(destination!=homeward_source::kFallbackSpawn && !next.refillEstus())return false;
        next.resetEnemyDefeats();
    } else if(world_maps::id(request.id)!=departure.currentMap() || !request.has_position)return false;
    state=next;return true;
}
} // namespace ds::runtime
