// Usage example of the boss engine API (ds::BossActor) on the Asylum Demon converted with its combat
// data (convert.py --char-combat c2232): what a gameplay BossController does each frame, in the
// game's frame order. The decisions below (when to turn, when to swing, damage per hit) are
// placeholders of this example, NOT the original AI; the clip ids are the ones docs/ASYLUM_DEMON_ASSETS.md
// verified (0 idle, 602/603 turn, 3000 attack, 2200 death, 2250 lying).
//
//   boss_example <map dir with chars/c2232/c2232.dsa and collision.dsc>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "engine/anim/animation.h"
#include "engine/anim/character.h"
#include "engine/assets/scene_file.h"
#include "engine/collision/collision_query.h"
#include "engine/collision/collision_world.h"
#include "engine/combat/boss_actor.h"
#include "engine/combat/combat_world.h"
#include "engine/scene/character_world.h"

using namespace ds;

namespace {

// The gameplay side's boss controller (placeholder rules; Luna's BossController owns the real ones).
class ExampleBossController {
public:
    enum class State { Idle, Turning, Attacking, Dying, Dead };

    bool spawn(CharacterWorld* world, AnimationSystem* anim, CombatWorld* combat, int model) {
        const CharacterData* c = world->modelData(model);
        const dsf::CharInstance& in = c->instances[0];  // MSB part c2232_0000 (entity 1810800)
        if (!boss_.spawn(world, anim, combat, model, Vec3(in.pos[0], in.pos[1], in.pos[2]), in.yaw)) return false;
        hp_ = int(c->combat->hp);  // NpcParam 223200
        enter(State::Idle);
        return true;
    }

    // Decisions before the animation update: which clip plays next.
    void think(const Vec3& player) {
        const BossClipState cs = boss_.clipState();
        const Mat34 w = boss_.worldMatrix();
        const Vec3 to = player - boss_.feet();
        const float fwd = to.x * w.m[0][2] + to.z * w.m[2][2], side = to.x * w.m[0][0] + to.z * w.m[2][0];
        const float dist = std::sqrt(to.x * to.x + to.z * to.z);
        switch (state_) {
            case State::Idle:
                if (dist < 12.0f && fwd < std::fabs(side)) {  // beside or behind: a 90 degree turn (602 / 603)
                    boss_.playClip(side > 0 ? 602 : 603, false);
                    enter(State::Turning);
                } else if (dist < 12.0f) {
                    boss_.playClip(3000, false);  // an attack with two TAE windows (judges 100, 101)
                    enter(State::Attacking);
                }
                break;
            case State::Turning:
            case State::Attacking:
                if (cs.finished) {
                    boss_.playClip(0, true);
                    enter(State::Idle);
                }
                break;
            case State::Dying:
                if (cs.finished) {
                    boss_.playClip(2250, true);  // holds 2200's last pose
                    enter(State::Dead);
                }
                break;
            case State::Dead:
                break;
        }
    }

    // A hit the boss took (HitEvent.target == combatant()): placeholder damage, death at 0 HP.
    void tookHit(const HitEvent& e) {
        printf("  boss hit on body part %d (%s) at %.2f %.2f %.2f\n", e.part, boss_.bodyPartName(e.part), e.point.x,
               e.point.y, e.point.z);
        hp_ -= 500;  // placeholder damage (the real one comes from the player's weapon and AtkParam)
        if (hp_ > 0 || state_ == State::Dying || state_ == State::Dead) return;
        boss_.setHittable(false);  // no further hits
        boss_.stopAttacks();       // an open window ends now
        boss_.playClip(2200, false);
        enter(State::Dying);
    }

    BossActor& actor() { return boss_; }
    State state() const { return state_; }
    int hp() const { return hp_; }

private:
    void enter(State s) {
        if (s == State::Idle && boss_.clipState().clip < 0) boss_.playClip(0, true);
        state_ = s;
    }
    BossActor boss_;
    State state_ = State::Idle;
    int hp_ = 0;
};

const char* stateName(ExampleBossController::State s) {
    static const char* kNames[] = {"idle", "turning", "attacking", "dying", "dead"};
    return kNames[int(s)];
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <map dir with chars/c2232/c2232.dsa and collision.dsc>\n", argv[0]);
        return 2;
    }
    const std::string dir = argv[1];
    CharacterData data;
    CollisionData coll;
    if (loadCharacter((dir + "/chars/c2232/c2232.dsa").c_str(), &data) != LoadError::None || !data.combat ||
        loadCollision((dir + "/collision.dsc").c_str(), &coll) != LoadError::None) {
        fprintf(stderr, "c2232.dsa with CMB1 and collision.dsc are needed (convert with --char-combat c2232)\n");
        return 1;
    }
    CollisionWorld cworld;
    CollisionQuery query;
    cworld.init(&coll);
    query.init(&cworld);

