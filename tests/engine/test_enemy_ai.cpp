#include "gameplay/ai/hollow_ai.h"
#include "gameplay/combat/npc_attack.h"

#include <cmath>
#include <cstdio>

using namespace ds;
using namespace ds::gameplay;

namespace {
int checks = 0, failures = 0;
#define AICHECK(x) do { ++checks; if (!(x)) { ++failures; std::fprintf(stderr, "%s:%d: AI check failed: %s\n", __FILE__, __LINE__, #x); } } while (0)

HollowAiInput inputAt(float x, float z, bool los = true) {
    HollowAiInput in;
    in.feet = Vec3(0, 0, 0);
    in.home = in.feet;
    in.yaw = 0;
    in.player = Vec3(x, 0, z);
    in.line_of_sight = los;
    in.dt = 0.1f;
    return in;
}
}  // namespace

void runEnemyAiTests(int* out_checks, int* out_failures) {
    checks = failures = 0;
    HollowAiController ai;
    AICHECK(ai.init());
    ai.reset(Vec3(0, 0, 0));

    auto o = ai.update(inputAt(0, 10));
    AICHECK(o.state == HollowAiState::Idle && !o.target_visible);
    o = ai.update(inputAt(0, 8, false));
    AICHECK(o.state == HollowAiState::Idle);
    o = ai.update(inputAt(0, -4));
    AICHECK(o.state == HollowAiState::Idle && !o.target_visible);  // outside the forward half-plane
    o = ai.update(inputAt(0, 4));
    AICHECK(o.state == HollowAiState::Alert && o.target_visible && !o.move);
    o = ai.update(inputAt(0, 4));
    AICHECK(o.state == HollowAiState::Alert);
    o = ai.update(inputAt(0, 4));
    o = ai.update(inputAt(0, 4));
    AICHECK(o.state == HollowAiState::Chase && o.move && o.run);
    o = ai.update(inputAt(0, 3));
    AICHECK(o.state == HollowAiState::Approach && o.move && !o.run && !o.may_attack);
    o = ai.update(inputAt(0, 1.5f));
    AICHECK(o.state == HollowAiState::Approach && !o.move && o.may_attack);

    HollowAiInput attack = inputAt(0, 1.5f);
    attack.attack_active = true;
    o = ai.update(attack);
    AICHECK(o.state == HollowAiState::Attack);
    attack.attack_active = false;
    attack.recovering = true;
    o = ai.update(attack);
    AICHECK(o.state == HollowAiState::Recover && !o.may_attack);
    attack.recovering = false;
    o = ai.update(attack);
    AICHECK(o.state == HollowAiState::Chase);

    attack.staggered = true;
    o = ai.update(attack);
    AICHECK(o.state == HollowAiState::Stagger && !o.move && !o.may_attack);
    attack.staggered = false;
    o = ai.update(attack);
    AICHECK(o.state == HollowAiState::Chase);

    o = ai.update(inputAt(0, 4));  // last seen outside attack range
    AICHECK(o.state == HollowAiState::Chase);

    HollowAiInput lost = inputAt(0, 4, false);
    lost.dt = 1.0f;
    o = ai.update(lost);
    AICHECK(o.state == HollowAiState::Chase && o.destination.z == 4.0f);
    o = ai.update(lost);
    o = ai.update(lost);
    AICHECK(o.state == HollowAiState::ReturnHome && !o.move && o.destination.x == 0 && o.destination.z == 0);
    HollowAiInput home = lost;
    home.feet = Vec3(0.2f, 0, 0.2f);
    home.line_of_sight = false;
    o = ai.update(home);
    AICHECK(o.state == HollowAiState::Idle && !o.move);

    HollowAiInput dead = inputAt(0, 2);
    dead.dead = true;
    o = ai.update(dead);
    AICHECK(o.state == HollowAiState::Dead && !o.move && !o.may_attack);
    dead.dead = false;
    o = ai.update(dead);
    AICHECK(o.state == HollowAiState::Dead);  // dead is terminal until reset
    ai.reset(Vec3(1, 0, 1));
    o = ai.update(inputAt(0, 4));
    AICHECK(o.state == HollowAiState::Alert);

    HollowAiSettings bad;
    bad.field_of_view_degrees = 0;
    AICHECK(!ai.init(bad));

    // Per-entity controllers keep perception memory and FSM state independent.
    HollowAiController group[4], replay[4];
    HollowAiInput group_input[4] = {inputAt(0, 4), inputAt(0, 4, false), inputAt(0, 12), inputAt(0, 4)};
    group_input[3].dead = true;
    for (int i = 0; i < 4; i++) {
        AICHECK(group[i].init() && replay[i].init());
        group[i].reset(Vec3(float(i), 0, float(-i)));
        replay[i].reset(Vec3(float(i), 0, float(-i)));
    }
    // Four concurrent actors receive the same fixed input sequence twice. A delayed detection,
    // a never-visible target and a terminal death must remain local to their owning controller.
    for (int tick = 0; tick < 6; tick++) {
        group_input[0].player = Vec3(float(tick), 0, 4.0f - 0.2f * tick);
        if (tick == 2) group_input[2] = inputAt(0, 4);  // only entity slot 2 acquires the target now
        for (int i = 0; i < 4; i++) {
            const HollowAiOutput a = group[i].update(group_input[i]);
            const HollowAiOutput b = replay[i].update(group_input[i]);
            AICHECK(a.state == b.state && a.move == b.move && a.may_attack == b.may_attack);
        }
    }
    AICHECK(group[0].state() == HollowAiState::Chase);
    AICHECK(group[1].state() == HollowAiState::Idle && group[1].lastKnownPlayer().z == -1.0f);
    AICHECK(group[2].state() == HollowAiState::Chase);
    AICHECK(group[3].state() == HollowAiState::Dead);
    AICHECK(group[0].lastKnownPlayer().x == 4.0f && group[0].lastKnownPlayer().z == 3.2f);
    AICHECK(group[2].lastKnownPlayer().z == 4.0f);
    group[0].markDead();
    AICHECK(group[0].state() == HollowAiState::Dead && group[2].state() == HollowAiState::Chase);
    group[3].reset(Vec3(3, 0, -3));
    AICHECK(group[3].state() == HollowAiState::Idle && group[2].state() == HollowAiState::Chase);

    NpcAttackSettings settings;
    settings.attack_count = 1;
    settings.attack_seconds[0] = 0.5f;
    settings.reach = 2.0f;
    settings.leave_reach = 3.0f;
    settings.max_attackers = 3;
    settings.face_tolerance = 3.14f;
    settings.turn_rate = 20.0f;
    NpcAttackGroup attacks;
    AICHECK(attacks.init(4, settings));
    NpcState npcs[4];
    NpcCommand commands[4];
    for (auto& npc : npcs) npc.feet = Vec3(0, 0, 1);
    attacks.update(npcs, Vec3(0, 0, 0), true, 0.1f, commands);
    int starts = 0;
    for (const auto& command : commands) if (command.start >= 0) starts++;
    AICHECK(starts == 3 && attacks.attackers() == 3);
    // An enemy of a data-driven map: a nest that an event moved, height, and a target that goes behind a wall.
    for (int kind = 0; kind < 2; ++kind) {
        const bool original = kind != 0;
        HollowAiSettings rules;
        rules.detection_range = 30;
        if (original) {
            rules.as_original = true;
            rules.vertical_range = 30;
            rules.lose_target_seconds = 20;
        }
        HollowAiController c;
        AICHECK(c.init(rules));
        c.reset(Vec3(0, 0, 0));
        HollowAiInput in = inputAt(0, 60);
        in.home = Vec3(0, 0, kIdleFromNest - 0.5f);
        AICHECK(c.update(in).state == HollowAiState::Idle);
        in.home = Vec3(0, 0, kIdleFromNest + 0.5f);
        AICHECK(c.update(in).state == (original ? HollowAiState::ReturnHome : HollowAiState::Idle));
        AICHECK(c.update(in).move == original);

        c.reset(Vec3(0, 0, 0));
        in = inputAt(0, 12);
        in.player.y = -5;
        AICHECK(c.update(in).target_visible == original);
        in.player.y = 0;
        for (int i = 0; i < 8; ++i) c.update(in);
        AICHECK(c.state() == HollowAiState::Chase);
        in.line_of_sight = false;
        in.player.x = 9;
        for (int i = 0; i < 20; ++i) c.update(in);
        AICHECK(c.state() == HollowAiState::Chase && c.lastKnownPlayer().x == (original ? 9.0f : 0.0f));
        for (int i = 0; i < 20; ++i) c.update(in);
        AICHECK((c.state() == HollowAiState::Chase) == original);
        for (int i = 0; i < 170; ++i) c.update(in);
        AICHECK(c.state() != HollowAiState::Chase);
    }
    *out_checks += checks;
    *out_failures += failures;
}
