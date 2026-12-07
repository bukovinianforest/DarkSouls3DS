#pragma once
#include <cstddef>
#include <cstdio>
#include <cstring>
#include "engine/assets/scene_file.h"
#include "engine/math3d.h"
#include "gameplay/progression/crow_return_source.h"
#include "gameplay/progression/world_maps.h"
namespace ds::runtime {
// Keep the first session's diagnostic paths compatible. Later sessions get their
// own directory, so an in-process reload cannot truncate queued CSV output.
inline bool mapLogDirectory(const char* base, unsigned generation, char* out, size_t capacity) {
    if (!base || !*base || !out || !capacity) return false;
    // Bound filesystem metadata as well as writer bytes. The session-bounded
    // FileSink opens exclusively, so later diagnostic opens are rejected rather
    // than truncating an earlier map's CSV. Gameplay map transitions still run.
    if(generation>1024)generation=1024;
    const int n=generation ? std::snprintf(out,capacity,"%s/s%u",base,generation)
                           : std::snprintf(out,capacity,"%s",base);
    if(n<=0 || size_t(n)>=capacity){out[0]=0;return false;}
    return true;
}
// The original spawn lookup, shared by availability preflight and activation.
inline bool findMapSpawn(const SceneData& scene, uint32_t id, Vec3* position, float* yaw) {
    if(!position || !yaw)return false;
    for(uint32_t i=0;i<scene.entity_count;++i) {
        const auto& entity=scene.entities[i];
        if(entity.kind!=dsf::kEntSpawnPoint || entity.entity_id!=int32_t(id))continue;
        *position=vec3(entity.pos);*yaw=entity.yaw;return true;
    }
    // A source MSB PlayerStart (not a SpawnPointEvent); no fixture coordinates.
    if(scene.info && id==ds::gameplay::homeward_source::kFallbackSpawn &&
       ds::gameplay::world_maps::is(scene.info->map_id,ds::gameplay::homeward_source::kFallbackMap)) {
        *position=vec3(ds::gameplay::homeward_source::kFallbackPosition);
        *yaw=ds::gameplay::homeward_source::kFallbackYaw;return true;
    }
    // These are source EMEVD move_to_region destinations, not bonfire spawn
    // events. Keep the file format unchanged and bind only audited region IDs.
    for(const auto& region:ds::gameplay::crow_return_source::kDestinations)
        if(scene.info && id==region.entity && ds::gameplay::world_maps::is(scene.info->map_id,region.map)) {
            *position=Vec3(region.x,region.y,region.z);*yaw=region.yaw;return true;
        }
    return false;
}
inline bool findMapSpawn(const SceneSpawnProbe& probe, uint32_t id, Vec3* position, float* yaw) {
    SceneData view;
    view.info=&probe.info;
    view.entities=probe.found?&probe.entity:nullptr;
    view.entity_count=probe.found?1:0;
    return findMapSpawn(view,id,position,yaw);
}
} // namespace ds::runtime
