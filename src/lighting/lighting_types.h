// lighting.dsl (DSL1 version 1): source lighting for characters and atmosphere, written by
// tools/asset_converter/dsconv/lighting_converter.py (struct layouts mirrored there; docs/FORMAT.md).
// Same container as scene.dsm: FileHeader, section table, payloads, CRC-32 over [32, meta_end).
// The file is optional: without it (or if it fails validation) the renderer keeps its original path.
#pragma once

#include <cstdint>

#include "engine/assets/dsm_format.h"
#include "engine/renderer/source_tone.h"

namespace dsl {

constexpr uint32_t kLightingMagic = dsf::fourcc('D', 'S', 'L', '1');
constexpr uint16_t kLightingVersion = 1;

enum SectionType : uint32_t {
    kSecInfo = dsf::fourcc('L', 'I', 'N', 'F'),
    kSecZones = dsf::fourcc('L', 'Z', 'O', 'N'),
    kSecCharLights = dsf::fourcc('L', 'C', 'H', 'R'),
    kSecFogs = dsf::fourcc('L', 'F', 'O', 'G'),
    kSecPoints = dsf::fourcc('L', 'P', 'N', 'T'),
    kSecFlames = dsf::fourcc('L', 'F', 'L', 'M'),
    kSecTints = dsf::fourcc('L', 'T', 'N', 'T'),  // optional uint32 per LWRL record: a second set's change of the lightmaps
    kSecLamps = dsf::fourcc('L', 'L', 'M', 'P'),  // optional PointLightRecords without a place: Cast Light's
};

constexpr uint16_t kNoRecord = 0xFFFF;
constexpr uint32_t kNoDefault = 0xFFFFFFFFu;

enum ZoneFlags : uint16_t { kZoneHasLight = 1, kZoneHasFog = 2, kZoneHasWorldFog = 4 };
enum FogFlags : uint32_t { kFogActive = 1 };
// LightingInfo.flags remains reserved. The rejected gamma2 experiment used bit 0;
// refuse those assets rather than silently combining their tints with this shader.

struct LightingInfo {
    char map_id[16];
    float exposure;            // runtime units per source unit (calibration; see the report)
    float env_gain;            // gain the scene's ENVL coefficients were written with
    uint32_t zone_count;
    uint32_t char_light_count;
    uint32_t fog_count;
    uint32_t point_count;
    float blend_seconds;       // zone-to-zone interpolation (engine choice)
    uint32_t default_light;    // record used before any zone is known (kNoDefault: original path)
    uint32_t default_fog;
    uint32_t max_point_lights; // per character
    float fog_tail_fraction;   // engine fade over the last part of the draw distance
    uint32_t flags;
    uint32_t reserved[4];
};
static_assert(sizeof(LightingInfo) == 80, "LightingInfo layout");

// One per MSB collision part (matched to collision.dsc by name at runtime).
struct LightZone {
    char part_name[16];
    uint16_t char_light;       // CharLightRecord, kNoRecord: none
    uint16_t char_fog;         // FogRecord for characters
    uint16_t world_fog;        // FogRecord for the world (only rows map pieces use)
    int16_t src_light, src_fog, src_point, src_tonemap;  // DrawParam row ids (diagnostics)
    uint16_t flags;            // ZoneFlags
};
static_assert(sizeof(LightZone) == 32, "LightZone layout");

// Character lighting of one LightBank row, already in runtime units (shader colour, 0.5 = texture x 1).
struct CharLightRecord {
    int32_t src_row;
    float sh[3][4];            // hemisphere + secondary directionals, L1, world space (rows R,G,B; w constant)
    float env_scale[3];        // multiplies the scene's ENVL SH the game picked (GI_EnvDif x envDif colour)
    float key_dir[3];          // strongest directional: unit vector towards the light, world space
    float key_color[3];        // its colour, evaluated per vertex as max(0, n.L) * key_color
    uint32_t reserved[2];
};
static_assert(sizeof(CharLightRecord) == 96, "CharLightRecord layout");

struct ToneBinding {
    char part_name[16];
    int32_t source_row; // MSB tone_correction_id; independent of tone_map_id
    ds::SourceToneRecord tone;
};
static_assert(sizeof(ToneBinding)==56,"ToneBinding layout");

struct FogRecord {
    int32_t src_row;
    float begin, end;          // metres
    float density;             // fog reached at `end`, 0..1 (FogBank strength / 100)
    float color[3];            // display colour 0..1
    uint32_t flags;            // FogFlags
};
static_assert(sizeof(FogRecord) == 32, "FogRecord layout");

struct PointLightRecord {
    float pos[3];              // runtime space
    float color[3];            // runtime units at full strength
    float fade_begin, fade_end;  // full strength up to fade_begin, 0 at fade_end (metres)
    int32_t src_row;           // PointLightBank row
    uint16_t msb_index;        // MSB light event
    uint16_t flags;
    char name[24];
};
static_assert(sizeof(PointLightRecord) == 64, "PointLightRecord layout");
// The light of Cast Light over a floor of LightZone::src_point p is the lamp whose src_row is p + kLampRow (native 0x3BB8F0).
constexpr int kLampRow = 30;

// Optional bonfire visual adaptation. Position/identity/colour are source-derived;
// quad size and regular atlas playback are explicitly converter port policies.
struct FlameRecord {
    float pos[3];
    uint32_t entity, lit_flag;
    float width, height, cycle_seconds;
    uint16_t columns, rows;
    uint8_t color[4];
    uint32_t source_effect, texture_id;
};
static_assert(sizeof(FlameRecord) == 48, "FlameRecord layout");
constexpr uint32_t kMaxFlames=8;

}  // namespace dsl

namespace ds {
namespace lighting {

// What one character is drawn with (world space; Renderer::drawCharacter rotates it into model space).
struct CharacterLight {
    float sh[3][4];
    float key_dir[3];
    float key_color[3];
};

}  // namespace lighting
}  // namespace ds
