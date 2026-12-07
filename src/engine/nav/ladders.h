// Ladders found in the navmesh. NVM data flags the floor polygons at a ladder's bottom and top with
// kNavFlagLadder, and the ladder itself is a strip of vertical polygons between them
// (NavTransition::Ladder). LadderSet gives each ladder's face and the floors at both ends, and which
// ladder a character can get onto from where it stands; how it climbs (clips, timing) is the caller's.
//
//   LadderSet ladders;  ladders.build(navmesh);          // once, after NavMesh::init
//   bool from_top;
//   int l = ladders.findStart(feet, facing, &from_top);  // -1 if none in reach
//   const Ladder& ladder = ladders.ladder(l);
#pragma once

#include <cstdint>

#include "../math3d.h"
#include "navmesh.h"

namespace ds {

// Heights are the navmesh's, which can sit a little off the collision floor (0.17 m below it at the
// foot of the asylum's upper ladder).
struct Ladder {
    Vec3 foot;          // on the ladder's face, mid-width, at the height of the bottom floor
    Vec3 facing;        // horizontal unit vector a climber faces: from the bottom floor's side towards the
                        // face; the top floor lies beyond the face (over the top, along +facing)
    float top = 0;      // height of the top floor
    float width = 0;    // of the vertical strip
};

struct LadderConfig {
    float reach = 1.0f;           // horizontal distance from the feet to the ladder's foot, or to its top edge
    float height_slack = 0.5f;    // between the feet and that end's floor
    float side_slack = 0.3f;      // sideways beyond half the ladder's width
    float max_angle_deg = 60.0f;  // between the facing and the climbing direction (from above: its reverse)
};

class LadderSet {
public:
    static constexpr uint32_t kMaxLadders = 32;

    // Finds the ladders of `nav`: each connected strip of Ladder polygons with Ladder-flagged floor
    // polygons at its bottom and its top, the two on opposite sides of the strip. Returns the count.
    uint32_t build(const NavMesh& nav, const LadderConfig& cfg = LadderConfig());
    void clear() { count_ = 0; }
    uint32_t count() const { return count_; }
    const Ladder& ladder(uint32_t i) const { return ladders_[i]; }
    const LadderConfig& config() const { return cfg_; }

    // The ladder a character at `feet` facing `facing` can get onto now: from below (on the bottom
    // floor before the face, facing it) or from above (on the top floor beyond the top edge, facing
    // the ladder). The nearest wins; -1 if none.
    int findStart(const Vec3& feet, const Vec3& facing, bool* from_top) const;

private:
    Ladder ladders_[kMaxLadders];
    uint32_t count_ = 0;
    LadderConfig cfg_;
};

}  // namespace ds
