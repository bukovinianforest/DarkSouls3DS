#pragma once
#include "gameplay/progression/progression_state.h"
#include "gameplay/progression/optional_encounters.h"
#include "gameplay/progression/world_maps.h"
#include "gameplay/progression/crow_return_source.h"
namespace ds::runtime {
inline uint32_t crowArrivalMap(uint32_t scene) {
    return scene==180130?ds::gameplay::world_maps::Asylum:
           (scene==100225 || scene==100226)?ds::gameplay::world_maps::Firelink:0;
}
// The codec stores the bonfire anchor, not the last player position. A revisited
// Asylum with a checkpoint on another map must use its source entry instead of
// the first-visit cell. This does not activate a bonfire or replay a cinematic.
inline uint32_t crowReturnResumeSpawn(const ds::gameplay::ProgressionState& state,
                                     const ds::gameplay::AsylumSaveData& save) {
    using namespace ds::gameplay;
    const auto checkpoint=world_maps::checkpointMap(save.checkpoint_entity);
    if(world_maps::place(state.currentMap())!=world_maps::Asylum || !save.checkpoint_valid || !checkpoint ||
       checkpoint==world_maps::Asylum || !firstAsylumJourneyCompleted(state))return 0;
    for(const auto& destination:crow_return_source::kDestinations)
        if(destination.map==world_maps::Asylum)return destination.entity;
    return 0;
}
// Map loading is paused and save submission remains suppressed by the pending
// arrival. Actor/event initialization must see the destination map before it
// resolves source revisit conditions. Activation commits this provisional state;
// a failed load restores the same departure snapshot before rebuilding actors.
inline bool stageCrowReturnMap(ds::gameplay::ProgressionState& state,
                               const ds::gameplay::ProgressionState& departure,
                               uint32_t arrival_scene,uint32_t loading_map) {
    const uint32_t destination=crowArrivalMap(arrival_scene);
    if(!destination)return false;
    if(ds::gameplay::world_maps::place(loading_map)!=destination) {
        if(loading_map!=departure.currentMap())return false;
        state=departure;return true;
    }
    auto next=departure;
    if(!next.enterMap(loading_map))return false;
    state=next;return true;
}
}
