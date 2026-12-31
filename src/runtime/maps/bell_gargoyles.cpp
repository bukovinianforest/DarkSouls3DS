#include "burg_module.h"
#include "scripted_map.h"
#include "runtime/boss_fall.h"
#include "runtime/game_runtime.h"
#include "gameplay/boss/bell_gargoyle_fog_source.h"
#include "gameplay/props/breakable_source_tables.h"
#include "gameplay/progression/persistent_reward.h"
#include "runtime/actor_integration.h"
#include "runtime/gargoyle_integration.h"
#include "gameplay/boss/boss_music.h"
#include <cstdio>
#include <malloc.h>

// Bell Gargoyles on the Parish roof (m10_01, KB gameplay semantics 23). Both Gargoyles are
// source-only BossActors driven by the shared boss FSM and the original 535000 battle Lua;
// BellGargoyleEncounter owns the EMEVD chain; the fire breath (Bullet 53500/53501) runs in
// updateGargoylesAfter; the tail cut (EMEVD 11015397: clip 8000, c5352, lot 53520000) in
// cutGargoyleTail/updateGargoyleTail/settleGargoyleTailLot; the death lots (EMEVD 11010750) and lot 9020
// (common event 970 slot 3) in rollGargoyleDeathLot/settleGargoyleLots; cutscene 100110 at the swap. The BGM 1013800 (EMEVD 11015394/11015395) is
// the Burg music's second track and the roof wind 1013801 is gated at flag 3 (GameRuntime, end of this file).
namespace ds::runtime {
using namespace ds::app;
namespace gs = gameplay::bell_gargoyle_source;
namespace {
constexpr uint32_t kSwapScene=100110;   // the statues wake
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
bool breathDummy(const Actors& a, const Actors::BellGargoyle& g, uint32_t ref, Vec3* out) {
    const auto& cd = a.models[a.gargoyle_model].data;
    const PoseSource pose{&a.anim, g.boss.animation(), nullptr};
    for (unsigned d = 0; d < cd.dummy_count; ++d)
        if (cd.dummies[d].ref_id == int(ref)) return dummyWorldPosition(cd, d, pose, g.boss.worldMatrix(), out);
    return false;
}
void endBreathSwing(Actors& a, Actors::BellGargoyle& g) {
    if (g.breath_swing >= 0) a.combat.endSwing(g.breath_swing);
    g.breath_swing = -1; g.breath_swing_age = 0; g.breath_open = false;
}
// Fire breath, kBreath (c5350 TAE type 2 on dummy 20 -> Bullet 53500/53501). The window of the clip
// goes to the bullets on every frame the clip plays (ruling R7: GargoyleBreath bounds the spawns to
// [start,end) itself); outside a breath clip it gets null and the live bullets fly on. The swing
// begins at the window start and restarts every hit_record s while the window is open (spec reading
// of "shared hit list + 1.5 s record"); after a player hit the bullets do not sweep the CombatWorld
// until the hit record has passed (GargoyleBreath::hitAllowed on breath_clock, noted in applyHits).
// Every live bullet segment also sweeps the breakable props with its AtkParam_Npc atkObj (100).
void updateBreath(Actors& a, Actors::BellGargoyle& g, float dt) {
    if (!g.bound || !g.boss.active() || !(dt > 0)) return;
    g.breath_clock += dt;
    const auto clip = g.boss.clipState();
    const gs::BreathWindow* w = nullptr;
    if (g.controller.active() && !g.dead && a.world.visible(g.boss.handle()))
        for (const auto& b : gs::kBreath)
            if (b.clip == clip.anim_id) w = &b;
    Vec3 mouth;
    if (w && !breathDummy(a, g, w->dummy, &mouth)) w = nullptr;
    g.breath.update(w, clip.time, mouth, g.boss.yaw(), dt);
    if (w) g.breath_window = w;
    const bool open = w && clip.time >= w->start && clip.time < w->end;
    if (open && g.breath_owner >= 0) {
        g.breath_swing_age += dt;
        if (!g.breath_open || g.breath_swing < 0 || g.breath_swing_age >= w->hit_record) {
            a.combat.setPosition(g.breath_owner, mouth);
            g.breath_swing = a.combat.beginSwing(g.breath_owner);  // ends the previous swing
            g.breath_swing_age = 0;
        }
    }
    g.breath_open = open;
    if (!g.breath.count()) {
        if (!open) endBreathSwing(a, g);
        return;
    }
    const bool contact = g.breath_swing >= 0 && g.breath.hitAllowed(g.breath_clock);
    const uint8_t atk_obj = g.breath_window ? gameplay::breakable_source::atkObjNpc(g.breath_window->attack.id) : 0;
    for (int i = 0; i < gameplay::GargoyleBreath::kBullets; ++i) {
        Vec3 from, to; float radius;
        if (!g.breath.segment(i, &from, &to, &radius)) continue;
        // One swept sphere per bullet and frame: the segment itself is the blade (one pose).
        if (contact) a.combat.sweep(g.breath_swing, from, to, from, to, radius, 1);
        if (a.breakables && atk_obj)
            a.breakables->sweepCapsule(from, from, to, to, radius, atk_obj, BreakSource::NpcAttack);
    }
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

void BurgModule::stopGargoyleBreath(GameRuntime& rt) {
    auto& a = session(rt).actors;
    for (auto& g : a.gargoyles) {
        endBreathSwing(a, g);
        if (g.breath_owner >= 0) a.combat.remove(g.breath_owner);
        g.breath_owner = -1; g.breath.reset(); g.breath_window = nullptr;
    }
}

void BurgModule::initializeGargoyles(GameRuntime& rt) {
    auto& a = session(rt).actors;
    // Ruling R14: common event 970 slot 3 (lot 9020) is ContinueOnRest and ends on flag 3 at a load: a running wait
    // is dropped only here (map load), never by actorsReset (death, rest).
    a.gargoyle_lot_timer = -1;
    a.gargoyle_lot_logged = 0;
    stopGargoyleBreath(rt);
    // c5352's resident bytes (Task 10 size gate, ruling R3): the file, i.e. its core and keys on the normal
    // heap and its mesh in linear memory; its texture is c5350's. The roof claim carries them as a fixed
    // term while the tail can still be cut; without the file there is no tail model (the cut still runs).
    a.gargoyle_tail_bytes = 0;
    a.gargoyle_tail_awake = a.gargoyle_tail_failed = a.gargoyle_tail_wait_instance = false;
    if (a.gargoyle_model >= 0) {
        char path[256];
        std::snprintf(path, sizeof(path), "%s/chars/c5352/c5352.dsa", session(rt).map_dir);
        if (FILE* f = std::fopen(path, "rb")) {
            if (!std::fseek(f, 0, SEEK_END)) {
                const long n = std::ftell(f);
                if (n > 0 && n < long(1u << 24)) a.gargoyle_tail_bytes = uint32_t(n);
            }
            std::fclose(f);
        }
        logf("Bell Gargoyle tail c5352 %s: roof claim term %lu B", a.gargoyle_tail_bytes ? "available" : "missing",
             (unsigned long)a.gargoyle_tail_bytes);
    }
    // Keep c5352's world instance free of the residency roster while the tail can still be cut (ruling R9:
    // the slot added to kMaxWorldInstances is the tail's; memberSlotFree counts it as kept).
    const auto& progression = persistentSession(rt).progression;
    a.gargoyle_tail_reserve = a.gargoyle_tail_bytes && !progression.flag(gs::kTailCut) && !progression.flag(gs::kDefeated);
    for (unsigned i = 0; i < 2; ++i) {
        auto& g = a.gargoyles[i];
        g.bound = false;
        if (!g.boss.active()) continue;
        gameplay::SourceBossProfile p;
        p.hp = gameplay::sourceNpcVariant(kEntities[i])->hp; p.turn_rate = gs::kTurnRate; p.point_body_radius = gs::kRadius;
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
        // Breath owner as hellkite_fire_owner: a tiny disabled team-2 body (never hit) whose swings
        // reach the player and NPCs; without a slot the breath still flies and breaks props.
        if (a.combat.initialized()) {
            g.breath_owner = a.combat.add(CombatantDesc{.01f, .02f, 2}, {});
            if (g.breath_owner >= 0) a.combat.setEnabled(g.breath_owner, false);
        }
        bool dummy = false;  // the model has the bullet dummy (its pose is sampled only from the first frame)
        const auto& cd = a.models[a.gargoyle_model].data;
        for (unsigned d = 0; d < cd.dummy_count && !dummy; ++d) dummy = cd.dummies[d].ref_id == int(gs::kBreath[0].dummy);
        if (g.breath_owner < 0 || !dummy)
            logf("Bell Gargoyle %lu breath degraded: combat owner=%d dummy%lu=%u", (unsigned long)kEntities[i],
                 g.breath_owner, (unsigned long)gs::kBreath[0].dummy, unsigned(dummy));
        logf("Bell Gargoyle original provider bound: entity=%lu goal=%lu think=%lu", (unsigned long)kEntities[i],
             (unsigned long)gs::kGoal, (unsigned long)kThinks[i]);
    }
    resetGargoyles(rt);
}

void BurgModule::resetGargoyles(GameRuntime& rt) {
    auto& a = session(rt).actors;
    const auto& p = persistentSession(rt).progression;
    // A pending death lot is runtime state (ruling R8): a reload or actorsReset drops it while its roll flag stays.
    // The 9020 wait (common event 970, ContinueOnRest) is not touched here: initializeGargoyles drops it at a load.
    a.gargoyle_lot_retry = 0;
    a.gargoyle_pending_lot[0] = a.gargoyle_pending_lot[1] = 0;
    a.gargoyle_lot_logged &= uint8_t(~3u);
    a.gargoyle_tail_cut_deferred = false;
    // Ruling R12: map load, death and rest start a life that has not walked through the entry fog.
    a.gargoyle_walked_this_life = false;
    if (a.gargoyle_model < 0) return;
    const bool defeated = p.flag(gs::kDefeated), swapped = p.flag(gs::kSwap);
    a.gargoyle_encounter.reset();
    const float* homes[2] = {gs::kFirstHome, gs::kSecondHome};
    const float yaws[2] = {gs::kFirstYaw, gs::kSecondYaw};
    for (unsigned i = 0; i < 2; ++i) {
        auto& g = a.gargoyles[i];
        g.health.reset(); g.hit = g.blocked = g.dead = false; g.wall_normal = {}; g.command = {};
        endBreathSwing(a, g); g.breath.reset(); g.breath_window = nullptr; g.breath_hits = g.breath_attack = 0;
        // EMEVD 11015397 re-applies the cut state on every load with its flag (no clip, tail or award).
        g.tail.reset(i == 0 && p.flag(gs::kTailCut)); g.cut_reaction = g.tail_place = false;
        if (!g.boss.active()) continue;
        g.boss.stopAttacks(); g.boss.setAttacksEnabled(false); g.boss.setHittable(false);
        if (i == 1) applyGargoyleSecondMask(a);
        else if (g.tail.cut()) applyGargoyleTailMask(a);
        else {
            a.world.setDisplayMask(g.boss.handle(), gargoyleDisplayMask(a, 0));
            g.boss.setBodyPartMask(UINT64_MAX);
        }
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
    if (a.gargoyle_tail) a.world.setVisible(a.gargoyle_tail, false);
    a.gargoyle_tail_reward_revision = UINT32_MAX;
    if (a.gargoyle_statue.active()) {
        a.world.setVisible(a.gargoyle_statue.handle(), !defeated && !swapped);
        a.gargoyle_statue.setPlacement(point(gs::kStatueHome), gs::kStatueYaw);
        a.gargoyle_statue.playClip(gs::kStandbyClip, true, 0);
    }
    logf("Bell Gargoyle reset defeated=%u swapped=%u walked=%u battle=%u tail_cut=%u hp=%.0f/%.0f linear=%lu heap=%lu",
         unsigned(defeated), unsigned(swapped), unsigned(p.flag(gs::kFogWalked)), unsigned(p.flag(gs::kBattle)),
         unsigned(p.flag(gs::kTailCut)), a.gargoyles[0].controller.hp(), a.gargoyles[1].controller.hp(), (unsigned long)linearSpaceFree(),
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
        logf("Bell Gargoyle swap event=11010000 region=%lu: statue 1010802 off, 1010800 on",(unsigned long)gs::kSwapRegion);
        tell(kSwapScene);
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
    // c5352 residency and the lot settle run every Burg frame from beforeNpcUpdate (after this update), so
    // they keep working after the victory and when c5350 is absent.
    if (first.tail.cutPending()) cutGargoyleTail(rt);
    // The sealed arena (owner decision 2026-12-11, rulings R10 and R12; actor_residency.h): the residency units
    // sleep while the living player fights behind the entry fog wall. By fight state, not by position: fog walked
    // (11015390), battle (11015393) and the first AI (11015392, RestartOnRest: cleared by death, rest and load), the
    // entry wall 1011990 bound, flag 3 off (its walls stand until 11010001), and (R12) the walk through the entry
    // fog in this life (gargoyle_walked_this_life, runtime only): the persistent flags survive a death and region
    // 1012990 also covers the fog anchor in front of the wall, where the first AI re-fires as in the source.
    // Leaving 1012990 on the roof does not unseal. Cleared each Burg update first (beforeNpcUpdate), so victory,
    // death and a load end it at the next residency update.
    a.residency.sealed = in.player_alive && a.gargoyle_walked_this_life && progression.flag(gs::kFogWalked) &&
                         progression.flag(gs::kBattle) && a.gargoyle_encounter.firstAi() &&
                         map.gargoyle_barriers.part(gs::kEntryFog) >= 0 && !progression.flag(gs::kDefeated);
    if (out.victory) {
        synchronizeGargoyleFog(rt);
        if (map_) map_->dismissHelpers();
        logf("Bell Gargoyle victory event=11010001 GameArea=%lu souls=%lu total=%lu", (unsigned long)gs::kGameArea,
             (unsigned long)gs::kSouls, (unsigned long)progression.souls());
        if (uiReady(rt)) dualScreen(rt).postMessage("VICTORY ACHIEVED", 5);
        // Common event 970 slot 3: Wait 5.0 s after flag 3, then AwardItemLot 9020 (settleGargoyleLots).
        a.gargoyle_lot_timer = 0;
        a.gargoyle_lot_logged &= uint8_t(~4u);
    }
    for (unsigned i = 0; i < 2; ++i) {
        auto& g = a.gargoyles[i];
        g.dt = dt;
        if (!g.controller.active() || !a.world.visible(g.boss.handle())) continue;
        if (g.cut_reaction) {
            // ForceAnimation(1010800, 8000) holds the battle until the clip ends; then ReplanAI. A death
            // meanwhile ends the hold at once and the FSM plays it.
            const auto cut = g.boss.clipState();
            if (g.controller.hp() > 0 && cut.anim_id == gs::kCutClip && !cut.finished) continue;
            g.cut_reaction = false;
            if (g.controller.hp() > 0) { g.ai.replan(); g.controller.replanSource(); }
            logf("Bell Gargoyle %lu tail reaction %lu ended time=%.3f hp=%.2f", (unsigned long)kEntities[i],
                 (unsigned long)gs::kCutClip, cut.time, g.controller.hp());
        }
        const auto clip = g.boss.clipState();
        const Foe foe = foeOf(&a, g.quarrel.foe, player, playerUsingItem(rt));  // the player, or a white phantom
        gameplay::AsylumDemonInput c;
        c.dt = dt; c.boss_feet = g.boss.feet(); c.boss_yaw = g.boss.yaw(); c.player_feet = foe.feet;
        c.player_alive = in.player_alive && foe.alive; c.player_in_arena = in.in_arena;
        c.clip_id = clip.anim_id; c.clip_time = clip.time; c.clip_finished = clip.finished;
        c.health_ratio = g.controller.hp() / g.controller.maxHp();
        c.target_distance_known =
            sourceAttackDistance(foe.feet - c.boss_feet, gs::kRadius, foe.radius, c.target_distance);
        const Vec3 gap = foe.feet - c.boss_feet;
        c.target_distance_xz =
            std::fmax(0.f, std::sqrt(gap.x * gap.x + gap.z * gap.z) - gs::kRadius - foe.radius);
        c.source_combo = clip.clip >= 0 && sourceActionFlag(*g.boss.data(), unsigned(clip.clip), clip.time, 23);
        c.attack_hit = g.hit; g.hit = false; c.movement_blocked = g.blocked;
        c.backstep_available = g.boss.hasClip(701); c.step_clips = stepClips(g.boss);
        c.run_available = g.boss.hasClip(500);
        c.player_attacking = foe.id == kPlayerHome ? a.attack.swing >= 0 : foe.attacking; c.player_attack_serial = foe.serial;
        c.player_using_item = foe.using_item;
        // 535000_battle reads GetPartsDmg(PARTS_IDX_TAIL = 0): broken after 1010800's tail cut
        // (EMEVD 11015397); 1010801 has no NPC part and reads it intact.
        c.known_parts = 1; c.broken_parts = gargoyleBrokenParts(g);
        g.ai.advance(dt);
        g.command = g.controller.update(c);
        auto& cmd = g.command;
        Vec3 destination;
        if (g.controller.sourceMovementTarget(foe.feet, &destination)) {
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
            rollGargoyleDeathLot(rt, i);
        }
        if (g.ai.error() && !g.error) {
            g.error = true;
            logf("Bell Gargoyle %lu unsupported source action: %s", (unsigned long)kEntities[i], g.ai.error());
        }
    }
}

void BurgModule::updateGargoylesAfter(GameRuntime& rt, float dt) {
    auto& map = session(rt);
    auto& a = map.actors;
    auto& player = playerCharacter(rt);
    if (a.gargoyle_model < 0) return;
    UprightBody body{player.position(), player.settings().radius, player.settings().height};
    for (unsigned i = 0; i < 2; ++i) {
        auto& g = a.gargoyles[i];
        if (g.dead && g.boss.active() && g.boss.falling()) a.world.setVisible(g.boss.handle(), false); // it died in the air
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
        move.keep_to_floor = bossWalks(clip.anim_id);
        const Vec3 before = g.boss.feet();
        const auto result = g.boss.update(map.col_query.valid() ? &map.col_query : nullptr, CollisionFilter(), move);
        g.blocked = result.move.blocked;
        g.wall_normal = result.move.wall_normal;
        // The surfaces beside the roof (h7002B1, filter 15) kill; both have fallDamageDump 100.
        if (g.controller.hp() > 0 && bossFallLoss(map.fall_triggers, g.boss, result, before, dsf::kEncounterNoFall) >= 1 &&
            applyPlayerDamageToAsylumDemon(g.controller, g.boss, g.controller.hp())) {
            g.cut_reaction = false;
            logf("Bell Gargoyle %lu fell off the roof at (%.2f %.2f %.2f)", (unsigned long)kEntities[i], g.boss.feet().x,
                 g.boss.feet().y, g.boss.feet().z);
        }
    }
    // MoveAndCopyDrawParent(1010810, dummy 130 of 1010800) + ForceAnimation(1010810, 8100), on this frame's
    // pose of clip 8000. The TAE 193 fade (1.5 s to kTailHide) is not ported: no per-actor opacity, so the
    // tail is drawn whole and hidden at kTailHide.
    auto& first = a.gargoyles[0];
    if (first.tail_place) {
        first.tail_place = false;
        Vec3 anchor;
        const bool placed = a.gargoyle_tail && a.gargoyle_tail_model >= 0 && breathDummy(a, first, gs::kTailDummy, &anchor);
        const int motion = placed ? animationIndex(a.models[a.gargoyle_tail_model].data, gs::kTailClip) : -1;
        if (placed) {
            CharTransform t;
            t.position = anchor;
            quatFromYaw(first.boss.yaw(), t.rotation);
            a.world.setTransform(a.gargoyle_tail, t);
            AnimPlayParams play;
            play.loop = AnimLoop::Once;
            play.fade = 0;
            if (motion >= 0) a.anim.play(a.world.animation(a.gargoyle_tail), motion, play);
            a.world.setVisible(a.gargoyle_tail, true);
        }
        logf("Bell Gargoyle tail c5352 placed=%u dummy%lu clip%lu=%d at (%.3f %.3f %.3f)", unsigned(placed),
             (unsigned long)gs::kTailDummy, (unsigned long)gs::kTailClip, motion, anchor.x, anchor.y, anchor.z);
    }
    if (a.gargoyle_tail && a.world.visible(a.gargoyle_tail)) {
        const auto h = a.world.animation(a.gargoyle_tail);
        // 1e-4 s: the clip clock sums dt per frame, 115 frames of 1/30 s land a hair under 3.8333 s.
        if (a.anim.time(h) + 1e-4f >= gs::kTailHide || a.anim.finished(h)) {
            a.world.setVisible(a.gargoyle_tail, false);
            logf("Bell Gargoyle tail c5352 hidden at clip time %.3f", a.anim.time(h));
        }
    }
    for (auto& g : a.gargoyles) updateBreath(a, g, dt);
}

void BurgModule::cutGargoyleTail(GameRuntime& rt) {
    auto& a = session(rt).actors;
    auto& p = persistentSession(rt).progression;
    auto& g = a.gargoyles[0];
    // EMEVD 11015397: the break counts only while 1010800 lives (the event returns on health ratio <= 0).
    if (g.dead || !(g.controller.hp() > 0) || !g.controller.active() || !g.bound) return;
    if (!p.setFlag(gs::kTailCut)) {
        // Retried every frame while the cut is pending: one line per deferral, not one per frame.
        if (!a.gargoyle_tail_cut_deferred)
            logf("Bell Gargoyle tail cut deferred: flag %lu capacity", (unsigned long)gs::kTailCut);
        a.gargoyle_tail_cut_deferred = true;
        return;
    }
    a.gargoyle_tail_cut_deferred = false;
    g.tail.finish();
    applyGargoyleTailMask(a);
    g.boss.stopAttacks();
    g.boss.setAttacksEnabled(false);
    // The hold skips the controller until 8000 ends: drop the pre-cut command so its turn does not keep
    // rotating the gargoyle through the clip (ForceAnimation plays the clip as authored).
    g.command = {};
    g.cut_reaction = g.boss.playClip(gs::kCutClip, false, 0);
    g.tail_place = a.gargoyle_tail_model >= 0;
    a.gargoyle_tail_reward_revision = UINT32_MAX;  // AwardItemLot in the same frame (settleGargoyleTailLot)
    logf("Bell Gargoyle tail cut event=%lu clip%lu=%u c5352=%d display=%08lx hp=%.2f", (unsigned long)gs::kTailCut,
         (unsigned long)gs::kCutClip, unsigned(g.cut_reaction), a.gargoyle_tail_model,
         (unsigned long)a.world.displayMask(g.boss.handle()), g.controller.hp());
    saveProgression(rt, false);
}

void BurgModule::settleGargoyleTailLot(GameRuntime& rt) {
    auto& a = session(rt).actors;
    auto& p = persistentSession(rt).progression;
    // Every Burg frame, whether or not c5350 is loaded or alive (a reload after the victory skips it), as
    // Hellkite's tail lot. AwardItemLot 53520000 (weapon 705000, receipt 51010970) belongs to the event flag: settled when the
    // progression changes, so a full inventory keeps the entitlement and retries (as Hellkite's tail lot).
    // The event's player-type check (Human or Hollow) always holds in this single-player port.
    if (a.gargoyle_tail_reward_revision != p.revision()) {
        const auto result = gameplay::settleEventLot(p, gs::kTailCut, gs::kTailLot);
        a.gargoyle_tail_reward_revision = p.revision();
        if (result == gameplay::ProgressionState::LotResult::Awarded) {
            if (uiReady(rt)) dualScreen(rt).postItemNotice({ds::ui::ItemSpace::Weapon, 705000}, 1, 4);
            logf("Bell Gargoyle tail lot=%lu weapon=705000 receipt=51010970 awarded once", (unsigned long)gs::kTailLot);
            saveProgression(rt, false);
        } else if (result == gameplay::ProgressionState::LotResult::Capacity) {
            logf("Bell Gargoyle tail lot=%lu pending: inventory/flag capacity; event %lu retained", (unsigned long)gs::kTailLot,
                 (unsigned long)gs::kTailCut);
        }
    }
}

// Item notice of a gargoyle lot from its inventory key (ItemKind + 1 in the top bits, goods raw).
void BurgModule::noticeGargoyleItem(GameRuntime& rt, uint32_t key, uint32_t count) {
    session(rt).actors.gargoyle_lot_notice = key;
    if (!uiReady(rt)) return;
    const uint32_t kind = key >> 28;
    const ds::ui::ItemSpace space = kind == 1 ? ds::ui::ItemSpace::Weapon : kind == 2 ? ds::ui::ItemSpace::Armor :
                                    kind == 3 ? ds::ui::ItemSpace::Ring : ds::ui::ItemSpace::Goods;
    dualScreen(rt).postItemNotice({space, key & 0x0FFFFFFFu}, count, 4);
}

// EMEVD 11010750 slot i (ContinueOnRest; its event flag 11010750/11010751 ends it for good): AwardItemLotToHostOnly
// 53500000 (1010800) / 53500100 (1010801) when the gargoyle dies with flag 3 off. Port timing: the roll runs at
// cmd.victory, the end of death clip 2200; HYPOTHESIS: IfCharacterDeathState(is_dead) already holds from HP 0, about
// 4 s earlier (a reload inside the clip respawns the gargoyle and the roll comes with the next death). The roll flag
// is set at the first roll attempt, not at the award. A full inventory (Capacity) keeps the lot in
// gargoyle_pending_lot, retried each second: awardWeightedLot keeps loot_rng on Capacity, so the retry draws the same
// values (unless another roll spent the RNG meanwhile) and is not a new roll. The pending lot is runtime state only
// (ruling R8): a reload or actorsReset loses it while the roll flag stays. Its capacity line is logged once per entry. The event's player-type check (Human or
// Hollow) always holds in this single-player port.
void BurgModule::rollGargoyleDeathLot(GameRuntime& rt, unsigned i) {
    auto& a = session(rt).actors;
    const auto& p = persistentSession(rt).progression;
    if (p.flag(gs::kDeathRolled[i])) {
        logf("Bell Gargoyle %lu death lot=%lu not rolled: flag %lu set", (unsigned long)kEntities[i],
             (unsigned long)gs::kDeathLot[i], (unsigned long)gs::kDeathRolled[i]);
        return;
    }
    a.gargoyle_pending_lot[i] = gs::kDeathLot[i];
    a.gargoyle_lot_logged &= uint8_t(~(1u << i));
    settleGargoyleDeathLot(rt, i);
}

void BurgModule::settleGargoyleDeathLot(GameRuntime& rt, unsigned i) {
    auto& a = session(rt).actors;
    auto& p = persistentSession(rt).progression;
    const uint32_t lot = a.gargoyle_pending_lot[i];
    if (!lot) return;
    // Retried each second while pending: one capacity line per pending entry (gargoyle_lot_logged bit i).
    const uint8_t logged = uint8_t(1u << i);
    if (!p.flag(gs::kDeathRolled[i]) && !p.setFlag(gs::kDeathRolled[i])) {
        a.gargoyle_lot_retry = 1.0f;
        if (!(a.gargoyle_lot_logged & logged))
            logf("Bell Gargoyle death lot=%lu deferred: flag %lu capacity; retried each second", (unsigned long)lot,
                 (unsigned long)gs::kDeathRolled[i]);
        a.gargoyle_lot_logged |= logged;
        return;
    }
    uint32_t item = 0;
    const auto result = p.awardWeightedLot(lot, &item);
    using LotResult = gameplay::ProgressionState::LotResult;
    if (result == LotResult::Capacity) {
        a.gargoyle_lot_retry = 1.0f;
        if (!(a.gargoyle_lot_logged & logged))
            logf("Bell Gargoyle death lot=%lu pending: inventory capacity; retried each second without a new roll", (unsigned long)lot);
        a.gargoyle_lot_logged |= logged;
    } else {
        a.gargoyle_lot_logged &= uint8_t(~logged);
        a.gargoyle_pending_lot[i] = 0;
        if (result == LotResult::Awarded) noticeGargoyleItem(rt, item, 1);
        logf("Bell Gargoyle death lot=%lu flag=%lu result=%u item=%08lx rng=%08lx", (unsigned long)lot,
             (unsigned long)gs::kDeathRolled[i], unsigned(result), (unsigned long)item, (unsigned long)p.snapshot().loot_rng);
    }
    saveProgression(rt, false);
}

void BurgModule::settleGargoyleLots(GameRuntime& rt, float dt) {
    auto& a = session(rt).actors;
    auto& p = persistentSession(rt).progression;
    if (a.gargoyle_pending_lot[0] || a.gargoyle_pending_lot[1]) {
        a.gargoyle_lot_retry -= dt;
        if (a.gargoyle_lot_retry <= 0)
            for (unsigned i = 0; i < 2; ++i) settleGargoyleDeathLot(rt, i);
    }
    if (a.gargoyle_lot_timer < 0 || !(dt > 0)) return;
    // Common event 970 slot 3 (flag 3, lot 9020 = goods 501): Wait 5.0 s, then AwardItemLotToHostOnly. It is
    // ContinueOnRest and ends on flag 3 at a load, so only the timer started at the victory in this map load awards it
    // (once), across a death or a rest meanwhile (ruling R14). 1e-4 s: the timer sums dt per frame (150 frames of
    // 1/30 s land a hair off 5 s).
    a.gargoyle_lot_timer += dt;
    if (a.gargoyle_lot_timer + 1e-4f < gs::kVictoryLotDelay) return;
    const auto result = p.awardLot(gs::kVictoryLot);
    if (result == gameplay::ProgressionState::LotResult::Capacity) {
        // The source has no full inventory (the bottomless box): keep the entitlement and retry each second.
        a.gargoyle_lot_timer = gs::kVictoryLotDelay - 1.0f;
        if (!(a.gargoyle_lot_logged & 4u))
            logf("Bell Gargoyle victory lot=%lu pending: inventory capacity; retried each second", (unsigned long)gs::kVictoryLot);
        a.gargoyle_lot_logged |= 4u;
        return;
    }
    a.gargoyle_lot_timer = -1;
    a.gargoyle_lot_logged &= uint8_t(~4u);
    if (result == gameplay::ProgressionState::LotResult::Awarded) {
        noticeGargoyleItem(rt, 501, 1);
        saveProgression(rt, false);
    }
    logf("Bell Gargoyle victory lot=%lu goods=501 result=%u after %.3f s", (unsigned long)gs::kVictoryLot, unsigned(result),
         gs::kVictoryLotDelay);
}

void BurgModule::updateGargoyleTail(GameRuntime& rt) {
    auto& map = session(rt);
    auto& a = map.actors;
    auto& p = persistentSession(rt).progression;
    auto& first = a.gargoyles[0];
    // c5352 residency (ruling R3): wanted near the roof (the gargoyle sound bank's wake/sleep ranges) while
    // the tail can still be cut; loaded only once the roof claim with its bytes is in force; freed when no
    // longer wanted and not shown, before its term leaves the claim. A refusal (no free world instance, the
    // registry, bones, file or memory) is one attempt per wake: no retry, no claim, one log line, until the
    // next wake; a full instance pool also ends when an instance is freed. Never load and free in a loop.
    const Vec3 centre(gs::kSoundCentre[0], gs::kSoundCentre[1], gs::kSoundCentre[2]);
    const float distance = length(playerCharacter(rt).position() - centre);
    if (!a.gargoyle_tail_awake && distance <= gs::kSoundWake) {
        a.gargoyle_tail_awake = true;
        a.gargoyle_tail_failed = a.gargoyle_tail_wait_instance = false;
    } else if (a.gargoyle_tail_awake && distance > gs::kSoundSleep) {
        a.gargoyle_tail_awake = false;
    }
    a.gargoyle_tail_reserve = a.gargoyle_tail_bytes && first.bound && !first.dead && first.controller.hp() > 0 &&
                              !p.flag(gs::kTailCut) && !p.flag(gs::kDefeated);
    const bool free_instance = a.world.count() < a.world.capacity();
    if (a.gargoyle_tail_failed && a.gargoyle_tail_wait_instance && free_instance)
        a.gargoyle_tail_failed = a.gargoyle_tail_wait_instance = false;  // two loads and a compare a frame
    const bool wanted = a.gargoyle_tail_bytes && a.gargoyle_tail_awake && first.bound && !first.dead &&
                        first.controller.hp() > 0 && !p.flag(gs::kTailCut) && !p.flag(gs::kDefeated);
    const bool shown = a.gargoyle_tail && (a.world.visible(a.gargoyle_tail) || first.tail_place);
    if (a.gargoyle_tail_model >= 0 && !wanted && !shown) freeGargoyleTail(&a, &renderer(rt));
    if (wanted && !a.gargoyle_tail_failed && a.gargoyle_tail_model < 0) {
        bool refused = false;
        if (!free_instance) {
            // Checked before the claim and before any read: the whole Burg roster awake can use every slot.
            refused = a.gargoyle_tail_wait_instance = true;
            logf("Bell Gargoyle tail c5352 not loaded: no free world instance (%lu/%lu); no claim until the next wake or a "
                 "freed instance", (unsigned long)a.world.count(), (unsigned long)a.world.capacity());
        } else if (residencyAwake(&a, a.gargoyle_model) && map.gargoyle_sounds.fixedClaimApplied() && loadGargoyleTail(&a, &renderer(rt), map.map_dir) < 0) {
            refused = true;  // loadGargoyleTail logged the reason
            a.gargoyle_tail_wait_instance = a.world.count() >= a.world.capacity();
        }
        if (refused) {
            a.gargoyle_tail_failed = true;
            ++a.gargoyle_tail_refusals;
        }
    }
    const bool held = a.gargoyle_tail_model >= 0;
    const bool claim = held || (wanted && !a.gargoyle_tail_failed);
    map.gargoyle_sounds.setFixedClaim(claim ? a.gargoyle_tail_bytes : 0, held);
}

// ---- Burg music (Taurus / Bell Gargoyles) and the Parish roof wind ----------------------------------------
namespace {
// EMEVD 11015394 (the gargoyle BGM on) holds from the first AI (11015392 in 1012990) until flag 3 (11015395).
bool gargoyleBattleMusic(const Actors& a, const gameplay::ProgressionState& p) {
    return a.gargoyle_encounter.firstAi() && !p.flag(gs::kDefeated);
}
} // namespace

bool GameRuntime::loadBurgMusic() {
    namespace bm = gameplay::burg_music;
    map_.music_track = bm::kNone;
    map_.music_switch_failed = false;
    char path[256];
    snprintf(path, sizeof(path), "%s/boss_music.dsb", map_.map_dir);
    LoadError error = loadAmbience(path, &map_.boss_music_data);
    if (error != LoadError::None) {
        logf("source music %s: %s (%s)", cfg.map, loadErrorString(error), path);
        return false;
    }
    snprintf(path, sizeof(path), "%s/gargoyle_music.dsb", map_.map_dir);
    error = loadAmbience(path, &map_.gargoyle_music_data);
    if (error != LoadError::None)
        logf("source music %s: Bell Gargoyle track unavailable (%s, %s); Taurus track only", cfg.map, loadErrorString(error), path);
    if (!openMusicTrack(map_.boss_music_data, bm::kTaurusSound)) {
        logf("source music %s: invalid source streams or DSP unavailable", cfg.map);
        return false;
    }
    map_.music_track = bm::kTaurus;
    logf("source music %s intro+loop ready, channels 22/23, source gain %.3f; gargoyle track %s", cfg.map,
         map_.boss_music_data.emitters[0].volume, map_.gargoyle_music_data.info ? "loaded" : "missing");
    return true;
}

void GameRuntime::selectBurgMusic() {
    namespace bm = gameplay::burg_music;
    const uint8_t current = map_.music_track;
    if (current == bm::kNone || map_.music_switch_failed || map_.boss_music.playing()) return;
    const uint8_t want = bm::wantedTrack(current, map_.actors.taurus_hud, gargoyleBattleMusic(map_.actors, persistent_.progression));
    if (want == current || (want == bm::kGargoyles && !map_.gargoyle_music_data.info)) return;
    const bool gargoyles = want == bm::kGargoyles;
    const AmbienceData& data = gargoyles ? map_.gargoyle_music_data : map_.boss_music_data;
    if (openMusicTrack(data, gargoyles ? bm::kGargoyleSound : bm::kTaurusSound)) {
        map_.music_track = want;
        logf("source music %s: track %s (sound %lu), source gain %.3f", cfg.map, gargoyles ? "Bell Gargoyles" : "Taurus Demon",
             (unsigned long)data.emitters[0].sound_id, data.emitters[0].volume);
        return;
    }
    // No retry in this map session; the previous track comes back if it can.
    map_.music_switch_failed = true;
    const bool restored = openMusicTrack(gargoyles ? map_.boss_music_data : map_.gargoyle_music_data,
                                         gargoyles ? bm::kTaurusSound : bm::kGargoyleSound);
    map_.music_track = restored ? current : bm::kNone;
    logf("source music %s: switch to %s failed (backend=%u service=%08lx); previous track %s", cfg.map,
         gargoyles ? "Bell Gargoyles" : "Taurus Demon", unsigned(map_.music_streamer.initError()),
         (unsigned long)map_.music_streamer.serviceError(), restored ? "restored" : "lost");
}

bool GameRuntime::burgMusicEncounter() const {
    return gameplay::burg_music::encounter(map_.music_track, map_.actors.taurus_hud,
                                           gargoyleBattleMusic(map_.actors, persistent_.progression));
}

void GameRuntime::bindRoofWind() {
    map_.roof_wind_emitter = -1;
    const int32_t e = findAmbientEmitter(map_.ambience, gs::kRoofWindSound, gs::kRoofWindName);
    if (e < 0 || uint32_t(e) >= kMaxAmbientEmitters) {
        logf("roof wind: MSB sound 1013801 %s among %lu ambience emitters; the roof wind is not gated",
             e == -2 ? "ambiguous" : e < 0 ? "not found" : "beyond the switchable emitters", (unsigned long)map_.ambience.emitter_count);
        return;
    }
    map_.roof_wind_emitter = e;
    gateRoofWind();
    logf("roof wind: emitter %ld (MSB sound 1013801) %s", (long)e, map_.amb.emitterEnabled(uint32_t(e)) ? "on (flag 3)" : "off until flag 3");
}

void GameRuntime::gateRoofWind() {
    if (map_.roof_wind_emitter < 0) return;
    const uint32_t e = uint32_t(map_.roof_wind_emitter);
    const bool on = persistent_.progression.flag(gs::kDefeated);
    if (map_.amb.emitterEnabled(e) != on) map_.amb.setEmitterEnabled(e, on);
}
} // namespace ds::runtime
