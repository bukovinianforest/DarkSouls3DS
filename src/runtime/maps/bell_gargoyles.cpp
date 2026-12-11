#include "burg_module.h"
#include "runtime/game_runtime.h"
#include "gameplay/boss/bell_gargoyle_fog_source.h"
#include <malloc.h>

// Bell Gargoyles on the Parish roof (m10_01, KB gameplay semantics 23). Both Gargoyles are
// source-only BossActors driven by the shared boss FSM and the original 535000 battle Lua;
// BellGargoyleEncounter owns the EMEVD chain. Not ported: cutscene 100110 (the statue is swapped
// for 1010800 instead), fire breath bullets 53500/53501, tail cut (c5352, Tail Axe), the
// per-Gargoyle lots, common event 970, BGM 1013800 and the bell (11010700).
namespace ds::runtime {
using namespace ds::app;
namespace gs = gameplay::bell_gargoyle_source;
namespace {
constexpr uint32_t kEntities[2] = {gs::kFirst, gs::kSecond};
constexpr uint32_t kThinks[2] = {535000, 535001}; // NpcThinkParam of each MSB part
constexpr uint32_t kIdleClip = 0, kDeathClip = 2200, kDeadPose = 2250;

bool gargoyleRegion(const Actors& a, uint32_t id, Vec3 p) {
    bool inside = false;
    return a.original_ai.data() && a.original_ai.data()->contains(id, p, inside) && inside;
}
Vec3 point(const float* p) { return Vec3(p[0], p[1], p[2]); }
// Bits of AsylumDemonInput::step_clips for the source SpinStep clips 702/703/711/712/713.
uint8_t stepClips(const BossActor& b) {
    const uint32_t ids[5] = {702, 703, 711, 712, 713};
    uint8_t mask = 0;
    for (unsigned i = 0; i < 5; ++i)
        if (b.hasClip(ids[i])) mask |= uint8_t(1u << i);
    return mask;
}
} // namespace

bool BurgModule::prepareGargoyleFog(GameRuntime& rt) {
    auto& map = session(rt);
    // A dataset converted before EVENT_BARRIERS listed o1403/o1404 has no such parts: the fight
    // still runs, without walls, and the log says so. Taurus walls stay mandatory.
    if (!map.gargoyle_barriers.bind(map.world, gs::kBarriers, 2)) {
        logf("Bell Gargoyle fog unavailable entity=%lu reason=%s; walls absent from this dataset",
             (unsigned long)map.gargoyle_barriers.errorEntity(), map.gargoyle_barriers.error());
        map.gargoyle_barriers.clear();
        return true;
    }
    if (!synchronizeGargoyleFog(rt)) return false;
    logf("Bell Gargoyle fog bindings entry=%d exit=%d enabled=%u",
         map.gargoyle_barriers.part(gs::kEntryFog), map.gargoyle_barriers.part(gs::kExitFog),
         unsigned(!persistentSession(rt).progression.flag(gs::kDefeated)));
    return true;
}
bool BurgModule::synchronizeGargoyleFog(GameRuntime& rt) {
    auto& barriers = session(rt).gargoyle_barriers;
    if (!barriers.count()) return true;
    // Both walls exist from map load (MSB) until EMEVD 11010001 disables them.
    if (!barriers.apply(!persistentSession(rt).progression.flag(gs::kDefeated))) {
        logf("Bell Gargoyle fog state rejected entity=%lu reason=%s", (unsigned long)barriers.errorEntity(),
             barriers.error());
        return false;
    }
    return true;
}

void BurgModule::initializeGargoyles(GameRuntime& rt) {
    auto& a = session(rt).actors;
    for (unsigned i = 0; i < 2; ++i) {
        auto& g = a.gargoyles[i];
        g.bound = false;
        if (!g.boss.active()) continue;
        gameplay::SourceBossProfile p;
        p.hp = gs::kHp; p.turn_rate = gs::kTurnRate; p.point_body_radius = gs::kRadius;
        // 1010800 is enabled after the swap with no standby animation; 1010801 waits in 7000
        // and joins with ForceAnimation 7001, which the FSM plays as its entrance.
        p.standby = i == 0 ? kIdleClip : gs::kStandbyClip;
        p.entrance = gs::kJoinClip; p.death = kDeathClip; p.dead_pose = kDeadPose; p.source_only = true;
        if (!g.controller.configureSource(p) ||
            !g.ai.attachSource(a.original_ai, g.controller, world_maps::name(world_maps::Burg), kEntities[i], gs::kGoal,
                               kThinks[i])) {
            logf("Bell Gargoyle original AI binding failed entity=%lu: %s; Gargoyle disabled", (unsigned long)kEntities[i],
                 a.original_ai.error());
            g.boss.setHittable(false); g.boss.setAttacksEnabled(false);
            continue;
        }
        g.ai.setAttackClips(3000, 3029);
        g.bound = true;
        logf("Bell Gargoyle original provider bound: entity=%lu goal=%lu think=%lu", (unsigned long)kEntities[i],
             (unsigned long)gs::kGoal, (unsigned long)kThinks[i]);
    }
    resetGargoyles(rt);
}

void BurgModule::resetGargoyles(GameRuntime& rt) {
    auto& a = session(rt).actors;
    const auto& p = persistentSession(rt).progression;
    if (a.gargoyle_model < 0) return;
    const bool defeated = p.flag(gs::kDefeated), swapped = p.flag(gs::kSwap);
    a.gargoyle_encounter.reset();
    const float* homes[2] = {gs::kFirstHome, gs::kSecondHome};
    const float yaws[2] = {gs::kFirstYaw, gs::kSecondYaw};
    for (unsigned i = 0; i < 2; ++i) {
        auto& g = a.gargoyles[i];
        g.health.reset(); g.hit = g.blocked = g.dead = false; g.wall_normal = {}; g.command = {};
        if (!g.boss.active()) continue;
        g.boss.stopAttacks(); g.boss.setAttacksEnabled(false); g.boss.setHittable(false);
        g.controller.reset(defeated);
        // EMEVD 11010000: 1010800 stays disabled until the swap.
        a.world.setVisible(g.boss.handle(), !defeated && (i == 1 || swapped));
        g.boss.setPlacement(point(homes[i]), yaws[i]);
        if (defeated || !g.bound) continue;
        g.controller.enterEncounter();
        if (i == 1 && !g.controller.setSourceHp(gs::kSecondStartHp))
            logf("Bell Gargoyle 1010801 SpEffect 5490 HP rejected");
        g.boss.playClip(i == 0 ? kIdleClip : gs::kStandbyClip, true, 0);
    }
    if (a.gargoyle_statue.active()) {
        a.world.setVisible(a.gargoyle_statue.handle(), !defeated && !swapped);
        a.gargoyle_statue.setPlacement(point(gs::kStatueHome), gs::kStatueYaw);
        a.gargoyle_statue.playClip(gs::kStandbyClip, true, 0);
    }
    logf("Bell Gargoyle reset defeated=%u swapped=%u walked=%u battle=%u hp=%.0f/%.0f linear=%lu heap=%lu",
         unsigned(defeated), unsigned(swapped), unsigned(p.flag(gs::kFogWalked)), unsigned(p.flag(gs::kBattle)),
         a.gargoyles[0].controller.hp(), a.gargoyles[1].controller.hp(), (unsigned long)linearSpaceFree(),
         (unsigned long)mallinfo().uordblks);
}

void BurgModule::updateGargoylesBefore(GameRuntime& rt, float dt) {
    auto& map = session(rt);
    auto& a = map.actors;
    auto& persistent = persistentSession(rt);
    auto& progression = persistent.progression;
    auto& player = playerCharacter(rt);
    if (a.gargoyle_model < 0 || !a.gargoyles[0].bound || !a.gargoyles[1].bound) return;
    if (progression.flag(gs::kDefeated) && !a.gargoyles[0].controller.active() && !a.gargoyles[1].controller.active())
        return;
    auto& first = a.gargoyles[0];
    auto& second = a.gargoyles[1];
    gameplay::BellGargoyleInput in;
    const Vec3 feet = player.position();
    in.player_alive = player.health() > 0;
    in.in_swap_region = gargoyleRegion(a, gs::kSwapRegion, feet);
    in.in_arena = gargoyleRegion(a, gs::kArena, feet);
    in.in_battle_region = gargoyleRegion(a, gs::kBattleRegion, feet);
    in.first_hp_ratio = first.controller.hp() / first.controller.maxHp();
    in.first_dead = first.dead; in.second_dead = second.dead;
    const auto join = second.boss.clipState();
    in.join_finished = join.anim_id == gs::kJoinClip && join.finished;
    const auto out = a.gargoyle_encounter.update(progression, in);
    if (out.swap) {
        if (a.gargoyle_statue.active()) a.world.setVisible(a.gargoyle_statue.handle(), false);
        a.world.setVisible(first.boss.handle(), true);
        logf("Bell Gargoyle swap event=11010000 region=%lu: statue 1010802 off, 1010800 on (cutscene 100110 not played)",
             (unsigned long)gs::kSwapRegion);
    }
    if (out.first_ai) {
        first.controller.resumeSourceEncounter();
        logf("Bell Gargoyle first AI event=11015392 region=%lu hp=%.0f", (unsigned long)gs::kArena, first.controller.hp());
    }
    if (out.start_join) {
        // ShortMove to 1012650 is the 1010801 placement; 7001 carries it down to the roof.
        second.boss.setPlacement(point(gs::kSecondHome), gs::kSecondYaw);
        const bool started = second.controller.beginEntrance() && second.boss.playClip(gs::kJoinClip, false, 0);
        logf("Bell Gargoyle second joins event=11015396 ratio=%.3f clip=%lu started=%u", in.first_hp_ratio,
             (unsigned long)gs::kJoinClip, unsigned(started));
    }
    if (out.second_ai) {
        const Vec3 f = second.boss.feet();
        logf("Bell Gargoyle second landed feet=(%.4f %.4f %.4f) source=(%.4f %.4f %.4f) hp=%.0f", f.x, f.y, f.z,
             gs::kSecondLanding[0], gs::kSecondLanding[1], gs::kSecondLanding[2], second.controller.hp());
    }
    if (out.victory) {
        synchronizeGargoyleFog(rt);
        logf("Bell Gargoyle victory event=11010001 GameArea=%lu souls=%lu total=%lu", (unsigned long)gs::kGameArea,
             (unsigned long)gs::kSouls, (unsigned long)progression.souls());
        if (uiReady(rt)) dualScreen(rt).postMessage("VICTORY ACHIEVED", 5);
    }
    for (unsigned i = 0; i < 2; ++i) {
        auto& g = a.gargoyles[i];
        g.dt = dt;
        if (!g.controller.active() || !a.world.visible(g.boss.handle())) continue;
        const auto clip = g.boss.clipState();
        gameplay::AsylumDemonInput c;
        c.dt = dt; c.boss_feet = g.boss.feet(); c.boss_yaw = g.boss.yaw(); c.player_feet = feet;
        c.player_alive = in.player_alive; c.player_in_arena = in.in_arena;
        c.clip_id = clip.anim_id; c.clip_time = clip.time; c.clip_finished = clip.finished;
        c.health_ratio = g.controller.hp() / g.controller.maxHp();
        c.target_distance_known =
            sourceAttackDistance(feet - c.boss_feet, gs::kRadius, player.settings().radius, c.target_distance);
        const Vec3 gap = feet - c.boss_feet;
        c.target_distance_xz =
            std::fmax(0.f, std::sqrt(gap.x * gap.x + gap.z * gap.z) - gs::kRadius - player.settings().radius);
        c.source_combo = clip.clip >= 0 && sourceActionFlag(*g.boss.data(), unsigned(clip.clip), clip.time, 23);
        c.attack_hit = g.hit; g.hit = false; c.movement_blocked = g.blocked;
        c.backstep_available = g.boss.hasClip(701); c.step_clips = stepClips(g.boss);
        c.run_available = g.boss.hasClip(500);
        c.player_attacking = a.attack.swing >= 0; c.player_attack_serial = a.attack.swing;
        c.player_using_item = playerUsingItem(rt);
        // 535000_battle reads GetPartsDmg(PARTS_IDX_TAIL = 0). The tail cut (reaction 8000, lot
        // 53520000) is not ported, so the tail stays known and intact (PARTS_DMG_NONE).
        c.known_parts = 1; c.broken_parts = 0;
        g.ai.advance(dt);
        g.command = g.controller.update(c);
        auto& cmd = g.command;
        Vec3 destination;
        if (g.controller.sourceMovementTarget(feet, &destination)) {
            // Slide along a wall contact at the source turn rate; collision stays authoritative.
            Vec3 heading = destination - c.boss_feet; heading.y = 0;
            const float into = dot(heading, g.wall_normal);
            if (g.blocked && into < 0) {
                heading = heading - g.wall_normal * into;
                if (dot(heading, heading) > 0) {
                    const float error = std::remainder(std::atan2(heading.x, heading.z) - c.boss_yaw, 6.283185307f);
                    cmd.turn = std::clamp(error, -gs::kTurnRate * dt, gs::kTurnRate * dt);
                }
            }
        }
        if (cmd.stop_attacks || cmd.interrupt != gameplay::AsylumBossInterrupt::None) g.boss.stopAttacks();
        g.boss.setAttacksEnabled(cmd.enable_attacks);
        g.boss.setHittable(cmd.enable_hittable);
        if (cmd.play_clip) {
            const bool ok = g.boss.playClip(cmd.clip_id, cmd.loop, cmd.fade);
            logf("Bell Gargoyle %lu animation from=%lu to=%lu started=%u state=%s goal=%lu hp=%.2f",
                 (unsigned long)kEntities[i], (unsigned long)clip.anim_id, (unsigned long)cmd.clip_id, unsigned(ok),
                 gameplay::asylumDemonStateName(g.controller.state()), (unsigned long)g.controller.sourceGoal(),
                 g.controller.hp());
        }
        if (cmd.victory) {
            // EMEVD 11010001 waits for both deaths; the transaction runs in the encounter.
            g.dead = true;
            logf("Bell Gargoyle %lu dead", (unsigned long)kEntities[i]);
        }
        if (g.ai.error() && !g.error) {
            g.error = true;
            logf("Bell Gargoyle %lu unsupported source action: %s", (unsigned long)kEntities[i], g.ai.error());
        }
    }
}

void BurgModule::updateGargoylesAfter(GameRuntime& rt) {
    auto& map = session(rt);
    auto& a = map.actors;
    auto& player = playerCharacter(rt);
    if (a.gargoyle_model < 0) return;
    UprightBody body{player.position(), player.settings().radius, player.settings().height};
    for (unsigned i = 0; i < 2; ++i) {
        auto& g = a.gargoyles[i];
        if (!g.bound || !g.controller.active() || !a.world.visible(g.boss.handle())) continue;
        const auto state = g.controller.state();
        const auto clip = g.boss.clipState();
        const bool waiting = state == gameplay::AsylumDemonState::Standby;
        const bool joining = state == gameplay::AsylumDemonState::Entrance;
        if (waiting) continue; // tower perch or roof idle: no root motion, no support test
        BossMoveInput move;
        move.ground_radius = gs::kRadius;
        move.clip_space_root = true;
        // Only 7001 carries a vertical root track (20.8 m down from the tower); aerial attacks
        // keep a ground root.
        move.follow_ground = !(joining || clip.anim_id == gs::kJoinClip);
        move.fall_on_unsupported = !joining;
        move.fall_dt = g.dt; move.gravity = player.settings().gravity;
        move.terminal_speed = player.settings().terminal_speed;
        move.bodies = &body; move.body_count = 1; move.turn = g.command.turn;
        if (g.boss.falling()) { move.root_motion = false; move.turn = 0; }
        const auto result = g.boss.update(map.col_query.valid() ? &map.col_query : nullptr, CollisionFilter(), move);
        g.blocked = result.move.blocked;
        g.wall_normal = result.move.wall_normal;
    }
}
} // namespace ds::runtime
