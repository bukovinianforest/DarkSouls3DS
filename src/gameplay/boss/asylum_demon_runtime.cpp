#include "asylum_demon_runtime.h"
#include "../combat/equipment_combat.h"

#include <cmath>

namespace ds::gameplay {

bool enterAsylumDemonEncounter(AsylumDemonController& controller, BossActor& boss, CharacterWorld& world) {
    if (!boss.active() || !controller.beginEntrance()) return false;
    world.setVisible(boss.handle(), true);
    boss.setAttacksEnabled(false);
    boss.setHittable(false);
    return boss.playClip(9060, false, 0.0f);
}

AsylumDemonCommand updateAsylumDemonBeforeAnimation(AsylumDemonController& controller, BossActor& boss,
                                                     const AsylumDemonInput& input, ProgressionState& progression,
                                                     bool* clip_started) {
    AsylumDemonCommand command = controller.update(input);
    if (command.interrupt!=AsylumBossInterrupt::None || command.stop_attacks) boss.stopAttacks();
    if (clip_started) *clip_started = !command.play_clip;
    boss.setAttacksEnabled(command.enable_attacks);
    boss.setHittable(command.enable_hittable);
    if (command.play_clip) {
        const bool started = boss.playClip(command.clip_id, command.loop, command.fade);
        if (clip_started) *clip_started = started;
    }
    if (command.victory) progression.setFlag(16, true);
    return command;
}

BossFrameResult updateAsylumDemonAfterAnimation(BossActor& boss, const CollisionQuery* collision,
                                                const BossMoveInput& move) {
    return boss.update(collision, CollisionFilter(), move);
}

AsylumDemonPlayerHit applyAsylumDemonAttackToPlayer(const BossActor& boss, CharacterController& player, int swing,
                                                     float damage_scale) {
    AsylumDemonPlayerHit out;
    const dsf::CharAttack* attack = boss.attackOfSwing(swing);
    if (!attack || !(damage_scale > 0.0f) || !std::isfinite(damage_scale)) return out;
    out.mapped = true;
    HitInfo hit=sourceNpcHit(attack->ref_id,boss.feet(),damage_scale,&player.combatSettings());
    out.incoming = hit.damage;
    if (!std::isfinite(out.incoming)) { out = AsylumDemonPlayerHit(); return out; }
    const float before = player.health();
    out.result = player.hit(hit);
    out.applied = std::fmax(0.0f, before - player.health());
    return out;
}

bool applyPlayerDamageToAsylumDemon(AsylumDemonController& controller, BossActor& boss, float damage) {
    const bool killed = controller.takeDamage(damage);
    if (!killed) return false;
    boss.stopAttacks();
    boss.setAttacksEnabled(false);
    boss.setHittable(false);
    boss.playClip(2200, false, 0.12f);
    return true;
}

bool resetAsylumDemonAfterPlayerDeath(AsylumDemonController& controller, BossActor& boss, CharacterWorld& world,
                                      const Vec3& home, float yaw, bool first_encounter_pending,
                                      const Vec3& standby) {
    if (!boss.active()) return false;
    boss.stopAttacks();
    if (first_encounter_pending) {
        controller.reset(false);
        if (!controller.enterEncounter() || !boss.setPlacement(standby, yaw)) return false;
        boss.playClip(9000, true, 0.0f);
        boss.setAttacksEnabled(false);
        boss.setHittable(false);
    } else {
        controller.resetAfterPlayerDeath();
        if (controller.state() != AsylumDemonState::Idle || !boss.setPlacement(home, yaw)) return false;
        boss.playClip(0, true, 0.2f);
        boss.setAttacksEnabled(true);
        boss.setHittable(true);
    }
    world.setVisible(boss.handle(), true);
    return true;
}

} // namespace ds::gameplay
