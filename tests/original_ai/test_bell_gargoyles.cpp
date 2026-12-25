// Bell Gargoyles: EMEVD chain (BellGargoyleEncounter), both original 535000 thinks through the shared
// boss FSM, and the 7001 join root track. Pure checks always run; data checks take a bundle root
// (ai/original.dai, ai/original.aip) and the converted c5350.dsa.
#include "engine/anim/animation.h"
#include "engine/anim/character.h"
#include "engine/scene/character_world.h"
#include "engine/combat/boss_actor.h"
#include "gameplay/ai/original_boss.h"
#include "gameplay/character/action_windows.h"
#include "gameplay/boss/bell_gargoyle_encounter.h"
#include "gameplay/combat/npc_source.h"
#include "gameplay/core/fixed_step.h"
#include <cmath>
#include <cstdio>
#include <string>
using namespace ds;
using namespace ds::gameplay;
namespace gs = bell_gargoyle_source;
static unsigned checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; fprintf(stderr, "%s:%d %s\n", __FILE__, __LINE__, #x); } } while (0)
static int indexOf(const CharacterData& d, uint32_t id) {
    for (unsigned i = 0; i < d.anim_count; ++i) if (d.anims[i].id == id) return int(i);
    return -1;
}

static void encounter() {
    using Second = BellGargoyleEncounter::Second;
    ProgressionState p; p.newGame();
    BellGargoyleEncounter e;
    BellGargoyleInput in;
    in.in_swap_region = in.in_arena = in.in_battle_region = true;
    // 11010000 waits for the fog walk (11015390): no swap, no AI, only the battle flag 11015393.
    auto o = e.update(p, in);
    CHECK(!o.swap && !o.first_ai && !p.flag(gs::kSwap) && p.flag(gs::kBattle) && !e.bar(0));
    CHECK(p.setFlag(gs::kFogWalked));
    in.in_arena = false;
    o = e.update(p, in);
    CHECK(o.swap && p.flag(gs::kSwap) && !o.first_ai);
    o = e.update(p, in);
    CHECK(!o.swap);
    in.in_swap_region = false; in.in_arena = true;
    o = e.update(p, in);
    CHECK(o.first_ai && e.firstAi() && e.bar(0) && !e.bar(1));
    // 11015396: HealthRatio(1010800) <= 0.6, then ForceAnimation 7001 to completion.
    in.first_hp_ratio = 0.61f;
    CHECK(!e.update(p, in).start_join);
    in.first_hp_ratio = gs::kJoinRatio;
    o = e.update(p, in);
    CHECK(o.start_join && e.second() == Second::Joining && !e.bar(1));
    CHECK(!e.update(p, in).start_join);
    in.join_finished = true;
    o = e.update(p, in);
    CHECK(o.second_ai && e.second() == Second::Active && e.bar(1));
    // 11010001: both dead; flag 3 and the KillBoss souls once.
    const uint32_t souls = p.souls();
    in.first_dead = true;
    CHECK(!e.update(p, in).victory && !p.flag(gs::kDefeated));
    in.second_dead = true;
    o = e.update(p, in);
    CHECK(o.victory && p.flag(gs::kDefeated) && p.souls() == souls + gs::kSouls);
    CHECK(!e.update(p, in).victory && p.souls() == souls + gs::kSouls);
    // Rest: RestartOnRest state goes, persistent flags stay; nothing restarts after victory.
    e.reset();
    CHECK(!e.firstAi() && e.second() == Second::Standby);
    const auto after = e.update(p, in);
    CHECK(!after.first_ai && !after.start_join && !after.victory);
    // A first Gargoyle killed in one blow still brings the second (ratio 0 <= 0.6).
    ProgressionState q; q.newGame();
    CHECK(q.setFlag(gs::kFogWalked) && q.setFlag(gs::kSwap) && q.setFlag(gs::kBattle));
    BellGargoyleEncounter f;
    BellGargoyleInput k; k.in_arena = true; k.first_hp_ratio = 0;
    o = f.update(q, k);
    CHECK(o.first_ai && o.start_join && !o.swap);
    // A dead player triggers nothing.
    ProgressionState r; r.newGame(); CHECK(r.setFlag(gs::kFogWalked));
    BellGargoyleEncounter g;
    BellGargoyleInput dead; dead.player_alive = false; dead.in_swap_region = dead.in_battle_region = true;
    o = g.update(r, dead);
    CHECK(!o.swap && !r.flag(gs::kSwap) && !r.flag(gs::kBattle));
    // Source numbers carried by the generated tables.
    CHECK(gs::kHp == 833 && gs::kSecondStartHp == 480 && gs::kSouls == 10000);
    CHECK(gs::profile(gs::kFirst) && gs::profile(gs::kSecond) && !gs::profile(gs::kStatue));
    CHECK(gs::attack(535000) && !gs::attack(225000));
    // SpEffect 5490 HP: Standby only, current HP only.
    AsylumDemonController c; SourceBossProfile sp; sp.hp = sourceNpcVariant(gs::kFirst)->hp; sp.standby = gs::kStandbyClip;
    sp.entrance = gs::kJoinClip; sp.source_only = true;
    CHECK(c.configureSource(sp)); c.reset();
    CHECK(!c.setSourceHp(gs::kSecondStartHp));
    CHECK(c.enterEncounter() && c.setSourceHp(gs::kSecondStartHp) && c.hp() == 480 && c.maxHp() == 999);
    CHECK(!c.setSourceHp(1000) && !c.setSourceHp(0) && c.hp() == 480);
    CHECK(c.beginEntrance() && !c.setSourceHp(300));
}

// Both Gargoyles decide through the original Lua with the shared FSM; every played clip exists.
static void ai(const char* root, const CharacterData& model) {
    const uint32_t entities[2] = {gs::kFirst, gs::kSecond}, thinks[2] = {535000, 535001};
    for (unsigned g = 0; g < 2; ++g) {
        OriginalAi vm;
        CHECK(vm.load((std::string(root) + "/ai/original.dai").c_str(), 4));
        CHECK(vm.loadData((std::string(root) + "/ai/original.aip").c_str(), "m10_01_00_00"));
        bool inside = false;
        const Vec3 roof(gs::kFirstHome[0], gs::kFirstHome[1] + .5f, gs::kFirstHome[2]);
        CHECK(vm.data()->contains(gs::kArena, roof, inside) && inside);
        AsylumDemonController c; SourceBossProfile p;
        p.hp = gs::kHp; p.turn_rate = gs::kTurnRate; p.point_body_radius = gs::kRadius;
        p.standby = g ? gs::kStandbyClip : 0; p.entrance = gs::kJoinClip; p.source_only = true;
        CHECK(c.configureSource(p));
        OriginalBoss source;
        CHECK(source.attachSource(vm, c, "m10_01_00_00", entities[g], gs::kGoal, thinks[g]));
        source.setAttackClips(3000, 3029);
        c.reset(); CHECK(c.enterEncounter()); CHECK(c.resumeSourceEncounter());
        AsylumDemonInput in; in.dt = 1.f / 30;
        in.boss_feet = Vec3(gs::kFirstHome[0], gs::kFirstHome[1], gs::kFirstHome[2]);
        in.player_in_arena = true; in.run_available = in.backstep_available = true;
        in.known_parts = 1; in.broken_parts = 0; // tail intact: the runtime does not port the tail cut
        const uint32_t steps[5] = {702, 703, 711, 712, 713};
        for (unsigned i = 0; i < 5; ++i) if (indexOf(model, steps[i]) >= 0) in.step_clips |= uint8_t(1u << i);
        unsigned starts = 0, missing = 0, played = 0;
        for (unsigned distance = 0; distance < 3; ++distance) {
            const float d = distance == 0 ? 2.f : distance == 1 ? 6.f : 14.f;
            in.player_feet = in.boss_feet + Vec3(0, 0, d + gs::kRadius + .4f);
            in.target_distance_known = true; in.target_distance = d;
            for (unsigned i = 0; i < 1500; ++i) {
                source.advance(in.dt);
                auto out = c.update(in);
                if (out.play_clip) {
                    ++played;
                    in.clip_id = out.clip_id; in.clip_time = 0; in.clip_finished = false;
                    if (out.clip_id >= 3000 && out.clip_id <= 3029) ++starts;
                    if (indexOf(model, out.clip_id) < 0) { ++missing; fprintf(stderr, "missing clip %u\n", unsigned(out.clip_id)); }
                } else {
                    in.clip_time += in.dt;
                    const int index = indexOf(model, in.clip_id);
                    in.clip_finished = index >= 0 && in.clip_time >= model.anims[index].duration;
                }
                in.boss_yaw += out.turn;
                const int active = indexOf(model, in.clip_id);
                in.source_combo = active >= 0 && sourceActionFlag(model, unsigned(active), in.clip_time, 23);
            }
        }
        printf("Bell Gargoyle %u think=%u decisions=%u If=%u clips=%u attacks=%u missing=%u error=%s\n",
               unsigned(entities[g]), unsigned(thinks[g]), source.decisions(), source.ifCalls(), played, starts, missing,
               source.error() ? source.error() : "none");
        CHECK(source.error() == nullptr);
        CHECK(source.decisions() > 0 && starts > 0 && missing == 0);
    }
}

// The join clip carries 1010801 from its tower placement down to the roof landing.
static void joinRoot(const CharacterData& data) {
    AnimationSystem anim; AnimSystemConfig config; config.max_models = 1; config.max_instances = 1;
    CHECK(anim.init(config));
    CharacterWorld world; CHECK(world.init(&anim, 1, 1));
    const int model = world.addModel(&data, "c5350");
    CombatWorld combat; CHECK(combat.init(4, 16));
    BossActor boss;
    const Vec3 home(gs::kSecondHome[0], gs::kSecondHome[1], gs::kSecondHome[2]);
    CHECK(boss.spawn(&world, &anim, &combat, model, home, gs::kSecondYaw));
    CHECK(boss.playClip(gs::kJoinClip, false, 0));
    FixedStep clock; unsigned frame = 0;
    while (!boss.clipState().finished && frame < 2000) {
        const int n = clock.advance(1. / 30);
        anim.update(float(n) * FixedStep::kStep); anim.evaluate();
        BossMoveInput move; move.clip_space_root = true; move.follow_ground = false;
        boss.update(nullptr, {}, move); ++frame;
    }
    const Vec3 landing(gs::kSecondLanding[0], gs::kSecondLanding[1], gs::kSecondLanding[2]);
    const float error = length(boss.feet() - landing);
    printf("Bell Gargoyle 7001 landing=(%.4f %.4f %.4f) source=(%.4f %.4f %.4f) error=%.5f frames=%u\n", boss.feet().x,
           boss.feet().y, boss.feet().z, landing.x, landing.y, landing.z, error, frame);
    CHECK(boss.clipState().finished && error < .01f);
    boss.release(); world.shutdown(); anim.shutdown();
}

int main(int argc, char** argv) {
    encounter();
    if (argc == 3) {
        CharacterData model;
        CHECK(loadCharacter(argv[2], &model) == LoadError::None);
        if (model.anim_count) {
            CHECK(model.combat && model.combat->hp == 833);
            CHECK(indexOf(model, gs::kJoinClip) >= 0 && indexOf(model, gs::kStandbyClip) >= 0 && indexOf(model, 2200) >= 0);
            ai(argv[1], model);
            joinRoot(model);
            freeCharacter(&model);
        }
    } else {
        printf("Bell Gargoyle data checks skipped (need <bundle root> <c5350.dsa>)\n");
    }
    printf("Bell Gargoyles: %u checks, %u failures\n", checks, failures);
    return failures ? 1 : 0;
}
