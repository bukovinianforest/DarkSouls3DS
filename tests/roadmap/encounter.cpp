// HOST integration gate. Inputs are scripted like tests/engine/test_boss.cpp.
// The boss uses its converted TAE windows. Player sweeps probe a posed body
// part directly, without claiming to simulate player animation or controls.
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include "engine/collision/collision_world.h"
#include "engine/combat/boss_actor.h"
#include "gameplay/boss/asylum_demon_runtime.h"
#include "gameplay/combat/equipment_combat.h"
#include "gameplay/progression/asylum_events.h"
#include "gameplay/progression/save_location.h"

namespace {
using namespace ds;
using namespace ds::gameplay;
constexpr float dt = 1.0f / 30;
constexpr unsigned demon = AsylumEventCoordinator::kBoss;
constexpr unsigned hero = 10000;
#define CHECK(c) do { if (!(c)) { std::fprintf(stderr, "line %d: %s\n", __LINE__, #c); return false; } } while (0)

struct Gate {
    AnimationSystem anim;
    CharacterWorld world;
    CombatWorld combat;
    BossActor boss;
    CharacterData model;
    CollisionData collision;
    CollisionWorld terrain;
    CollisionQuery query;
    EngineWorldCollision surface;
    CharacterController player;
    AsylumDemonController controller;
    ProgressionState state;
    AsylumEventCoordinator events;
    unsigned frame = 0, count = 0;
    ~Gate() {
        boss.release();
        world.shutdown();
        anim.shutdown();
        query.shutdown();
        terrain.shutdown();
        freeCollision(&collision);
        freeCharacter(&model);
    }

    void log(const char* kind, unsigned actor, unsigned target, float before, float after,
             int swing = -1, unsigned attack = 0, const char* reason = "", int part = -1) {
        if (++count > 128) return;
        const auto clip = boss.clipState();
        std::printf("{\"contract\":\"m3.encounter.v1\",\"id\":%u,\"event\":\"%s\",\"frame\":%u,"
                    "\"time_s\":%.6f,\"attacker\":%u,\"target\":%u,\"before\":%.6f,\"after\":%.6f,"
                    "\"boss_clip\":%u,\"clip_time_s\":%.6f,\"swing\":%d,\"attack\":%u,\"part\":%d,"
                    "\"rejection\":\"%s\"}\n", count, kind, frame, frame*dt, actor, target,
                    before, after, clip.anim_id, clip.time, swing, attack, part, reason);
    }

    void advance(bool grounded = true) {
        ++frame;
        anim.update(dt);
        anim.evaluate();
        BossMoveInput move;
        move.follow_ground = grounded;
        updateAsylumDemonAfterAnimation(boss, &query, move);
        AnimEvent sounds[32];
        while (anim.takeEvents(sounds, 32)) {}
    }

    bool transition(unsigned& pulses) {
        AsylumDemonInput in;
        in.dt = dt;
        in.boss_feet = boss.feet();
        in.boss_yaw = boss.yaw();
        in.player_feet = player.position();
        const auto clip = boss.clipState();
        in.clip_id = clip.anim_id;
        in.clip_time = clip.time;
        in.clip_finished = clip.finished;
        bool started;
        const auto action = updateAsylumDemonBeforeAnimation(controller, boss, in, state, &started);
        CHECK(started);
        if (action.victory) ++pulses;
        advance(controller.state() != AsylumDemonState::Entrance);
        return true;
    }

