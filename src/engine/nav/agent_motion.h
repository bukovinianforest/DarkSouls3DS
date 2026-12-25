// Moving agents along NavQuery paths, and finding a point on the navmesh for a path request.
//
// The original NVM navmeshes do not lie on the collision floor: on Undead Asylum the floor is more
// than 0.10 m above the navmesh somewhere on 37 % of the usable polygons (7 % more than 0.30 m), and
// on the stairs the navmesh runs under the treads as a ramp. An agent standing on the navmesh height
// is sunk into the floor, and a capsule swept from those feet starts inside the next riser (console
// runs 52-56: a Hollow stuck against a 0.27 m face on the stairs). The navmesh is also inset from
// walls, so a character can stand where no polygon lies under it (the player 0.43 m off the edge).
//
// stepAlongPath is one frame of walking: towards the next waypoint, out of other agents' bodies
// (sliding round them), blocked by a head-on contact or a swept axis crossing a vertical wall above
// the step height, the feet on the
// collision floor on walking segments, and never off the navmesh. It keeps no state, so any number of
// agents share it; the order of `bodies` is the only order dependence. No AI: the caller picks the
// path, the speed and what to do when blocked.
//
//   NavLocateResult goal;
//   if (locateOnNavmesh(nav, player_feet, 2.0f, 4.0f, 0.5f, filter, &goal) != NavLocate::None) ...
//   NavMoveOutput m;
//   stepAlongPath(nav, collision, path, waypoint, feet, speed, dt, filter, bodies, n, settings, &m);
//   feet = m.feet; waypoint = m.waypoint;
#pragma once

#include <cstdint>

#include "../collision/collision_query.h"
#include "nav_query.h"

namespace ds {

enum class NavLocate : uint8_t {
    None,     // no usable polygon below/above the point, nor within the fallback radius
    Below,    // a polygon straight below or above (NavMesh::projectPoint)
    Nearest,  // the closest point of a polygon within the fallback radius (NavMesh::nearestPoly)
};
const char* navLocateString(NavLocate l);

struct NavLocateResult {
    NavPoint point;
    NavLocate how = NavLocate::None;
    uint32_t tested = 0;   // polygons tested by the projection (both stages if the fallback ran)
    float distance = 0;    // from the requested point to point.pos (3D)
};

// projectPoint(p, max_up, max_down), else nearestPoly(p, fallback_radius) (0: no fallback).
NavLocate locateOnNavmesh(const NavMesh& mesh, const Vec3& p, float max_up, float max_down, float fallback_radius,
                          const NavFilter& f, NavLocateResult* out);

// Another character the agent must not walk into (vertical cylinder from feet up `height`).
struct NavAgentBody {
    Vec3 feet;
    float radius = 0.35f;
    float height = 1.7f;
    int32_t id = -1;  // reported back in NavMoveOutput::separated_by
};

struct NavAgentSettings {
    float radius = 0.35f;           // body radius against other agents
    float height = 1.7f;
    float arrive = 0.45f;           // the last waypoint closer than this (XZ) counts as reached
                                    // (corners are walked to exactly)
    float step_height = 0.4f;       // the blocking sweep starts this far above the feet (risers, kerbs)
    float probe_radius = 0.1f;      // radius of that sweep: the navmesh already keeps agents off walls
    float head_on = 0.9f;           // a contact blocks only if dot(-normal, direction) exceeds this
    float block_skip = 0.6f;        // no blocking check this close (XZ) to the waypoint: ladders, drops
                                    // and door frames start at walls; actual axis wall crossings still block
    float ground_up = 0.5f;         // floor probe, a ray under the centre: from this far above the
    float ground_down = 1.0f;       // feet to this far below them (walkable triangles)
    float ground_radius = 0.15f;    // sphere probe where the ray finds no floor (cracks), 0: none
    float nav_up = 1.0f;            // the moved feet must project onto the navmesh within these
    float nav_down = 1.5f;
    float nav_slack = 0.1f;         // or lie this close to a polygon (string-pulled corners touch edges)
    float nav_gap = 0.3f;           // or lie on the segment being walked (both ends on the navmesh) this
                                    // close to a polygon: paths cross gaps between linked NVM polygons
    float push_blocked = 0.25f;     // bodies leaving less than this share of the step: separated
    bool falls = false;             // a Drop segment is walked over the floor and ends in Falls where it stops
                                    // (off: the path height is followed down)
    bool along_walls = false;       // a head-on contact that leaves a side is walked along instead of blocking
};

enum class NavMoveResult : uint8_t {
    Moved,      // walked (possibly pushed sideways by a body)
    Reached,    // the last waypoint is within `arrive`: nothing moved
    Blocked,    // head-on contact (block holds it): nothing moved
    Separated,  // other bodies took the step, or hold it where it is (separated_by): moved little or
                // nothing
    OffMesh,    // the step would leave the navmesh (the agent being on it): nothing moved
    Falls,      // `falls`: stepped over the edge of a Drop segment, feet at the height they left it
    Invalid,    // bad arguments or no next waypoint
};
const char* navMoveResultString(NavMoveResult r);

struct NavMoveOutput {
    Vec3 feet;                  // new position (unchanged unless Moved / Separated moved a little)
    float yaw = 0;              // facing of the walk direction (atan2(x, z), model forward is +Z)
    NavMoveResult result = NavMoveResult::Invalid;
    float moved = 0;            // XZ distance moved this step
    uint32_t waypoint = 0;      // index of the waypoint being walked to after this step
    int32_t poly = -1;          // navmesh polygon under the new feet, -1 if none (off the navmesh, or
                                // on the path's line across a gap between polygons)
    bool on_ground = false;     // feet from the collision floor (else from the path height)
    CollisionHit block;         // Blocked: the contact
    int32_t separated_by = -1;  // id of the body that pushed hardest (any result), -1 if none
};

// One step of at most speed * dt along `path` from `feet`, walking to path.points[waypoint]
// (advanced past waypoints already within `arrive`). Walk segments follow the collision floor under
// the centre (as the player's controller does; stairs with a ramp collision are followed exactly, a
// sphere slips into the cracks between ramp and treads) and are checked for blocking; Ladder / Drop /
// Unknown segments follow the path height unchecked (Drop ones not with `falls`).
// Same cursor used by stepAlongPath; lets animation select its directional clip
// before navigation consumes that clip's authored travel distance.
uint32_t nextPathWaypoint(const NavPath& path,uint32_t waypoint,const Vec3& feet,float arrive);
bool stepAlongPath(const NavMesh& mesh, const CollisionQuery& collision, const NavPath& path, uint32_t waypoint,
                   const Vec3& feet, float speed, float dt, const NavFilter& f, const NavAgentBody* bodies,
                   int body_count, const NavAgentSettings& s, NavMoveOutput* out);

}  // namespace ds
