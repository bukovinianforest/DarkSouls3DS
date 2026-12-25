// Loading and validation of lighting.dsl. Platform independent (stdio only): tests/lighting runs it
// under AddressSanitizer. Every value is checked (references, finite numbers, ranges) so a damaged
// file is refused as a whole and the caller keeps the original rendering path.
#pragma once

#include <cstdint>

#include "engine/assets/scene_file.h"
#include "lighting/lighting_types.h"

namespace ds {

struct LightingData {
    uint8_t* data = nullptr;   // owns the whole file (malloc)
    uint32_t size = 0;
    const dsl::LightingInfo* info = nullptr;
    const dsl::LightZone* zones = nullptr;
    uint32_t zone_count = 0;
    const dsl::LightZone* world_zones = nullptr; // optional LWRL; MSB render parts, not collision zones
    uint32_t world_zone_count = 0;
    const uint32_t* tints = nullptr; // optional LTNT, one per world_zones record: 0xAABBGGRR, 128 = unchanged
    uint32_t tint_count = 0;
    const dsl::CharLightRecord* char_lights = nullptr;
    uint32_t char_light_count = 0;
    const dsl::FogRecord* fogs = nullptr;
    uint32_t fog_count = 0;
    const dsl::PointLightRecord* points = nullptr;
    uint32_t point_count = 0;
    const dsl::PointLightRecord* lamps = nullptr; // optional LLMP
    uint32_t lamp_count = 0;
    const dsl::ToneBinding* tones = nullptr; // optional LTON, keyed by source collision part
    uint32_t tone_count = 0;
    const dsl::FlameRecord* flames = nullptr;
    uint32_t flame_count = 0;
};

// On success `out` owns `buffer` (malloc); on failure the caller frees it.
LoadError parseLighting(uint8_t* buffer, uint32_t size, LightingData* out);
LoadError loadLighting(const char* path, LightingData* out);
void freeLighting(LightingData* data);

}  // namespace ds
