#pragma once
#include "original_ai.h"
#include "engine/nav/navmesh.h"
namespace ds::gameplay {
// Read-only native AI spatial queries. Movement and path-job ownership stay in the existing FSM.
struct OriginalAiWorld {
    const NavMesh* nav=nullptr;
    Vec3 feet,player;
    float yaw=0,player_yaw=0;
    static bool query(void*,OriginalAiCall&);
};
}
