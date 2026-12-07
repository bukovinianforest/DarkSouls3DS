#include "lighting/preview/lighting_views.h"

#include <cmath>
#include "visuals/visual_zone.h"

namespace ds {
namespace preview {

namespace {

constexpr float kPi = 3.14159265f;

// Sources of the numbers: MSB character instances (chars/*.dsa INST), MSB light events and collision
// AABBs (out/lighting/gen/m18_01_00_00/lighting_report.json, collision.dsc). Camera positions are
// chosen to frame them.
const LightingView kViews[] = {
    {"cell", "Start cell, player at the MSB start (LightBank 33 'first cell', FogBank 20)", "h0000B1",
     {-13.75f, 184.74f, 44.5f},
     {-15.25f, 186.65f, 46.3f},
     {-13.75f, 185.6f, 44.3f},
     {{"c0000", {-13.75f, 184.74f, 44.5f}, 0, true, 0}},
     1},
    {"corridor", "Corridor by torch 00 (PointLight 15); Hollow 1810101 at its MSB spot (LightBank 32)", "h0001B1",
     {-13.7f, 185.25f, 35.6f},
     {-13.7f, 187.2f, 40.6f},
     {-14.0f, 186.2f, 29.0f},
     {{"c0000", {-13.7f, 185.25f, 35.6f}, 0, true, 0}, {"c2500", {-14.67f, 185.30f, 23.07f}, 0.57f, false, 1810101}},
     2},
    {"gate", "Torch-lit interior: hall east gate, MSB gate_light + torches 17/18 (LightBank 35 'church', FogBank 23)",
     "h0005B1",
     {12.4f, 198.05f, 25.5f},
     {6.6f, 200.2f, 21.4f},
     {13.6f, 199.4f, 25.5f},
     {{"c0000", {12.4f, 198.05f, 25.5f}, 0, true, 0}},
     1},
    {"stairs", "Landing at the foot of the stairwell between torches 12/13 (PointLight 15, LightBank 32)", "h0003B1",
     {-1.5f, 196.06f, -21.3f},
     {-3.0f, 197.8f, -24.5f},
     {-1.2f, 197.4f, -20.5f},
     {{"c0000", {-1.5f, 196.06f, -21.3f}, 0, true, 0}},
     1},
    {"courtyard", "Courtyard in front of the hall (LightBank 64 'character_entrance', FogBank 35 on characters)",
     "h0401B1",
     {3.0f, 195.91f, -8.0f},
     {-1.0f, 198.2f, -13.0f},
     {3.0f, 196.8f, -4.0f},
     {{"c0000", {3.0f, 195.91f, -8.0f}, 0, true, 0}},
     1},
    {"entrance", "Boss entrance: the hall door (object o8541_0001) seen from the courtyard (LightBank 64)", "h0401B1",
     {6.0f, 197.24f, 0.0f},
     {1.5f, 199.0f, -6.0f},
     {4.0f, 199.0f, 4.0f},
     {{"c0000", {6.0f, 197.24f, 0.0f}, 0.0f, false, 0}},
     1},
    {"arena", "Asylum Demon arena: c2232 at its MSB spot (entity 1810800), the player facing it (LightBank 35)",
     "h0005B1",
     {1.0f, 197.95f, 16.0f},
     {-1.5f, 200.8f, 9.0f},
     {3.0f, 201.0f, 29.5f},
     {{"c0000", {1.0f, 197.95f, 16.0f}, 0.15f, false, 0}, {"c2232", {3.00f, 198.06f, 29.54f}, -kPi, false, 1810800}},
     2},
    {"group", "Four Hollows at their MSB spots and the player outdoors (LightBank 30, FogBank 35 on characters)",
     "h0050B1",
     {6.0f, 197.35f, 48.0f},
     {11.0f, 199.4f, 45.0f},
     {3.5f, 198.0f, 45.5f},
     {{"c0000", {6.0f, 197.35f, 48.0f}, 0, true, 0},
      {"c2500", {1.49f, 197.46f, 49.49f}, -0.35f, false, 1810201},
      {"c2500", {4.40f, 197.29f, 47.05f}, 0.35f, false, 1810202},
      {"c2500", {1.68f, 197.03f, 42.72f}, 0.17f, false, 1810203},
      {"c2500", {4.36f, 198.15f, 40.02f}, 0.0f, false, 1810204}},
     5},
    // Camera eyes/anchors from physical run 20261107-105527-luna-46ce08, frames below.
    // Look points use the recorded player's head as a diagnostic framing choice, not a claim
    // to reproduce the exact unlogged follow-camera pitch or the user's photographs.
    {"recorded-upper", "Physical run frame5063, upper hall candidate", "h0015B1",
     {14.4096f,208.4348f,28.0468f},{15.4f,210.32f,31.27f},{14.4096f,209.8348f,28.0468f},
     {{"c0000",{14.4096f,208.4348f,28.0468f},4.62059f,false,0}},1},
    {"recorded-east", "Physical run frame4577, F2 East door", "h1101B1",
     {-7.9864f,208.4348f,8.4774f},{-8.26f,210.32f,5.1f},{-7.9864f,209.8348f,8.4774f},
     {{"c0000",{-7.9864f,208.4348f,8.4774f},0.08059f,false,0}},1},
    {"recorded-oscar", "Physical run frame4079, boulder wall candidate (static preview state)", "h0013B1",
     {-9.364f,201.7796f,-16.572f},{-9.28f,203.67f,-12.6f},{-9.364f,203.1796f,-16.572f},
     {{"c0000",{-9.364f,201.7796f,-16.572f},3.28359f,false,0}},1},
    {"recorded-cliff", "Physical run frame8161, exit-region approach", "h0054B1",
     {3.222f,212.1392f,94.3138f},{3.66f,213.96f,90.93f},{3.222f,213.5392f,94.3138f},
     {{"c0000",{3.222f,212.1392f,94.3138f},6.16659f,false,0}},1},
    // Exit stairway cameras from the physical run, localized by the user photo3 report.
    {"exit-7750", "Physical run frame7750, exit stairway photo3 candidate", "h5099B1",
     {3.8490f,199.8937f,57.3900f},{3.9600f,201.6400f,54.0100f},{3.8490f,201.2937f,57.3900f},
     {{"c0000",{3.8490f,199.8937f,57.3900f},2.94500f,false,0}},1,false},
    {"exit-7850", "Physical run frame7850, exit stairway photo3 candidate", "h5099B1",
     {3.7218f,203.8631f,65.9158f},{3.4200f,205.6100f,62.3500f},{3.7218f,205.2631f,65.9158f},
     {{"c0000",{3.7218f,203.8631f,65.9158f},2.99400f,false,0}},1,false},
    {"exit-7950", "Physical run frame7950, exit stairway photo3 candidate", "h5099B1",
     {3.2064f,208.9367f,78.4853f},{3.1900f,210.6200f,74.4900f},{3.2064f,210.3367f,78.4853f},
     {{"c0000",{3.2064f,208.9367f,78.4853f},-3.13900f,false,0}},1,false},
    {"exit-8050", "Physical run frame8050, exit stairway photo3 candidate", "h0054B1",
     {3.8809f,210.8096f,88.2207f},{3.7300f,212.5800f,84.4700f},{3.8809f,212.2096f,88.2207f},
     {{"c0000",{3.8809f,210.8096f,88.2207f},3.05500f,false,0}},1},
    {"exit-7650", "Physical run frame7650, exit doorway", "h5099B1",
     {3.4098f,197.3870f,43.1946f},{3.60f,199.35f,39.30f},{3.4098f,198.7870f,43.1946f},
     {{"c0000",{3.4098f,197.3870f,43.1946f},-2.924f,false,0}},1,false},
    {"exit-7700", "Physical run frame7700, first exit steps", "h5099B1",
     {4.0205f,197.9482f,52.3825f},{3.37f,199.73f,48.46f},{4.0205f,199.3482f,52.3825f},
     {{"c0000",{4.0205f,197.9482f,52.3825f},-2.789f,false,0}},1,false},
    {"exit-7725", "Physical run frame7725, exit stair entrance", "h5099B1",
     {4.0059f,199.1991f,56.0591f},{3.97f,200.72f,52.07f},{4.0059f,200.5991f,56.0591f},
     {{"c0000",{4.0059f,199.1991f,56.0591f},2.973f,false,0}},1,false},
    // Actual run131 eyes and player feet. Look targets use player head height; pitch was not logged.
    {"route-7222", "Run131 archer corridor, recorded eye/feet; representative artifact framing", "h0899B1",
     {39.1780f,192.5263f,16.7148f},{38.58f,194.59f,18.83f},{39.1780f,193.9263f,16.7148f},
     {{"c0000",{39.1780f,192.5263f,16.7148f},2.86859f,false,0}},1,false},
    {"route-10257", "Run131 upper route, closest-detail admission failure", "h1400B1",
     {-1.4473f,208.9283f,36.5936f},{-3.48f,210.88f,35.47f},{-1.4473f,210.3283f,36.5936f},
     {{"c0000",{-1.4473f,208.9283f,36.5936f},1.34759f,false,0}},1},
    {"knight-close", "Courtyard Knight material/skin close-up", "h0401B1",
     {3,195.91f,-8},{1.4f,197.3f,-10.1f},{3,197.1f,-8},
     {{"c0000",{3,195.91f,-8},0,true,0}},1},
    {"hollow-close", "Hollow 1810101 at original source placement, animation diagnostic", "h0001B1",
     {-14.67f,185.30f,23.07f},{-13.3f,187.0f,26.3f},{-14.67f,186.1f,23.07f},
     {{"c2500",{-14.67f,185.30f,23.07f},0.57f,false,1810101}},1},
    // Physical PSX manual run frame 3112: recorded eye and feet. The look point is the
    // player's head (diagnostic approximation; the original camera pitch was not logged).
    {"stair-artifact", "Lower corridor stair artifact candidate, PSX manual run frame3112", "h0001B1",
     {-13.9159f,185.6024f,10.4949f},{-13.82f,187.48f,13.96f},{-13.9159f,187.0024f,10.4949f},
     {{"c0000",{-13.9159f,185.6024f,10.4949f},0.195f,false,0},
      {"c2500",{-15.0f,185.5500f,11.3300f},-kPi*0.5f,false,1810106}},2},
};

// Source NPC/bonfire coordinates from m10_02 MSB. Camera placements are diagnostic,
// not reconstructed DSR cameras. Frozen poses make asset/shader A/B comparisons reproducible.
const LightingView kFirelinkViews[] = {
    {"fire-bonfire-seated", "Firelink bonfire, frozen Knight 7701 at t=0.5", "h0000B2_0000",
     {-49.8f,-60.60f,-56.0f}, {-46.8f,-57.7f,-52.0f}, {-51.0f,-59.5f,-56.0f},
     {{"c0000",{-49.8f,-60.60f,-56.0f},-1.4f,false,0,7701,0.5f}},1},
    {"fire-bonfire-standing", "Same Firelink bonfire camera, standing Knight", "h0000B2_0000",
     {-49.8f,-60.60f,-56.0f}, {-46.8f,-57.7f,-52.0f}, {-51.0f,-59.5f,-56.0f},
     {{"c0000",{-49.8f,-60.60f,-56.0f},-1.4f,false,0}},1},
    {"fire-ruins", "Firelink ruins and stairs towards Petrus", "h0000B2_0000",
     {-47.4f,-59.82f,-53.3f}, {-47.400002f,-57.936920f,-50.123013f}, {-30.0f,-53.0f,-90.0f},
     {{"c0000",{-47.4f,-59.82f,-53.3f},2.5f,false,0}},1},
    {"fire-anastacia", "Anastacia stair/cave entrance", "h0050B2_0000",
     {-53.05f,-64.615f,-50.632f}, {-53.059433f,-62.731918f,-47.455029f}, {-53.05f,-63.115f,-50.632f},
     {{"c0000",{-53.05f,-64.615f,-50.632f},3.0f,false,0}},1},
    {"fire-crestfallen", "Knight by source Crestfallen location", "h0000B2_0000",
     {-50.0f,-59.6f,-60.8f}, {-47.0f,-57.7f,-57.5f}, {-51.0f,-58.6f,-62.8f},
     {{"c0000",{-50.0f,-59.6f,-60.8f},0,true,0}},1},
    {"fire-sky", "Firelink sky and distant architecture", "h0000B2_0000",
     {-47.4f,-59.82f,-53.3f}, {-47.4f,-57.8f,-53.3f}, {-30.0f,-40.0f,-105.0f}, {},0},
    {"fire-shade", "Knight at Anastacia shadowed stair landing", "h0050B2_0000",
     {-53.05f,-64.615f,-50.632f}, {-53.059433f,-62.731918f,-47.455029f}, {-53.05f,-63.115f,-50.632f},
     {{"c0000",{-53.05f,-64.615f,-50.632f},0,true,0}},1},
    {"fire-open-knight", "Knight outdoors, matching fixed pose and close camera", "h0000B2_0000",
     {-47.4f,-59.82f,-53.3f}, {-45.5f,-58.3f,-50.5f}, {-47.4f,-58.5f,-53.3f},
     {{"c0000",{-47.4f,-59.82f,-53.3f},0,true,0}},1},
};

}  // namespace

int viewCount() { return int(sizeof(kViews) / sizeof(kViews[0])); }
const LightingView& view(int i) { return kViews[i < 0 ? 0 : (i >= viewCount() ? viewCount() - 1 : i)]; }
int firelinkViewCount() { return int(sizeof(kFirelinkViews) / sizeof(kFirelinkViews[0])); }
const LightingView& firelinkView(int i) {
    return kFirelinkViews[i < 0 ? 0 : (i >= firelinkViewCount() ? firelinkViewCount()-1 : i)];
}

void lookAngles(const Vec3& eye, const Vec3& at, float* yaw, float* pitch) {
    Vec3 d = at - eye;
    const float len = length(d);
    if (len < 1e-4f) {
        *yaw = *pitch = 0.0f;
        return;
    }
    d = d * (1.0f / len);
    *yaw = std::atan2(-d.x, -d.z);
    *pitch = std::asin(d.y < -1 ? -1 : (d.y > 1 ? 1 : d.y));
}

float faceYaw(const Vec3& from, const Vec3& to, float offset) {
    return std::atan2(to.x - from.x, to.z - from.z) + offset;
}

int mapPartBelow(const CollisionWorld& world, const Vec3& p,bool source_water_rules) {
    return visuals::visualPartBelow(world,p,source_water_rules);
}

float floorBelow(const CollisionWorld& world, const Vec3& p, float max_drop, float fallback) {
    RayHit hit;
    return world.valid() && world.raycastDown(p + Vec3(0, 1.5f, 0), max_drop + 1.5f, &hit) ? hit.point.y : fallback;
}

}  // namespace preview
}  // namespace ds
