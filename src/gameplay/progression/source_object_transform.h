#pragma once
#include "world_interaction_source_tables.h"
#include <cstring>

namespace ds::gameplay {
// Restore only the source-qualified rigid rotations that INST's yaw cannot
// represent. Called before CharWorld and DoorSystem acquire the object.
inline bool sourceObjectRotation(uint32_t map,uint32_t entity,const char* part,float* rotation) {
    if(!part || !rotation)return false;
    for(const auto& r:world_source::kChestRotations) {
        if(r.map!=map || r.entity!=entity || std::strcmp(r.part,part))continue;
        std::memcpy(rotation,r.rotation,sizeof(r.rotation));return true;
    }
    return false;
}
}
