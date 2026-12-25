// LightingSystem: the runtime side of lighting.dsl. Per frame the game tells it which collision part the
// player (or camera) is over; it blends that zone's source lighting in over `blend_seconds` and hands out
//   - per character: SH + one key light (Renderer::drawCharacter after setCharacterKeyLight),
//   - per frame: the fog for the world and for characters (Renderer::setFogOverride).
// Disabled, before the first zone with data, or without a valid file, every query says "no override"
// and the renderer keeps its original path (scene ENVL SH, RenderSettings fog).
// One allocation at init (the collision part -> zone map); none afterwards. Not thread-safe.
#pragma once

#include <cstdint>

#include "engine/math3d.h"
#include "engine/renderer/fog_curve.h"
#include "lighting/lighting_file.h"
#include "lighting/lighting_sampler.h"

namespace ds {

struct LightingConfig {
    // The renderer's projection and its own fog (RenderSettings znear/zfar/fog_near/fog_far, MapInfo
    // fog colour): the fog LUT is built for this projection, and zones without source fog go back to it.
    float znear = 0.15f;
    float zfar = 160.0f;
    float fog_near = 25.0f;
    float fog_far = 80.0f;
    float scene_fog_color[3] = {0, 0, 0};
    bool characters = true;    // zone lighting + key light on characters
    bool point_lights = true;  // MSB torches on characters
    bool world_fog = true;     // source fog on the world
    bool char_fog = true;      // source fog on characters
    int max_point_lights = -1; // -1: the file's value (<= lighting::kMaxPointLights)
    FogDepthMode fog_depth=FogDepthMode::Perspective;
    bool distance_fog = false;
    bool fog_wall = false;     // with distance_fog: opaque at fog_far, characters take the world's fog
    float fog_wall_clear = 0;  // > 0: the wall's ramp starts here (fogWallCurve)
};

struct LightingStats {
    uint32_t zone_changes = 0;
    uint32_t unknown_parts = 0;      // update() with a part that has no zone record
    uint32_t fog_rebuilds = 0;       // fog LUTs recomputed (zone blends only)
    // per frame (reset by update)
    uint32_t char_queries = 0;
    uint32_t lights_considered = 0;  // point lights inside the box test
    uint32_t lights_applied = 0;
    uint32_t max_lights_one_char = 0;
};

class LightingSystem {
public:
    // `part_name(ctx, i)` is collision part i's name (CollPart::name); zones are matched by name.
    using PartName = const char* (*)(const void* ctx, uint32_t index);
    bool init(const LightingData* data, PartName part_name, const void* ctx, uint32_t part_count,
              const LightingConfig& cfg);
    void shutdown();
    bool ready() const { return data_ != nullptr; }

    void setEnabled(bool on) { enabled_ = on; }
    bool enabled() const { return enabled_; }

    // Once per frame, before drawing. `part`: collision part index (-1: unknown, keeps the current zone).
    void update(int part, float dt);

    // Cast Light: the light at the caster's side, by the floor of the current zone. nullptr: none. After update().
    void setLamp(const Vec3* at);
    bool lampLit() const { return lamp_ != nullptr; }
    // The lamp for the map's surfaces (Renderer::setMapLamp); null when none burns here.
    const dsl::PointLightRecord* lamp() const { return enabled_ ? lamp_ : nullptr; }

    // false: no override (draw with the original SH and no key light).
    bool characterLight(const Vec3& center, const float env_sh[3][4], lighting::CharacterLight* out);
    // Static render parts carry their own LightBank/FogBank IDs, independently of
    // the player's collision zone. Name lookup is used only at renderer binding.
    const dsl::LightZone* worldZone(const char* name) const;
    bool worldLight(const dsl::LightZone* zone, const float env_sh[3][4], lighting::CharacterLight* out) const;
    // What a surface with a lightmap is multiplied by (the lightmaps hold the map's first set of lights): 0xAABBGGRR,
    // 128 = 1. 0: nothing. `zone`: from worldZone().
    uint32_t worldTint(const dsl::LightZone* zone) const {
        return data_ && data_->tints && enabled_ && zone ? data_->tints[zone-data_->world_zones] : 0;
    }
    uint32_t fogCount() const { return data_ ? data_->fog_count : 0; }
    uint32_t worldPartCount() const { return data_ ? data_->world_zone_count : 0; }
    bool worldFogRecord(uint16_t record, FogOverride* out, float background_far=0) const;
    SourceTone sourceTone()const{return enabled_?tone_:SourceTone();}
    // nullptr: no override (the renderer's own fog). Valid until the next update().
    const FogOverride* worldFog() const;
    // The renderer's new far plane and fog wall (Renderer::setViewRange): rebuild the LUT depths and the
    // current zone's fog at once, without a blend.
    void setViewRange(float zfar, float fog_far, float fog_wall_clear);
    const FogOverride* characterFog() const;

    int zoneOfPart(int part) const;  // -1 if none
    int currentZone() const { return zone_; }
    const dsl::LightZone* zone(int z) const;
    float blend() const { return blend_t_; }  // 1 = settled
    const LightingStats& stats() const { return stats_; }
    uint32_t maxPointLights() const { return max_lights_; }

private:
    // Zone changes blend in LUT space: from = what was on screen when the zone changed (exact even if a
    // blend was interrupted), to = the new zone's curve.
    struct FogBlend {
        float from_vis[kFogLutEntries];
        float to_vis[kFogLutEntries];
        float from_color[3], to_color[3];
        bool from_original = true;  // the renderer's own fog was on screen at the start
        bool to_original = true;    // the target is the renderer's own fog
        bool active = false;        // an override is being drawn
        FogOverride out;
    };
    FogCurve fogTarget(uint16_t rec, bool* original) const;
    void curveLut(const FogCurve& c, float out[kFogLutEntries]) const;
    void evalFog(FogBlend* b, float t);
    void retarget(FogBlend* b, const FogCurve& target, bool original, bool snap);

    const LightingData* data_ = nullptr;
    LightingConfig cfg_;
    uint16_t* part_zone_ = nullptr;  // collision part -> zone index (0xFFFF none)
    uint32_t part_count_ = 0;
    uint32_t max_lights_ = 0;
    bool enabled_ = true;

    const dsl::PointLightRecord* lamp_ = nullptr;
    Vec3 lamp_at_;
    int zone_ = -1;
    bool have_light_ = false;        // a zone with a character light record was seen
    lighting::ZoneLight from_{}, to_{}, cur_{};
    FogCurve original_;
    SourceTone tone_,tone_from_,tone_to_;
    FogBlend world_, chars_;
    float depth_[kFogLutEntries] = {};  // view depth of each LUT position
    float blend_t_ = 1.0f;
    uint32_t revision_ = 0;
    LightingStats stats_;
};

}  // namespace ds