    // engine side: the worlds every character shares
    AnimationSystem anim;
    CharacterWorld world;
    CombatWorld combat;
    anim.init();
    world.init(&anim, 8, 4);
    combat.init(16, 32);
    const int model = world.addModel(&data, "c2232");

    ExampleBossController boss;
    if (!boss.spawn(&world, &anim, &combat, model)) return 1;
    BossActor& actor = boss.actor();
    // the player: a CombatWorld target and an upright body the boss cannot walk through
    Vec3 player = actor.feet() + Vec3(-6.0f, 0.0f, 0.0f);  // beside the boss: it turns first
    const int player_id = combat.add(CombatantDesc{0.32f, 1.65f, 0}, player);

    const float dt = 1.0f / 30.0f;
    ExampleBossController::State last = boss.state();
    for (int frame = 0; frame < 900 && boss.state() != ExampleBossController::State::Dead; frame++) {
        if (frame == 240) player = actor.feet() + Vec3(0, 0, -9.0f);  // the player steps in front
        combat.setPosition(player_id, player);
        boss.think(player);                     // 1. gameplay decides (clips by original id)
        anim.update(dt);                        // 2. the engine animates every character
        anim.evaluate();
        UprightBody pb{player, 0.32f, 1.65f};   // 3. the boss moves, places its volumes, sweeps its windows
        BossMoveInput in;
        in.bodies = &pb;
        in.body_count = 1;
        const BossFrameResult r = actor.update(&query, CollisionFilter(), in);
        if (frame == 600) {                     // 4. the player's attacks (here: two scripted blade sweeps)
            const BodyPart* parts = nullptr;
            const uint32_t n = actor.bodyParts(&parts);
            for (int k = 0; k < 2 && n; k++) {
                const BodyPart& p = parts[n / 2];
                const int s = combat.beginSwing(player_id);
                combat.sweep(s, p.a + Vec3(-2, 0, 0), p.b + Vec3(-2, 0, 0), p.a, p.b, 0.12f, 16);
                combat.endSwing(s);
            }
        }
        HitEvent hits[8];                       // 5. hits, both ways
        while (uint32_t n = combat.takeHits(hits, 8))
            for (uint32_t i = 0; i < n; i++) {
                if (hits[i].attacker == actor.combatant() && hits[i].target == player_id) {
                    const dsf::CharAttack* a = actor.attackOfSwing(hits[i].swing);
                    printf("  frame %d: player hit by judge %lu -> AtkParam_Npc %lu (atkPhys %u, dmgLevel %u)\n", frame,
                           (unsigned long)(a ? a->behavior_judge_id : 0), (unsigned long)(a ? a->ref_id : 0),
                           a ? a->atk_phys : 0u, a ? a->dmg_level : 0u);
                } else if (hits[i].target == actor.combatant()) {
                    boss.tookHit(hits[i]);
                }
            }
        AnimEvent evs[32];                      // 6. TAE events: PlaySound (128) of the boss for the audio
        uint32_t sounds = 0;
        while (uint32_t n = anim.takeEvents(evs, 32))
            for (uint32_t i = 0; i < n; i++)
                sounds += evs[i].instance == actor.animation() && evs[i].kind == AnimEventKind::Begin && evs[i].type == 128;
        if (boss.state() != last || sounds) {
            const BossClipState cs = actor.clipState();
            printf("frame %3d: %-9s clip %4lu t %.2f feet %.2f %.2f %.2f yaw %.0f%s%s\n", frame, stateName(boss.state()),
                   (unsigned long)cs.anim_id, cs.time, actor.feet().x, actor.feet().y, actor.feet().z,
                   actor.yaw() * 180.0f / float(M_PI), sounds ? " PlaySound" : "", r.move.blocked ? " blocked" : "");
            last = boss.state();
        }
    }
    printf("boss %s, hp %d; windows %u, hits %u\n", stateName(boss.state()), boss.hp(), actor.attackStats().windows_opened,
           actor.attackStats().hits);
    actor.release();                            // 7. despawn: swings end, combatant and instance removed
    combat.remove(player_id);
    world.shutdown();                           // the worlds go before the data they point into
    anim.shutdown();
    cworld.shutdown();
    freeCollision(&coll);
    freeCharacter(&data);
    return boss.state() == ExampleBossController::State::Dead ? 0 : 1;
}
