#pragma once

#include <cstdint>

#include "../../engine/nav/agent_motion.h"

namespace ds::gameplay {
class WorldCollision;
struct HollowAiOutput;
// Source Approach owns a validated formation goal even during temporary LOS loss.
// Only visible targets may use the player's current position.
bool useHollowApproachGoal(const HollowAiOutput& output,bool ranged,const Vec3& last_known,
                          const Vec3& player,Vec3* anchor);

// Candidate goals may stand above a stair-edge nav polygon. Search the existing
// 0.75 m distance envelope, then enforce separate 0.5 m XZ / 0.65 m vertical bounds.
// A 0.5 m 3D fallback wrongly rejected points within both of those caller limits.
// `beside`: a point that no polygon holds becomes the nearest place on the mesh within this distance.
bool locateHollowGoal(const NavMesh& navmesh, const Vec3& requested, const NavFilter& filter,
                      NavLocateResult* result, float beside = 0);
// A script can name a point beside the floor: event 11205032 sends the butterfly's enemy across the bridge at one in the air.
constexpr float kBesideFloor = 16;

// The polygon an enemy's way starts from. The original (DarkSoulsRemastered.exe, RVA 0x5E3920, 0x5E4800, 0x603540) takes
// the triangle nearest to the body, at any distance and with no look at walls: the body then walks there against its
// own collision. The port's walker is not stopped by every wall and floor, so a start farther than a step from the
// feet counts only within kHollowStartReach and along a line it can walk: a floor all the way, nothing in between.
inline constexpr float kHollowStartReach = 6.0f;
bool locateHollowStart(const NavMesh& navmesh, const WorldCollision& collision, const Vec3& feet, const NavFilter& filter,
                       NavLocateResult* result);
// Such a way begins at the feet: puts them before the first point if that is farther than the near start above allows.
void beginHollowPathAt(const Vec3& feet, NavPath* path);

// Select a stable, reachable point around the player. Rejected slots belong to this target anchor;
// callers clear them when the player has moved enough to make the old failures stale.
bool findHollowApproachGoal(const NavMesh& navmesh, const Vec3& player, float radius, int actor_order, uint8_t first_slot,
                            uint16_t rejected_slots, const Vec3* assigned_goals, int assigned_count,
                            NavPoint* goal, uint8_t* slot);

// A firing/retreat position stays on the actor's floor, prefers the actor's current side of the
// target and respects occupied goals. Sliced NavQuery still proves the final walk-only path.
bool findHollowRangedGoal(const NavMesh& navmesh, const WorldCollision& collision, Vec3 actor, Vec3 target,
                         float radius, bool retreat, uint16_t rejected_slots,
                         const Vec3* assigned_goals, int assigned_count, NavPoint* goal, uint8_t* slot);

// A failed goal projection is independent of the actor's current path. Do not
// repeat it for the identical requested point on the same navmesh revision.
// Any change in coordinates or door/mesh revision admits a new query; no new
// projection tolerance, timer or failed-path policy is introduced here.
struct HollowGoalFailure {
    bool blocks(const Vec3& goal, uint32_t revision) const;
    void remember(const Vec3& goal, uint32_t revision);
    void clear() { active = false; }

private:
    Vec3 point{};
    uint32_t mesh_revision = 0;
    bool active = false;
};

enum class HollowMoveRecovery : uint8_t { None, ReassignGoal, RetryPath };

struct HollowMoveProgress {
    float no_progress_seconds = 0.0f;
    float body_hold_seconds = 0.0f;
};

// Track a movement result without letting the generic stuck timeout preempt the longer,
// body-specific goal-reassignment timeout. `can_reassign_goal` is true only while a chase/approach
// ring slot is active; when false, an agent waits on the same valid path for the body to move.
HollowMoveRecovery updateHollowMoveProgress(NavMoveResult result, int32_t blocker, float moved, float dt,
                                            bool can_reassign_goal, HollowMoveProgress* progress);

}  // namespace ds::gameplay
