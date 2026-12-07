// Host timings of one boss's per-frame engine work (optimised, no sanitizers). Relative numbers for
// comparing variants; Old 3DS costs come from the console only.
//   boss_bench <map dir with chars/c2232/c2232.dsa, collision.dsc and collision.bvh>
#include <chrono>
#include <cstdio>
#include <string>

#include "engine/anim/animation.h"
#include "engine/anim/character.h"
#include "engine/assets/scene_file.h"
#include "engine/collision/collision_query.h"
#include "engine/collision/collision_world.h"
#include "engine/combat/boss_actor.h"
#include "engine/combat/character_volumes.h"
#include "engine/combat/combat_world.h"
#include "engine/scene/character_world.h"

using namespace ds;
using Clock = std::chrono::steady_clock;

namespace {

double us(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double, std::micro>(b - a).count(); }

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <map dir>\n", argv[0]);
        return 2;
    }
    const std::string dir = argv[1];
    CharacterData data;
    CollisionData coll;
    CollisionBvh bvh;
    if (loadCharacter((dir + "/chars/c2232/c2232.dsa").c_str(), &data) != LoadError::None || !data.combat ||
        loadCollision((dir + "/collision.dsc").c_str(), &coll) != LoadError::None) {
        fprintf(stderr, "c2232.dsa with CMB1 and collision.dsc are needed\n");
        return 1;
    }
    CollisionWorld cworld;
    cworld.init(&coll);
    CollisionQuery query;
    CollisionQueryConfig qc;
    const bool have_bvh = loadCollisionBvh((dir + "/collision.bvh").c_str(), coll, &bvh) == LoadError::None;
    qc.broad_phase = CollisionBroadPhase::Auto;
    qc.bvh = have_bvh ? &bvh : nullptr;
    query.init(&cworld, qc);
    const dsf::CharInstance& in = data.instances[0];
    const Vec3 spawn(in.pos[0], in.pos[1], in.pos[2]);
    const float dt = 1.0f / 30.0f;
    const int kFrames = 2000;

    // 1. pose sampling of one instance without and with the volume bones tracked
    for (int tracked = 0; tracked < 2; tracked++) {
        AnimationSystem anim;
        CharacterWorld world;
        anim.init();
        world.init(&anim, 4, 2);
        const int m = world.addModel(&data, "c2232");
        if (tracked) trackVolumeBones(anim, world.animationModel(m), data);
        CharTransform t;
        t.position = spawn;
        const CharHandle h = world.create(m, t);
        anim.setForcedLod(world.animation(h), 0);
        AnimPlayParams p;
        p.loop = AnimLoop::Loop;
        anim.play(world.animation(h), anim.findClip(world.animationModel(m), 3000), p);
        const auto a = Clock::now();
        for (int f = 0; f < kFrames; f++) {
            anim.update(dt);
            anim.evaluate();
        }
        printf("pose (update + evaluate), %s: %.1f us/frame\n", tracked ? "volume bones tracked" : "palette bones only",
               us(a, Clock::now()) / kFrames);
    }

    // 2. BossActor::update in 3000 (looping): mover, 39 body parts, attack windows; and its pieces
    AnimationSystem anim;
    CharacterWorld world;
    CombatWorld combat;
    anim.init();
    world.init(&anim, 4, 2);
    combat.init(8, 32);
    const int m = world.addModel(&data, "c2232");
    BossActor boss;
    boss.spawn(&world, &anim, &combat, m, spawn, in.yaw);
    const int player = combat.add(CombatantDesc{0.32f, 1.65f, 0}, spawn + Vec3(0, 0, -6));
    boss.playClip(3000, true, 0.0f);
    UprightBody pb{spawn + Vec3(0, 0, -6), 0.32f, 1.65f};
    double t_anim = 0, t_boss = 0;
    for (int root = 0; root < 2; root++) {
        BossMoveInput bi;
        bi.bodies = &pb;
        bi.body_count = 1;
        bi.root_motion = root == 1;
        t_anim = t_boss = 0;
        for (int f = 0; f < kFrames; f++) {
            if (root && f % 180 == 0) boss.setPlacement(spawn, in.yaw);  // stay in the arena
            const auto a = Clock::now();
            anim.update(dt);
            anim.evaluate();
            const auto b = Clock::now();
            boss.update(&query, CollisionFilter(), bi);
            HitEvent ev[8];
            while (combat.takeHits(ev, 8)) {
            }
            const auto c = Clock::now();
            t_anim += us(a, b);
            t_boss += us(b, c);
        }
        printf("BossActor::update, root motion %s: %.1f us/frame (pose %.1f us/frame)\n", root ? "on" : "off",
               t_boss / kFrames, t_anim / kFrames);
    }
    PoseSource pose;
    pose.anim = &anim;
    pose.handle = boss.animation();
    BodyPart parts[64];
    const Mat34 w = boss.worldMatrix();
    auto a = Clock::now();
    for (int f = 0; f < kFrames; f++) bodyVolumes(data, pose, w, parts, 64);
    printf("bodyVolumes (%u parts): %.1f us/frame\n", data.body_volume_count, us(a, Clock::now()) / kFrames);
    LargeBodyDesc d;
    a = Clock::now();
    for (int f = 0; f < kFrames; f++) moveLargeBody(query, CollisionFilter(), d, spawn, Vec3(0, 0, -0.05f), &pb, 1, true);
    printf("moveLargeBody (%s broad phase, 5 cm step): %.1f us/frame\n", have_bvh ? "BVH" : "grid", us(a, Clock::now()) / kFrames);
    printf("boss: %u windows, %u sweeps, up to %d sub-steps, %u hits\n", boss.attackStats().windows_opened,
           boss.attackStats().sweeps, boss.attackStats().max_substeps, boss.attackStats().hits);
    boss.release();
    combat.remove(player);
    world.shutdown();
    anim.shutdown();
    cworld.shutdown();
    if (have_bvh) freeCollisionBvh(&bvh);
    freeCollision(&coll);
    freeCharacter(&data);
    return 0;
}