    bool run(const std::string& dir) {
        CHECK(loadCollision((dir+"/collision.dsc").c_str(), &collision) == LoadError::None);
        CHECK(terrain.init(&collision) && query.init(&terrain) && surface.bind(&query));
        CHECK(loadCharacter((dir+"/chars/c2232/c2232.dsa").c_str(), &model) == LoadError::None);
        CHECK(model.instance_count == 1 && model.instances[0].entity_id == int(demon) && model.combat);
        const auto& inst = model.instances[0];
        const Vec3 home = vec3(inst.pos);
        Vec3 standby;
        float yaw;
        CHECK(asylumRegionAnchor(1812305, &standby, &yaw));
        CHECK(anim.init() && world.init(&anim, 4, 2) && combat.init(8, 32));
        const int index = world.addModel(&model, "c2232");
        CHECK(index >= 0 && boss.spawn(&world, &anim, &combat, index, standby, inst.yaw));
        state.newGame();
        CHECK(state.initializeKnightEquipment());
        events.onMapLoad(state, true);
        events.clearEffects();
        CombatSettings defense;
        applyKnightArmor(state, &defense);
        player.setCombatSettings(defense);
        controller.reset();
        CHECK(controller.enterEncounter() && controller.hp() == model.combat->hp);
        CHECK(enterAsylumDemonEncounter(controller, boss, world));
        log("create", 0, demon, 0, controller.hp());
        unsigned victories = 0;
        for (int i = 0; i < 600 && controller.state() == AsylumDemonState::Entrance; ++i)
            CHECK(transition(victories));
        CHECK(controller.state() == AsylumDemonState::Idle && boss.setPlacement(home, inst.yaw));
        const Mat34 pose = boss.worldMatrix();
        const Vec3 at = home + Vec3(pose.m[0][2], 0, pose.m[2][2])*3.5f;
        player.setStart(at, inst.yaw, &surface);
        CHECK(player.grounded());
        const int body = combat.add({player.settings().radius, player.settings().height, 0}, player.position());
        CHECK(body >= 0);
        for (int i = 0; i < 24 && player.health() > 0; ++i) {
            CHECK(boss.playClip(3008, false, 0));
            for (int j = 0; j < 300 && !boss.clipState().finished && player.health() > 0; ++j) {
                player.update({}, inst.yaw, dt, &surface);
                combat.setPosition(body, player.position());
                advance();
                HitEvent hits[8];
                const unsigned n = combat.takeHits(hits, 8);
                for (unsigned k = 0; k < n; ++k) {
                    const auto& h = hits[k];
                    CHECK(h.attacker == boss.combatant() && h.target == body);
                    const auto* attack = boss.attackOfSwing(h.swing);
                    CHECK(attack && (attack->behavior_judge_id == 180 || attack->behavior_judge_id == 181));
                    const float hp = player.health();
                    const auto result = applyAsylumDemonAttackToPlayer(boss, player, h.swing, kNpcPhysicalScale);
                    CHECK(result.mapped);
                    log("contact", demon, hero, hp, player.health(), h.swing, attack->ref_id,
                        result.result == HitResult::Ignored ? "ignored_by_controller" : "");
                }
            }
        }
        CHECK(player.state() == CharacterState::Dead && !state.flag(16) && state.souls() == 0);
        log("player_death", demon, hero, 0, player.health());
        CHECK(resetAsylumDemonAfterPlayerDeath(controller, boss, world, home, inst.yaw, false, standby));
        events.onMapLoad(state, false);
        events.clearEffects();
        player.setStart(at, inst.yaw, &surface);
        combat.setPosition(body, player.position());
        CHECK(player.grounded() && player.health() == player.maxHealth() && controller.hp() == model.combat->hp);
        log("retry", 0, hero, 0, player.health());

        const auto clip = equippedKnightAttackClip(state.weapon(), false, 0, false);
        const auto attack = equippedKnightAttack(state.weapon(), clip, state.stats());
        CHECK(attack.supported && sourceNpcVariant(demon));
        const float damage = sourcePlayerDamage(attack.source_physical, attack.attribute, demon, 0);
        CHECK(damage > 0);
        for (int i = 0; i < 100 && controller.hp() > 0; ++i) {
            advance();
            const BodyPart* parts = nullptr;
            const auto n = boss.bodyParts(&parts);
            unsigned calf = 0;
            while (calf < n && std::strcmp(model.bones[boss.bodyPartBone(calf)].name, "R Calf")) ++calf;
            CHECK(calf < n);
            const Vec3 mid = (parts[calf].a + parts[calf].b)*0.5f;
            const Vec3 side(pose.m[0][0], 0, pose.m[2][0]), up(0, 0.3f, 0);
            const int swing = combat.beginSwing(body);
            CHECK(swing >= 0);
            auto sweep = [&]() {
                return combat.sweep(swing, mid-side*2-up, mid-side*2+up, mid-up, mid+up, 0.12f, 16);
            };
            CHECK(sweep() == 1 && sweep() == 0);
            HitEvent hit[2];
            CHECK(combat.takeHits(hit, 2) == 1 && hit[0].attacker == body &&
                  hit[0].target == boss.combatant() && hit[0].part >= 0);
            combat.endSwing(swing);
            const float hp = controller.hp();
            const bool killed = applyPlayerDamageToAsylumDemon(controller, boss, damage);
            CHECK(controller.hp() < hp && killed == (controller.hp() == 0));
            log("probe_sweep", hero, demon, hp, controller.hp(), swing, attack.attack, "", hit[0].part);
            if (!i) log("reject", hero, demon, controller.hp(), controller.hp(), swing, attack.attack, "same_swing");
        }
        CHECK(controller.state() == AsylumDemonState::Dying && !state.flag(16));
        unsigned completions = 0;
        for (unsigned i = 0; i < 600; ++i) {
            CHECK(transition(victories));
            AsylumFrame f;
            f.dt = dt;
            f.player_feet = player.position();
            f.boss_hp_zero = controller.hp() == 0;
            f.boss_dead = controller.state() == AsylumDemonState::Defeated;
            const unsigned before = state.souls();
            events.update(f, state);
            for (unsigned j = 0; j < events.effectCount(); ++j) {
                if (events.effect(j).kind == AsylumEffectKind::BossDefeated) {
                    ++completions;
                    CHECK(f.boss_dead && state.flag(11810001) && state.flag(16));
                    log("souls", demon, hero, before, state.souls());
                }
            }
            events.clearEffects();
            if (!f.boss_dead) CHECK(!state.flag(16) && state.souls() == 0);
        }
        CHECK(completions == 1 && victories == 1 && state.souls() == asylum_source::kAsylumDemonSouls);
        controller.reset(state.flag(16));
        CHECK(!controller.enterEncounter() && !events.droppedEffects() && !combat.dropped());
        log("reject", 0, demon, controller.hp(), controller.hp(), -1, 0, "already_defeated");
        CHECK(count <= 128);
        return true;
    }
};
// Run in a second process so that no controller or coordinator survives.
bool resume(const char* path) {
    AsylumSaveData data;
    CHECK(prepareAsylumSave(".", path, &data, false) == SaveMigration::Existing);
    ProgressionState state;
    CHECK(state.restore(data.progression));
    CHECK(state.flag(16) && state.flag(11810001));
    CHECK(state.souls() == asylum_source::kAsylumDemonSouls);
    AsylumEventCoordinator events;
    events.onMapLoad(state, true);
    bool opened = false;
    for (unsigned i = 0; i < events.effectCount(); ++i) {
        const auto& e = events.effect(i);
        if (e.kind == AsylumEffectKind::DoorState && e.a == 1811111 && e.b == 1 && e.c == 1)
            opened = true;
    }
    CHECK(opened);
    events.clearEffects();
    events.onRest();
    AsylumFrame replay;
    replay.boss_dead = replay.boss_hp_zero = true;
    replay.dt = dt;
    for (int i = 0; i < 180; ++i) {
        events.update(replay, state);
        for (unsigned j = 0; j < events.effectCount(); ++j)
            CHECK(events.effect(j).kind != AsylumEffectKind::BossDefeated);
        events.clearEffects();
    }
    CHECK(!events.droppedEffects() && state.souls() == asylum_source::kAsylumDemonSouls);
    std::printf("Continue gate=1811111 open=1 defeated=%d event=%d souls=%u duplicate=0\n",
                state.flag(16), state.flag(11810001), state.souls());
    return true;
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 2 && argc != 3) return 2;
    if (argc == 3 && !std::strcmp(argv[1], "--continue")) return resume(argv[2]) ? 0 : 1;
    Gate gate;
    if (!gate.run(argv[1])) return 1;
    if (argc == 2) return 0;
    std::error_code err;
    if (!std::filesystem::create_directory(argv[2], err)) return 2;
    AsylumSaveData save;
    save.progression = gate.state.snapshot();
    const std::string file = std::string(argv[2]) + "/asylum_progress.bin";
    return AsylumSaveCodec::saveFile(file.c_str(), save) ? 0 : 1;
}
