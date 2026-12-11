// Bonfire-atlas flame records of one frame: the map's flames first, then the encounter flames while
// dsl::kMaxFlames slots remain. Host-buildable (runtime_render.cpp and the runtime tests).
#pragma once
#include "runtime/actor_state.h"
#include "lighting/lighting_types.h"

namespace ds::runtime {

constexpr unsigned kGargoyleFlamesPerBreath = 3;  // spec: up to 3 billboards per breathing gargoyle

// out holds dsl::kMaxFlames records. Encounter flames copy map flame 0 (its atlas and playback), so a
// map without flames shows none. Each encounter flame sets its bit in *lit (always lit). Order:
// map flames, the Hellkite breath, the Bell Gargoyle breaths (1010800 then 1010801), the Burg corpses.
inline unsigned composeFlames(const Actors& A, const dsl::FlameRecord* map, uint32_t map_count,
                              dsl::FlameRecord* out, uint32_t* lit) {
    unsigned count = std::min<uint32_t>(map_count, dsl::kMaxFlames);
    for (unsigned i = 0; i < count; ++i) out[i] = map[i];
    if (!count) return 0;
    if (A.hellkite_fire.active())
        for (unsigned i = 0; i < A.hellkite_flame_count && count < dsl::kMaxFlames; ++i) {
            auto& f = out[count]; f = map[0];
            const auto& p = A.hellkite_flames[i]; f.pos[0] = p.x; f.pos[1] = p.y; f.pos[2] = p.z;
            // Presentation policy: upright fire rises from the source path
            // height. Subtracting the damage radius buried half the atlas in
            // the bridge. A two-diameter billboard makes this reused bonfire
            // atlas readable as a breath wave; the damage sphere is unchanged.
            const float diameter = 2 * A.hellkite_fire.profile().radius;
            f.width = f.height = 2 * diameter; f.entity = 1011060; *lit |= 1u << count++;
        }
    // Bell Gargoyle breath: points spread along the live bullets (GargoyleBreath::flamePoints), each
    // drawn two bullet diameters wide as the Hellkite wave above (presentation policy; the hit
    // radius is unchanged).
    const uint32_t entities[2] = {bell_gargoyle_source::kFirst, bell_gargoyle_source::kSecond};
    for (unsigned g = 0; g < 2 && count < dsl::kMaxFlames; ++g) {
        const auto& breath = A.gargoyles[g].breath;
        if (!breath.count()) continue;
        Vec3 points[kGargoyleFlamesPerBreath]; float diameter[kGargoyleFlamesPerBreath];
        const unsigned room = std::min<unsigned>(kGargoyleFlamesPerBreath, unsigned(dsl::kMaxFlames) - count);
        const int n = breath.flamePoints(points, diameter, int(room));
        for (int i = 0; i < n; ++i) {
            auto& f = out[count]; f = map[0];
            f.pos[0] = points[i].x; f.pos[1] = points[i].y; f.pos[2] = points[i].z;
            f.width = f.height = 2 * diameter[i]; f.entity = entities[g]; *lit |= 1u << count++;
        }
    }
    // Burg burning corpses: the source draws entity-less MSB VFX 100101/100102, multi-texture
    // FFX the port does not interpret. Presentation policy: the bonfire atlas rises from each
    // VFX region point, one hazard-sphere diameter wide and tall, always lit.
    if (A.burg_fire_owner >= 0)
        for (const auto& h : gameplay::burg_fire::kHazards) {
            if (count >= dsl::kMaxFlames) break;
            auto& f = out[count]; f = map[0];
            f.pos[0] = h.flame.x; f.pos[1] = h.flame.y; f.pos[2] = h.flame.z;
            f.width = f.height = 2 * h.radius; f.entity = h.object; *lit |= 1u << count++;
        }
    return count;
}

}  // namespace ds::runtime
