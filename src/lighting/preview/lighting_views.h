// Fixed Undead Asylum viewpoints for the lighting before/after comparison (LightingPreview.3dsx).
// Platform independent: tests/lighting checks every view against the converted collision (each anchor
// must stand on the collision part named here, so the view really shows that zone's source lighting).
//
// Positions are runtime coordinates (MSB x, y, -z). Characters with an entity id stand where the MSB
// puts them; the player is a test placement (where a player can stand). No light is added or moved
// anywhere. No view has a verified screenshot of the original game to compare against.
#pragma once

#include <cstdint>

#include "engine/collision/collision_world.h"
#include "engine/math3d.h"

namespace ds {
namespace preview {

struct ViewCharacter {
    const char* model;   // c0000 player, c2500 Hollow, c2232 Asylum Demon
    float pos[3];        // feet (y probed from collision.dsc; the preview snaps it to the floor below again)
    float yaw;           // draw yaw (faces (sin yaw, 0, cos yaw)); ignored when face_camera
    bool face_camera;    // turned towards the camera, 35 degrees off-axis (side light stays visible)
    int32_t entity_id;   // MSB entity for MSB placements, 0 for test placements
    uint32_t animation = 0;
    float animation_time = 0.5f;
};

constexpr int kMaxViewCharacters = 6;

struct LightingView {
    const char* id;          // short name (log, screenshots)
    const char* title;       // what the view shows
    const char* part;        // collision part the anchor stands on (the zone)
    float anchor[3];         // the "player" probe (the game probes player + 1.6 m)
    float eye[3];
    float look[3];
    ViewCharacter chars[kMaxViewCharacters];
    int char_count;
    bool expect_lighting=true;
};

int viewCount();
const LightingView& view(int i);
int firelinkViewCount();
const LightingView& firelinkView(int i);

// Camera angles for Renderer/viewMatrix (forwardFromAngles convention) looking from `eye` at `at`.
void lookAngles(const Vec3& eye, const Vec3& at, float* yaw, float* pitch);
// Draw yaw that turns a character at `from` towards `to`, plus `offset` radians.
float faceYaw(const Vec3& from, const Vec3& to, float offset = 0.0f);

// The map collision part under `p` as the game picks it for draw groups and ambient light (probe from
// 0.5 m above, through object parts; -1 for parts without display groups or nothing below).
int mapPartBelow(const CollisionWorld& world, const Vec3& p,bool source_water_rules=false);
// Floor height under `p`: the first collision hit (objects too) from p.y + 1.5 down to p.y - max_drop.
float floorBelow(const CollisionWorld& world, const Vec3& p, float max_drop, float fallback);

}  // namespace preview
}  // namespace ds
