#pragma once

#include "asylum_demon_controller.h"
#include "../../engine/combat/boss_actor.h"
#include "../character/character_controller.h"
#include "../progression/progression_state.h"

namespace ds::gameplay {

struct AsylumDemonPlayerHit {
    bool mapped = false;
    HitResult result = HitResult::Ignored;
    float incoming = 0.0f;
    float applied = 0.0f;
};

// Shared application wiring. The caller retains frame ownership and must call the pre-animation
// phase before AnimationSystem::update/evaluate, then actor update after evaluate, then consume hits.
bool enterAsylumDemonEncounter(AsylumDemonController& controller, BossActor& boss, CharacterWorld& world);
AsylumDemonCommand updateAsylumDemonBeforeAnimation(AsylumDemonController& controller, BossActor& boss,
                                                     const AsylumDemonInput& input, ProgressionState& progression,
                                                     bool* clip_started = nullptr);
BossFrameResult updateAsylumDemonAfterAnimation(BossActor& boss, const CollisionQuery* collision,
                                                const BossMoveInput& move);
AsylumDemonPlayerHit applyAsylumDemonAttackToPlayer(const BossActor& boss, CharacterController& player, int swing,
                                                     float damage_scale);
bool applyPlayerDamageToAsylumDemon(AsylumDemonController& controller, BossActor& boss, float damage);
bool resetAsylumDemonAfterPlayerDeath(AsylumDemonController& controller, BossActor& boss, CharacterWorld& world,
                                      const Vec3& home, float yaw, bool first_encounter_pending,
                                      const Vec3& standby);

} // namespace ds::gameplay
