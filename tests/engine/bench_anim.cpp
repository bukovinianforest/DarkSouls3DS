// Host benchmark of the animation runtime (built -O2 without sanitizers):
//   anim_bench <map_dir>   (uses <map_dir>/chars/c2500/c2500.dsa)
// Host timings show relative gains only; Old 3DS numbers come from console runs.
#include <chrono>
#include <cstdio>
#include <string>
#include <vector>

#include "anim_test_util.h"
#include "engine/anim/animation.h"
#include "engine/anim/pose.h"

using namespace ds;

namespace {

double seconds() {
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

volatile float g_sink;

template <typename F>
double nsPer(F&& body, uint32_t per_call) {
    uint64_t calls = 0;
    double t0 = seconds(), t1 = t0;
    while (t1 - t0 < 0.4) {
        for (int i = 0; i < 64; i++) body(calls++);
        t1 = seconds();
    }
    return (t1 - t0) * 1e9 / double(calls) / per_call;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <map_dir>\n", argv[0]);
        return 2;
    }
    std::string path = std::string(argv[1]) + "/chars/c2500/c2500.dsa";
    CharacterData c;
    if (loadCharacter(path.c_str(), &c) != LoadError::None) {
        fprintf(stderr, "cannot load %s\n", path.c_str());
        return 1;
    }
    std::vector<Mat34> model(c.bone_count), skin(c.bone_count);
    auto clipTime = [&](uint64_t i, int* clip) {
        *clip = int(i % c.anim_count);
        return float(i % 997) * 0.0123f;
    };
    double ref = nsPer([&](uint64_t i) {
        int a;
        float t = clipTime(i, &a);
        animtest::referenceEvaluatePose(c, a, t, model.data(), skin.data());
        g_sink = skin[7].m[0][3];
    }, 1);
    double legacy = nsPer([&](uint64_t i) {
        int a;
        float t = clipTime(i, &a);
        evaluatePose(c, a, t, model.data(), skin.data());
        g_sink = skin[7].m[0][3];
    }, 1);
    Skeleton sk;
    buildSkeleton(c, &sk);
    double fast = nsPer([&](uint64_t i) {
        int a;
        float t = clipTime(i, &a);
        ClipSample cs;
        sampleClip(c, a, t, true, &cs);
        buildPose(sk, &cs, model.data(), skin.data());
        g_sink = skin[7].m[0][3];
    }, 1);
    std::vector<LocalTq> la(sk.track_count), lb(sk.track_count), lo(sk.track_count);
    double blend = nsPer([&](uint64_t i) {
        int a;
        float t = clipTime(i, &a);
        ClipSample ca, cb;
        sampleClip(c, a, t, true, &ca);
        sampleClip(c, (a + 1) % int(c.anim_count), t * 0.7f, true, &cb);
        sampleLocals(ca, sk.track_count, la.data());
        sampleLocals(cb, sk.track_count, lb.data());
        blendLocals(la.data(), lb.data(), 0.4f, sk.track_count, lo.data());
        buildPoseLocals(sk, lo.data(), model.data(), skin.data());
        g_sink = skin[7].m[0][3];
    }, 1);
    printf("pose (c2500: %lu bones, %lu evaluated, %lu skinned), ns per pose on this host:\n", (unsigned long)c.bone_count,
           (unsigned long)countFlag(sk, kBoneEval), (unsigned long)countFlag(sk, kBoneSkin));
    printf("  original evaluatePose        %8.0f  1.00x\n", ref);
    printf("  evaluatePose (new kernels)   %8.0f  %.2fx\n", legacy, ref / legacy);
    printf("  buildPose (shared skeleton)  %8.0f  %.2fx\n", fast, ref / fast);
    printf("  crossfade (2 clips + blend)  %8.0f  %.2fx of original\n", blend, blend / ref);

    // Whole frames of 20 instances: everything every frame vs. the console run's mix.
    struct Mix {
        const char* name;
        int lod[20];
    };
    const Mix mixes[] = {
        {"20 visible, all LOD0", {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0}},
        {"3 LOD0 + 3 LOD1 + 3 LOD2 + 11 hidden", {0, 0, 0, 1, 1, 1, 2, 2, 2, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3, 3}},
        {"8 LOD0 + 6 LOD1 + 6 LOD2", {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2}},
    };
    printf("frames of 20 instances (update + evaluate), us per frame:\n");
    for (const Mix& mx : mixes) {
        AnimationSystem s;
        s.init();
        int m = s.registerModel(&c);
        AnimHandle hs[20];
        int visible = 0;
        for (int i = 0; i < 20; i++) {
            hs[i] = s.create(m);
            s.play(hs[i], i % int(c.anim_count), AnimPlayParams{AnimLoop::Loop, 1.0f, 0.37f * float(i), 0.0f});
            s.setForcedLod(hs[i], mx.lod[i]);
            visible += mx.lod[i] < 3;
        }
        AnimEvent evs[256];
        double us = nsPer([&](uint64_t) {
            s.update(1.0f / 30.0f);
            s.evaluate();
            s.takeEvents(evs, 256);
        }, 1) / 1000.0;
        // what the previous runtime did for the same frame: original evaluatePose per visible instance
        double old_us = ref * visible / 1000.0;
        printf("  %-38s %7.1f   (original runtime %7.1f, %.2fx)\n", mx.name, us, old_us, old_us / us);
        s.shutdown();
    }
    freeSkeleton(&sk);
    freeCharacter(&c);
    return 0;
}
