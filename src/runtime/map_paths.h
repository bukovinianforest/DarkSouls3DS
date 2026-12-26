#pragma once
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <sys/stat.h>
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
// A file of a map: its own folder's, else that of the whole map it is a part of (world_maps::kMaps `scene`).
inline bool mapFile(char* out, size_t capacity, const char* root, const char* map, const char* file) {
    namespace wm=ds::gameplay::world_maps;
    const char* scene=wm::sceneName(wm::id(map));
    for(const char* folder:{map,scene}) {
        const int n=std::snprintf(out,capacity,"%s/maps/%s/%s",root,folder?folder:map,file);
        if(n<=0 || size_t(n)>=capacity){out[0]=0;return false;}
        struct stat info;
        if(!scene || !std::strcmp(map,scene) || stat(out,&info)==0)break;
    }
    return true;
}
// Whether the data holds this map: a scene in its own folder. The folder of the whole map does not stand in for a zone's.
inline bool mapInData(const char* root,const char* map) {
    char path[192];struct stat info;
    const int n=root && map?std::snprintf(path,sizeof(path),"%s/maps/%s/scene.dsm",root,map):0;
    return n>0 && size_t(n)<sizeof(path) && stat(path,&info)==0;
}
// The maps a build left out (recipe step unpublished-maps), as world_maps::bit.
inline uint32_t absentMaps(const char* root) {
    uint32_t absent=0;
    for(const auto& map:ds::gameplay::world_maps::kMaps)if(!mapInData(root,map.name))absent|=ds::gameplay::world_maps::bit(map.id);
    return absent;
}
// The heading of a place in the map's data is a model's, which faces +z; the controller faces -z.
inline float playerHeading(float yaw) { return std::remainder(yaw+3.14159265358979323846f,6.28318530717958647692f); }
// The original spawn lookup, shared by availability preflight and activation.
inline bool findMapSpawn(const SceneData& scene, uint32_t id, Vec3* position, float* yaw) {
    if(!position || !yaw)return false;
    for(uint32_t i=0;i<scene.entity_count;++i) {
        const auto& entity=scene.entities[i];
        if(entity.kind!=dsf::kEntSpawnPoint || entity.entity_id!=int32_t(id))continue;
        *position=vec3(entity.pos);*yaw=playerHeading(entity.yaw);return true;
    }
    // A source MSB PlayerStart (not a SpawnPointEvent); no fixture coordinates.
    if(scene.info && id==ds::gameplay::homeward_source::kFallbackSpawn &&
       ds::gameplay::world_maps::is(scene.info->map_id,ds::gameplay::homeward_source::kFallbackMap)) {
        *position=vec3(ds::gameplay::homeward_source::kFallbackPosition);
        *yaw=playerHeading(ds::gameplay::homeward_source::kFallbackYaw);return true;
    }
    // These are source EMEVD move_to_region destinations, not bonfire spawn
    // events. Keep the file format unchanged and bind only audited region IDs.
    for(const auto& region:ds::gameplay::crow_return_source::kDestinations)
        if(scene.info && id==region.entity && ds::gameplay::world_maps::place(ds::gameplay::world_maps::id(scene.info->map_id))==region.map) {
            *position=Vec3(region.x,region.y,region.z);*yaw=playerHeading(region.yaw);return true;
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
