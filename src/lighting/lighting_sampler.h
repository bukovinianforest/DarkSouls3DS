// Lighting math shared by LightingSystem and the tests: L1 SH terms, point-light attenuation and the
// bounded, deterministic point-light selection. No allocation, no platform code.
#pragma once

#include <cstdint>

#include "engine/math3d.h"
#include "lighting/lighting_types.h"

namespace ds {
namespace lighting {

constexpr int kMaxPointLights = 8;  // hard bound of the selection buffer (the file's max_point_lights <= this)

// Least-squares L1 projection of rgb * max(0, n.L): adds 0.25 rgb + 0.5 rgb (n.L). `to_light` is unit.
void shAddDirectional(float sh[3][4], const float rgb[3], const Vec3& to_light, float scale = 1.0f);

// Full strength up to fade_begin, linear to 0 at fade_end (PointLightBank dwindleBegin/End).
float pointAttenuation(float distance, float fade_begin, float fade_end);

struct PointSample {
    uint32_t index;   // into the point-light array
    float weight;     // attenuation at the sample point
    float strength;   // weight * max colour channel (the sort key)
    Vec3 to_light;    // unit, from the sample point
};

// The up to `max_lights` (<= kMaxPointLights) strongest lights at `p`, strongest first; ties keep the
// lower index. Lights closer than 1 cm contribute no direction (to_light = up). Returns the count.
int selectPointLights(const dsl::PointLightRecord* lights, uint32_t count, const Vec3& p, int max_lights,
                      PointSample out[kMaxPointLights], uint32_t* considered = nullptr);

// Zone record interpolation state (what LightingSystem blends between zones).
struct ZoneLight {
    float sh[3][4];
    float env_scale[3];
    float key_dir[3];
    float key_color[3];
};

void zoneFromRecord(const dsl::CharLightRecord& r, ZoneLight* out);
// a + (b - a) * t for every term; the key direction is renormalised (b's if the mix degenerates).
void lerpZone(const ZoneLight& a, const ZoneLight& b, float t, ZoneLight* out);

// sh = zone.sh + env_scale * env_sh + sum of the selected point lights (L1), key from the zone.
void composeCharacterLight(const ZoneLight& zone, const float env_sh[3][4], const dsl::PointLightRecord* lights,
                           const PointSample* samples, int sample_count, CharacterLight* out);

}  // namespace lighting
}  // namespace ds
