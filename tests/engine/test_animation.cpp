// Host tests of the animation runtime: pose kernels against the original implementation, the public
// AnimationSystem (clock, TAE event delivery, crossfades, LOD, handles) and a randomized API fuzz.
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "anim_test_util.h"
#include "engine/anim/animation.h"
#include "engine/anim/pose.h"
#include "engine/scene/character_world.h"
#include "examples/character_demo.h"
#include "gameplay/character/actor_animation.h"

using namespace ds;
using animtest::maxDiff;
using animtest::SyntheticCharacter;

namespace {

int g_checks = 0, g_failures = 0;
#define ACHECK(cond)                                                                 \
    do {                                                                             \
        g_checks++;                                                                  \
        if (!(cond)) {                                                               \
            g_failures++;                                                            \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                            \
    } while (0)

std::vector<AnimEvent> drain(AnimationSystem& s) {
    std::vector<AnimEvent> out(s.pendingEvents());
    out.resize(s.takeEvents(out.data(), uint32_t(out.size())));
    return out;
}

// Replays delivered events and checks strict Begin/End alternation per (instance, clip, event).
struct EventLedger {
    std::map<uint32_t, std::set<std::pair<int, int>>> open;  // instance -> {(clip, event)}
    int violations = 0;
    void apply(const std::vector<AnimEvent>& evs) {
        for (const auto& e : evs) {
            if (e.kind != AnimEventKind::Begin && e.kind != AnimEventKind::End) continue;
            auto& set = open[e.instance.id];
            auto key = std::make_pair(int(e.clip), int(e.event));
            if (e.kind == AnimEventKind::Begin) {
                if (!set.insert(key).second) violations++;
            } else if (!set.erase(key)) {
                violations++;
            }
        }
    }
    bool matches(const AnimationSystem& s, AnimHandle h) {
        AnimEvent act[64];
        uint32_t n = s.activeEvents(h, act, 64);
        std::set<std::pair<int, int>> want;
        for (uint32_t i = 0; i < n; i++) want.insert({int(act[i].clip), int(act[i].event)});
        return want == open[h.id];
    }
};

std::string describe(const std::vector<AnimEvent>& evs) {
    std::string s;
    char buf[64];
    for (const auto& e : evs) {
        const char* k = e.kind == AnimEventKind::Begin ? "B" : e.kind == AnimEventKind::End ? "E"
                      : e.kind == AnimEventKind::ClipLooped ? "L" : "F";
        if (e.event >= 0) snprintf(buf, sizeof(buf), "%s%d", k, int(e.event));
        else snprintf(buf, sizeof(buf), "%s", k);
        s += buf;
        if (e.flags & kAnimEvInterrupted) s += "!";
        if (e.flags & kAnimEvSeek) s += "s";
        if (e.flags & kAnimEvStarted) s += "+";
        if (e.count > 1) s += "x" + std::to_string(e.count);
        s += " ";
    }
    return s;
}

void test_pose_equivalence(const CharacterData& c, const char* label) {
    std::vector<Mat34> rm(c.bone_count), rs(c.bone_count), nm(c.bone_count), ns(c.bone_count), bm(c.bone_count),
        bs(c.bone_count);
    Skeleton sk;
    ACHECK(buildSkeleton(c, &sk));
    float worst_legacy = 0, worst_fast = 0;
    for (int a = -1; a < int(c.anim_count); a++) {
        float dur = a >= 0 ? c.anims[a].duration : 0.0f;
        for (float t = -0.3f; t < dur * 2 + 0.5f; t += 0.0731f) {
            animtest::referenceEvaluatePose(c, a, t, rm.data(), rs.data());
            evaluatePose(c, a, t, nm.data(), ns.data());
            ClipSample cs;
            bool ok = a >= 0 && sampleClip(c, a, t, (c.anims[a].flags & dsf::kAnimLooping) != 0, &cs);
            buildPose(sk, ok ? &cs : nullptr, bm.data(), bs.data());
            for (uint32_t b = 0; b < c.bone_count; b++) {
                worst_legacy = std::fmax(worst_legacy, std::fmax(maxDiff(rm[b], nm[b]), maxDiff(rs[b], ns[b])));
                if (sk.flags[b] & kBoneEval) worst_fast = std::fmax(worst_fast, maxDiff(rm[b], bm[b]));
                if (sk.flags[b] & kBoneSkin) worst_fast = std::fmax(worst_fast, maxDiff(rs[b], bs[b]));
            }
        }
    }
    printf("anim %s: %lu bones, eval %lu, skin %lu; max |new - original| legacy %.2e, skeleton path %.2e\n", label,
           (unsigned long)c.bone_count, (unsigned long)countFlag(sk, kBoneEval), (unsigned long)countFlag(sk, kBoneSkin),
           worst_legacy, worst_fast);
    ACHECK(worst_legacy < 1e-4f);
    ACHECK(worst_fast < 1e-4f);
    freeSkeleton(&sk);
}

void test_events_basic() {
    SyntheticCharacter ch;
    AnimationSystem s;
    ACHECK(s.init());
    int m = s.registerModel(&ch.data);
    ACHECK(m == 0);
    ACHECK(s.findClip(m, 100) == 0 && s.findClip(m, 200) == 1 && s.findClip(m, 999) == -1);
    AnimHandle h = s.create(m);
    ACHECK(s.valid(h) && s.state(h) == AnimState::Stopped);
    // play at 0: E0 [0, 0.25) is active immediately
    ACHECK(s.play(h, 0));
    ACHECK(describe(drain(s)) == "B0+ ");
    // one update crossing several boundaries: 0.2 B3, 0.25 E0, 0.4 E3, 0.5 B1 E1 (zero length)
    s.update(0.6f);
    auto ev = drain(s);
    ACHECK(describe(ev) == "B3 E0 E3 B1 E1 ");
    ACHECK(std::fabs(s.time(h) - 0.6f) < 1e-5f);
    // wrap: 0.75 B2, 1.0 E2 (clamped end), loop, B0 (start 0 of next loop)
    s.update(0.5f);
    ACHECK(describe(drain(s)) == "B2 E2 L B0 ");
    ACHECK(std::fabs(s.time(h) - 0.1f) < 1e-4f);
    // payload and metadata
    AnimEvent act[8];
    ACHECK(s.activeEvents(h, act, 8) == 1);
    ACHECK(act[0].clip_id == 100 && act[0].type == 1 && act[0].param_size == 20 && act[0].payload_size == 16 &&
           act[0].payload[3] == 4 && act[0].instance == h);
    // E2 end reported clamped to the clip duration
    s.update(0.7f);
    ev = drain(s);
    bool saw_e2 = false;
    for (auto& e : ev)
        if (e.event == 2 && e.kind == AnimEventKind::Begin) saw_e2 = std::fabs(e.end - 1.0f) < 1e-5f;
    ACHECK(saw_e2);
    // huge step on the 0.1 s clip: 103 loops in one update, whole periods skipped, alternation kept
    s.stop(h);
    drain(s);
    EventLedger led;
    ACHECK(s.play(h, 2));
    led.apply(drain(s));
    s.update(10.33f);
    ev = drain(s);
    led.apply(ev);
    uint32_t loops = 0, records = 0;
    bool skipped_flag = false;
    for (auto& e : ev) {
        records++;
        if (e.kind == AnimEventKind::ClipLooped) {
            loops += e.count;
            skipped_flag |= (e.flags & kAnimEvSkipped) != 0;
        }
    }
    ACHECK(loops == 103 && skipped_flag && records < 20);
    ACHECK(led.violations == 0 && led.matches(s, h));
    ACHECK(std::fabs(s.time(h) - std::fmod(10.33f, 0.1f)) < 1e-3f);
    s.shutdown();
}

void test_once_seek_speed_switch() {
    SyntheticCharacter ch;
    AnimationSystem s;
    s.init();
    int m = s.registerModel(&ch.data);
    AnimHandle h = s.create(m);
    EventLedger led;
    // once clip: finishes exactly once
    ACHECK(s.play(h, 1, AnimPlayParams{AnimLoop::ClipDefault, 1.0f, 0.0f, 0.0f}));
    ACHECK(!s.looping(h));
    led.apply(drain(s));
    s.update(0.2f);
    auto ev = drain(s);
    led.apply(ev);
    ACHECK(describe(ev) == "B0 ");
    s.update(1.0f);
    ev = drain(s);
    led.apply(ev);
    ACHECK(describe(ev) == "E0 B1 E1 F ");
    ACHECK(s.finished(h) && std::fabs(s.normalizedTime(h) - 1.0f) < 1e-6f);
    s.update(1.0f);
    ACHECK(drain(s).empty());
    // seek back into F0: Begin with seek flag, state playing again
    ACHECK(s.seek(h, 0.2f));
    ev = drain(s);
    led.apply(ev);
    ACHECK(describe(ev) == "B0s ");
    ACHECK(s.state(h) == AnimState::Playing);
    // seek across F0's end into F1: End(seek) then Begin(seek); nothing for jumped intervals
    ACHECK(s.seek(h, 0.46f));
    ev = drain(s);
    led.apply(ev);
    ACHECK(describe(ev) == "E0s B1s ");
    // pause: clock and events stop, events stay active
    ACHECK(s.pause(h));
    s.update(5.0f);
    ACHECK(drain(s).empty() && std::fabs(s.time(h) - 0.46f) < 1e-6f && s.state(h) == AnimState::Paused);
    ACHECK(s.resume(h));
    // speed: x2 reaches the end in half the time; invalid speeds rejected
    ACHECK(!s.setSpeed(h, -1.0f) && !s.setSpeed(h, NAN) && !s.setSpeed(h, INFINITY));
    ACHECK(s.setSpeed(h, 2.0f));
    s.update(0.01f);
    ACHECK(std::fabs(s.time(h) - 0.48f) < 1e-5f);
    led.apply(drain(s));
    // switch clip mid-event: End(interrupted), then Begin(started) at the requested start time
    ACHECK(s.play(h, 0, AnimPlayParams{AnimLoop::ClipDefault, 1.0f, 0.3f, 0.0f}));
    ev = drain(s);
    led.apply(ev);
    ACHECK(describe(ev) == "E1! B3+ ");
    // invalid clip / params: rejected, state unchanged
    ACHECK(!s.play(h, 7) && !s.play(h, -1) && !s.play(h, 0, AnimPlayParams{AnimLoop::Loop, NAN, 0, 0}));
    ACHECK(!s.play(h, 0, AnimPlayParams{AnimLoop::Loop, 1, INFINITY, 0}) && s.clip(h) == 0);
    ACHECK(drain(s).empty());
    // stop ends active events; destroy of a stopped instance delivers nothing more
    ACHECK(s.stop(h));
    ev = drain(s);
    led.apply(ev);
    ACHECK(describe(ev) == "E3! ");
    ACHECK(led.violations == 0);
    // loop override on a looping clip and a once clip
    ACHECK(s.play(h, 1, AnimPlayParams{AnimLoop::Loop, 1, 0, 0}) && s.looping(h));
    ACHECK(s.play(h, 0, AnimPlayParams{AnimLoop::Once, 1, 0, 0}) && !s.looping(h));
    s.shutdown();
}

void test_handles_and_queue() {
    SyntheticCharacter ch;
    AnimationSystem s;
    AnimSystemConfig cfg;
    cfg.max_instances = 4;
    cfg.event_capacity = 8;
    ACHECK(s.init(cfg));
    int m = s.registerModel(&ch.data);
    AnimHandle hs[4];
    for (auto& h : hs) h = s.create(m);
    ACHECK(!s.create(m));  // full
    for (auto& h : hs) s.play(h, 0);
    drain(s);
    s.update(0.6f);  // 5 events per instance: the queue of 8 overflows
    ACHECK(s.stats().dropped > 0 && s.pendingEvents() == 8);
    drain(s);
    s.update(0.2f);  // t = 0.8: E2 active everywhere
    drain(s);
    // destroy with active events -> End(interrupted); the handle goes stale; slot reuse changes the id
    AnimHandle old = hs[1];
    s.destroy(old);
    auto ev = drain(s);
    ACHECK(!ev.empty() && ev[0].kind == AnimEventKind::End && (ev[0].flags & kAnimEvInterrupted) && ev[0].instance == old);
    ACHECK(!s.valid(old) && s.state(old) == AnimState::Invalid && !s.play(old, 0) && !s.seek(old, 0.1f));
    ACHECK(s.skinMatrices(old) == nullptr && s.time(old) == 0.0f && s.clip(old) == -1);
    s.destroy(old);  // double destroy: no effect
    AnimHandle again = s.create(m);
    ACHECK(again && again != old && s.valid(again) && !s.valid(old));
    ACHECK(!s.valid(AnimHandle()) && !s.valid(AnimHandle{0xFFFFFFFFu}));
    // unregistering the model destroys its instances
    s.unregisterModel(m);
    ACHECK(!s.valid(again) && !s.valid(hs[0]) && s.stats().instances == 0 && s.create(m) == AnimHandle());
    s.shutdown();
    // API calls on an uninitialised system are harmless
    AnimationSystem none;
    ACHECK(!none.create(0) && none.registerModel(&ch.data) == -1);
    none.update(1.0f);
    none.evaluate();
}

void test_crossfade_and_bones() {
    SyntheticCharacter ch;
    AnimationSystem s;
    s.init();
    int m = s.registerModel(&ch.data);
    AnimHandle a = s.create(m), ref = s.create(m);
    s.play(a, 0);
    s.play(ref, 0);
    s.update(0.3f);
    s.evaluate();
    // fade start: the first blended pose equals the outgoing clip at the same time
    ACHECK(s.play(a, 1, AnimPlayParams{AnimLoop::ClipDefault, 1.0f, 0.0f, 0.2f}) && s.fading(a));
    s.evaluate();
    float d0 = 0;
    for (uint32_t b = 0; b < ch.data.bone_count; b++)
        if (b == 0 || b == 1 || b == 2 || b == 4 || b == 5) d0 = std::fmax(d0, maxDiff(s.skinMatrices(a)[b], s.skinMatrices(ref)[b]));
    ACHECK(d0 < 1e-5f);
    s.update(0.1f);
    s.evaluate();
    std::vector<Mat34> before(s.skinMatrices(a), s.skinMatrices(a) + ch.data.bone_count);
    // new fade in the middle of a fade: starts from the current blend (no pop)
    ACHECK(s.play(a, 2, AnimPlayParams{AnimLoop::ClipDefault, 1.0f, 0.0f, 0.3f}));
    s.evaluate();
    float d1 = 0;
    for (uint32_t b : {0u, 1u, 2u, 4u, 5u}) d1 = std::fmax(d1, maxDiff(before[b], s.skinMatrices(a)[b]));
    ACHECK(d1 < 1e-5f);
    s.update(0.35f);
    ACHECK(!s.fading(a));
    s.evaluate();
    // after the fade the pose equals a plain playback of the target clip
    AnimHandle plain = s.create(m);
    s.play(plain, 2, AnimPlayParams{AnimLoop::ClipDefault, 1.0f, s.time(a), 0.0f});
    s.evaluate();
    float d2 = 0;
    for (uint32_t b : {0u, 1u, 2u, 4u, 5u}) d2 = std::fmax(d2, maxDiff(s.skinMatrices(plain)[b], s.skinMatrices(a)[b]));
    ACHECK(d2 < 1e-5f);
    // bone transforms: evaluated, static leaf on demand, animated leaf only after trackBone
    std::vector<Mat34> rm(ch.data.bone_count), rs(ch.data.bone_count);
    animtest::referenceEvaluatePose(ch.data, 2, s.time(plain), rm.data(), rs.data());
    Mat34 t;
    ACHECK(s.boneModelTransform(plain, 2, &t) && maxDiff(t, rm[2]) < 1e-5f);
    ACHECK(s.boneModelTransform(plain, 3, &t) && maxDiff(t, rm[3]) < 1e-5f);  // static leaf
    ACHECK(!s.boneModelTransform(plain, 6, &t));                              // animated, not evaluated
    ACHECK(s.trackBone(m, 6));
    ACHECK(s.boneModelTransform(plain, 6, &t) && maxDiff(t, rm[6]) < 1e-5f);
    ACHECK(!s.boneModelTransform(plain, 99, &t) && !s.boneModelTransform(plain, -1, &t));
    ACHECK(s.findBone(m, "bone4") == 4 && s.findBone(m, "nope") == -1);
    s.shutdown();
}

void test_lod_keeps_clock_and_events() {
    SyntheticCharacter ch;
    AnimationSystem s;
    s.init();
    int m = s.registerModel(&ch.data);
    AnimHandle fine = s.create(m), coarse = s.create(m), hidden = s.create(m);
    for (AnimHandle h : {fine, coarse, hidden}) s.play(h, 0);
    s.setForcedLod(coarse, 2);
    s.setLodInput(hidden, false, 0);
    drain(s);
    uint32_t coarse_samples = 0, mismatched = 0;
    std::vector<std::string> ev_fine, ev_coarse;
    for (int f = 0; f < 240; f++) {
        s.update(1.0f / 30.0f);
        s.evaluate();
        for (auto& e : drain(s)) {
            if (e.instance == fine) ev_fine.push_back(describe({e}));
            if (e.instance == coarse) ev_coarse.push_back(describe({e}));
        }
        ACHECK(s.time(fine) == s.time(coarse) && s.time(fine) == s.time(hidden));
        // when the coarse instance resamples, its pose equals the per-frame one
        if (s.stats().sampled == 2) {
            coarse_samples++;
            for (uint32_t b : {0u, 1u, 2u, 4u, 5u})
                if (maxDiff(s.skinMatrices(fine)[b], s.skinMatrices(coarse)[b]) > 1e-6f) mismatched++;
        }
    }
    ACHECK(ev_fine == ev_coarse && !ev_fine.empty());
    ACHECK(coarse_samples >= 55 && coarse_samples <= 65 && mismatched == 0);
    ACHECK(!s.poseValid(hidden) && s.skinMatrices(hidden) == nullptr);
    // Source-driven animated objects may be outside the camera frustum but still need a pose
    // for gameplay collision. Pinning them to LOD 0 must evaluate the hidden pose immediately.
    s.setForcedLod(hidden, 0);
    s.evaluate();
    ACHECK(s.poseValid(hidden) && s.lod(hidden) == 0);
    s.setForcedLod(hidden, -1);
    s.setLodInput(hidden, false, 0);
    // becoming visible samples immediately, at the current time
    s.setLodInput(hidden, true, 100.0f);
    s.evaluate();
    ACHECK(s.poseValid(hidden) && s.lod(hidden) == 0);
    // automatic thresholds with hysteresis
    AnimHandle h = s.create(m);
    s.setLodInput(h, true, 60);
    ACHECK(s.lod(h) == 0);
    s.setLodInput(h, true, 45);  // inside the band below 48: stays 0
    ACHECK(s.lod(h) == 0);
    s.setLodInput(h, true, 30);
    ACHECK(s.lod(h) == 1);
    s.setLodInput(h, true, 50);  // needs 48 * 1.15 to go back
    ACHECK(s.lod(h) == 1);
    s.setLodInput(h, true, 60);
    ACHECK(s.lod(h) == 0);
    s.setLodInput(h, true, 5);
    ACHECK(s.lod(h) == 2);
    s.setLodInput(h, true, NAN);
    ACHECK(s.lod(h) == 2);
    s.setForcedLod(h, 0);
    ACHECK(s.lod(h) == 0);
    s.setForcedLod(h, 7);  // ignored
    ACHECK(s.lod(h) == 0);
    // paused / stopped instances are not resampled every frame
    s.setForcedLod(h, -1);
    s.setLodInput(h, true, 100);
    s.play(h, 0);
    s.evaluate();
    s.pause(h);
    s.update(0.1f);
    s.evaluate();
    uint32_t sampled_paused = s.stats().sampled;
    ACHECK(sampled_paused >= 1);  // others still animate; h itself is skipped (checked below)
    s.update(0.1f);
    uint32_t before = s.stats().skipped;
    s.evaluate();
    ACHECK(s.stats().skipped >= before);
    s.shutdown();
}

// Random API sequences: no crash (ASan/UBSan), strict event alternation, ledger == activeEvents.
void test_fuzz(const CharacterData& c, const char* label, uint32_t seed, int steps) {
    // buildPose writes skin matrices only for batch-palette bones (pose.h). Other entries
    // are deliberately untouched; reading them made this check depend on previous heap contents.
    // Validate every matrix actually consumed by the renderer, including all 12 components.
    std::vector<bool> palette(c.bone_count, false);
    for(uint32_t i=0;i<c.batch_count;++i)
        for(uint32_t j=0;j<c.batches[i].palette_count;++j)palette[c.batches[i].palette[j]]=true;
    AnimationSystem s;
    AnimSystemConfig cfg;
    cfg.max_instances = 12;
    cfg.event_capacity = 4096;
    s.init(cfg);
    int m = s.registerModel(&c);
    std::vector<AnimHandle> live;
    EventLedger led;
    uint32_t rng = seed;
    auto rnd = [&]() { rng = rng * 1664525u + 1013904223u; return rng >> 8; };
    auto rf = [&](float lo, float hi) { return lo + (hi - lo) * float(rnd() % 10000) / 10000.0f; };
    int mismatches = 0;
    for (int i = 0; i < steps; i++) {
        int op = int(rnd() % 14);
        AnimHandle h = live.empty() ? AnimHandle() : live[rnd() % live.size()];
        float weird[] = {0.0f, -1.0f, NAN, INFINITY, 1e9f, 1e-7f};
        switch (op) {
            case 0: if (AnimHandle n = s.create(m)) live.push_back(n); break;
            case 1:
                if (h) {
                    s.destroy(h);
                    led.apply(drain(s));
                    if (!led.open[h.id].empty()) mismatches++;  // everything ended on destroy
                    for (size_t k = 0; k < live.size(); k++) if (live[k] == h) { live.erase(live.begin() + long(k)); break; }
                }
                break;
            case 2: {
                AnimPlayParams p;
                p.loop = AnimLoop(rnd() % 3);
                p.speed = rnd() % 8 ? rf(0, 3) : weird[rnd() % 6];
                p.start_time = rnd() % 6 ? rf(-1, 10) : weird[rnd() % 6];
                p.fade = rnd() % 2 ? rf(0, 0.5f) : 0.0f;
                s.play(h, int(rnd() % (c.anim_count + 2)) - 1, p);
                break;
            }
            case 3: s.seek(h, rnd() % 5 ? rf(-2, 12) : weird[rnd() % 6]); break;
            case 4: s.pause(h); break;
            case 5: s.resume(h); break;
            case 6: s.stop(h); break;
            case 7: s.setSpeed(h, rnd() % 5 ? rf(0, 4) : weird[rnd() % 6]); break;
            case 8: s.setLoop(h, rnd() % 2); break;
            case 9: s.setLodInput(h, rnd() % 4 != 0, rf(0, 120)); break;
            case 10: s.setForcedLod(h, int(rnd() % 6) - 2); break;
            case 11: s.evaluate(); break;
            default: s.update(rnd() % 20 ? rf(0, 0.1f) : (rnd() % 2 ? rf(0, 30) : weird[rnd() % 6])); break;
        }
        led.apply(drain(s));
        for (AnimHandle x : live) {
            if (!led.matches(s, x)) mismatches++;
            if (const Mat34* sk = s.skinMatrices(x))
                for (uint32_t b = 0; b < c.bone_count; b++)
                    if(palette[b])for (int r = 0; r < 3; r++)
                        for(int col=0;col<4;++col)
                            if (!std::isfinite(sk[b].m[r][col])) mismatches++;
            float t = s.time(x);
            if (!(t >= 0) || !std::isfinite(t)) mismatches++;
        }
    }
    printf("anim fuzz %s: %d steps, %lu live, violations %d, mismatches %d, dropped %lu\n", label, steps,
           (unsigned long)live.size(), led.violations, mismatches, (unsigned long)s.stats().dropped);
    ACHECK(led.violations == 0 && mismatches == 0 && s.stats().dropped == 0);
    s.shutdown();
}

void test_real_character(const std::string& real) {
    std::string path = real + "/chars/c2500/c2500.dsa";
    CharacterData c;
    if (loadCharacter(path.c_str(), &c) != LoadError::None) {
        printf("anim real: skipped (no %s)\n", path.c_str());
        return;
    }
    test_pose_equivalence(c, "c2500");
    test_fuzz(c, "c2500", 7, 20000);
    // 20 instances, mixed LOD, clip changes with crossfades: events consistent, poses finite
    AnimationSystem s;
    s.init();
    int m = s.registerModel(&c);
    std::vector<AnimHandle> hs;
    EventLedger led;
    for (int i = 0; i < 20; i++) {
        hs.push_back(s.create(m));
        s.play(hs.back(), i % int(c.anim_count), AnimPlayParams{AnimLoop::ClipDefault, 1.0f, 0.37f * float(i), 0.0f});
        s.setLodInput(hs.back(), i % 5 != 0, float(10 + 7 * i));
    }
    for (int f = 0; f < 900; f++) {
        if (f % 97 == 0)
            for (int i = 0; i < 20; i += 3)
                s.play(hs[size_t(i)], (f / 97 + i) % int(c.anim_count), AnimPlayParams{AnimLoop::ClipDefault, 1.0f, 0.0f, 0.25f});
        s.update(1.0f / 30.0f);
        s.evaluate();
        led.apply(drain(s));
    }
    int ok = 0;
    for (AnimHandle h : hs) ok += led.matches(s, h) ? 1 : 0;
    ACHECK(ok == 20 && led.violations == 0);
    printf("anim real: 20 instances x 900 frames, lod counts %lu/%lu/%lu/%lu, events consistent %d/20\n",
           (unsigned long)s.stats().lod_count[0], (unsigned long)s.stats().lod_count[1],
           (unsigned long)s.stats().lod_count[2], (unsigned long)s.stats().lod_count[3], ok);
    s.shutdown();
    freeCharacter(&c);
}

void test_character_world() {
    SyntheticCharacter ch;
    AnimationSystem anim;
    anim.init();
    CharacterWorld w;
    ACHECK(!w.init(nullptr) && w.init(&anim, 8, 2));
    int m = w.addModel(&ch.data, "synth");
    ACHECK(m == 0 && w.findModel("synth") == 0 && w.findModel("nope") == -1);
    // create with a transform: rotation normalised, animation instance attached
    CharTransform t;
    t.position = Vec3(1, 2, -10);
    t.rotation[1] = 2.0f;  // not unit: normalised to (0, 1, 0, 0) / ... with w = 1 -> (0, .894, 0, .447)
    t.scale = 2.0f;
    CharHandle h = w.create(m, t);
    CharTransform got;
    ACHECK(h && w.getTransform(h, &got) && std::fabs(got.rotation[1] * got.rotation[1] + got.rotation[3] * got.rotation[3] - 1) < 1e-5f);
    ACHECK(anim.valid(w.animation(h)) && w.model(h) == m && w.count() == 1);
    // invalid input is rejected and leaves the transform unchanged
    float zero_q[4] = {0, 0, 0, 0}, nan_q[4] = {NAN, 0, 0, 1};
    ACHECK(!w.setScale(h, 0) && !w.setScale(h, -1) && !w.setScale(h, NAN) && !w.setRotation(h, zero_q) &&
           !w.setRotation(h, nan_q) && !w.setPosition(h, Vec3(INFINITY, 0, 0)) && !w.setYaw(h, NAN));
    CharTransform same;
    w.getTransform(h, &same);
    ACHECK(same.scale == 2.0f && same.position.z == -10.0f);
    ACHECK(w.setYaw(h, 0.0f) && w.setScale(h, 1.0f) && w.setPosition(h, Vec3(0, 0, -5)));
    // visibility: frustum looking down -Z from the origin
    CharView v;
    v.frustum.build(Vec3(0, 1, 0), 0, 0, 1.0f, 400.0f / 240.0f, 0.1f, 80);
    v.eye = Vec3(0, 1, 0);
    v.px_per_unit = 200;
    anim.play(w.animation(h), 0);
    ACHECK(w.updateVisibility(v) == 1 && w.onScreen(h) && std::fabs(w.distance(h) - std::sqrt(26.0f)) < 1e-4f);
    ACHECK(anim.lod(w.animation(h)) == 0);  // 2 m tall at ~5 m: ~78 px
    anim.update(0.1f);
    anim.evaluate();
    CharDrawItem items[8];
    ACHECK(w.buildDrawList(items, 8) == 1 && items[0].skin == anim.skinMatrices(w.animation(h)));
    CharTransform cur;
    w.getTransform(h, &cur);
    ACHECK(maxDiff(items[0].world, transformMatrix(cur)) < 1e-6f);
    // bone world = world * bone model
    Mat34 bw, bm;
    ACHECK(w.boneWorldTransform(h, 2, &bw) && anim.boneModelTransform(w.animation(h), 2, &bm));
    ACHECK(maxDiff(bw, mul34(transformMatrix(cur), bm)) < 1e-5f);
    // behind the camera, hidden flag, draw groups
    w.setPosition(h, Vec3(0, 0, 5));
    ACHECK(w.updateVisibility(v) == 0 && !w.onScreen(h) && anim.lod(w.animation(h)) == 3 && w.buildDrawList(items, 8) == 0);
    w.setPosition(h, Vec3(0, 0, -5));
    w.setVisible(h, false);
    ACHECK(w.updateVisibility(v) == 0);
    w.setVisible(h, true);
    uint32_t g[4] = {0, 4, 0, 0};
    w.setDrawGroups(h, g);
    v.use_draw_groups = true;
    v.draw_groups[1] = 2;
    ACHECK(w.updateVisibility(v) == 0);
    v.draw_groups[1] = 6;
    ACHECK(w.updateVisibility(v) == 1);
    // far away: small on screen -> coarse animation LOD
    w.setPosition(h, Vec3(0, 0, -60));
    w.updateVisibility(v);
    ACHECK(anim.lod(w.animation(h)) == 2);
    // destroy: both handles stale; removeModel kills the rest; churn without leaks (ASan)
    AnimHandle ah = w.animation(h);
    w.destroy(h);
    ACHECK(!w.valid(h) && !anim.valid(ah) && !w.setPosition(h, Vec3(0, 0, 0)) && w.count() == 0);
    std::set<uint32_t> ids;
    for (int i = 0; i < 5000; i++) {
        CharHandle x = w.create(m);
        ACHECK(x);
        ids.insert(x.id);
        if (i % 3) w.destroy(x);
        if (w.count() >= 8)
            for (uint32_t k = 0; k < w.capacity(); k++) w.destroy(w.handleAt(k));
    }
    ACHECK(ids.size() == 5000);  // generations never repeat a live id
    CharHandle last = w.create(m);
    w.removeModel(m);
    ACHECK(!w.valid(last) && w.count() == 0 && !w.create(m));
    w.shutdown();
    anim.shutdown();
}

// The integration example: create, move/turn/scale and animate through the public API only.
void test_character_demo() {
    SyntheticCharacter ch;
    AnimationSystem anim;
    anim.init();
    CharacterWorld w;
    w.init(&anim);
    w.addModel(&ch.data, "c2500");
    examples::CharacterDemo demo;
    ACHECK(!demo.start(&w, &anim, "missing", Vec3(0, 0, 0)));
    Vec3 center(10, 0, -4);
    demo.clip_seconds = 1.0f;
    ACHECK(demo.start(&w, &anim, "c2500", center, 1.5f, 1.25f, 7));
    CharHandle h = demo.handle();
    uint32_t bad = 0;
    for (int f = 0; f < 300; f++) {
        demo.update(1.0f / 30.0f);
        anim.update(1.0f / 30.0f);
        anim.evaluate();
        CharTransform t;
        w.getTransform(h, &t);
        Vec3 d = t.position - center;
        if (std::fabs(length(d) - 1.5f) > 1e-3f || t.scale != 1.25f) bad++;
        // facing the direction of travel: model +Z rotated by the transform equals the tangent
        Mat34 m = transformMatrix(t);
        Vec3 fwd(m.m[0][2] / t.scale, m.m[1][2] / t.scale, m.m[2][2] / t.scale);
        Vec3 tangent(-std::sin(demo.angle()), 0, -std::cos(demo.angle()));
        if (dot(fwd, tangent) < 0.999f) bad++;
    }
    ACHECK(bad == 0 && demo.clipChanges() >= 10 && anim.state(w.animation(h)) == AnimState::Playing);
    ACHECK(anim.lod(w.animation(h)) == 0);  // forced full rate
    printf("anim demo: 300 frames on a 1.5 m circle, %lu clip changes, last clip id %lu\n",
           (unsigned long)demo.clipChanges(), (unsigned long)demo.currentClipId());
    demo.stop();
    ACHECK(!w.valid(h) && w.count() == 0);
}

}  // namespace


// Root motion (optional RMIX/RMOT): interpolation, clamping, the Animation API, and the loader's checks
// on a real converted character when one with root motion is given.
void test_root_motion(const std::string& real) {
    SyntheticCharacter ch;
    std::vector<dsf::CharRootMotion> index(ch.anims.size(), dsf::CharRootMotion{0, 0});
    std::vector<dsf::RootMotionSample> samples;
    index[0] = {0, 11};  // clip 0 (1.0 s): straight back along -z, turning, linear over 11 samples
    for (int k = 0; k < 11; k++) samples.push_back(dsf::RootMotionSample{{0.0f, 0.0f, -0.2f * float(k)}, 0.1f * float(k)});
    index[2] = {11, 2};  // clip 2: two samples
    samples.push_back(dsf::RootMotionSample{{0, 0, 0}, 0});
    samples.push_back(dsf::RootMotionSample{{0.5f, 0, 0}, 0});
    ch.data.root_motion = index.data();
    ch.data.root_samples = samples.data();
    ch.data.root_sample_count = uint32_t(samples.size());
    Vec3 d;
    float yaw = 0;
    const float dur0 = ch.anims[0].duration;
    ACHECK(rootMotionDelta(ch.data, 0, 0, dur0, &d, &yaw) && std::fabs(d.z + 2.0f) < 1e-5f && std::fabs(d.x) < 1e-6f &&
           std::fabs(yaw - 1.0f) < 1e-5f);
    ACHECK(rootMotionDelta(ch.data, 0, 0.25f * dur0, 0.5f * dur0, &d, &yaw) && std::fabs(d.z + 0.5f) < 1e-5f &&
           std::fabs(yaw - 0.25f) < 1e-5f);
    ACHECK(rootMotionDelta(ch.data, 0, 0.5f * dur0, 0.25f * dur0, &d) && std::fabs(d.z - 0.5f) < 1e-5f);  // backwards in time
    ACHECK(rootMotionDelta(ch.data, 0, -3, 99, &d) && std::fabs(d.z + 2.0f) < 1e-5f);                   // clamped
    ACHECK(rootMotionDelta(ch.data, 0, NAN, NAN, &d) && length(d) == 0);
    ACHECK(rootMotionDelta(ch.data, 2, 0, ch.anims[2].duration, &d) && std::fabs(d.x - 0.5f) < 1e-6f);
    ACHECK(!rootMotionDelta(ch.data, 1, 0, 1, &d) && !rootMotionDelta(ch.data, 9, 0, 1, &d));
    AnimationSystem s;
    s.init();
    int m = s.registerModel(&ch.data);
    ACHECK(s.rootMotion(m, 0, 0, dur0, &d, &yaw) && std::fabs(d.z + 2.0f) < 1e-5f);
    ACHECK(!s.rootMotion(m, 1, 0, 1, &d) && !s.rootMotion(m, -1, 0, 1, &d) && !s.rootMotion(m + 5, 0, 0, 1, &d));
    s.shutdown();
    // real character: the Hollow's backstep (701) moves backwards (-z in the model frame), the loader
    // rejects damaged root motion sections
    if (real.empty()) return;
    std::string path = real + "/chars/c2500/c2500.dsa";
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return;
    std::vector<uint8_t> file;
    fseek(f, 0, SEEK_END);
    file.resize(size_t(ftell(f)));
    fseek(f, 0, SEEK_SET);
    bool read_ok = fread(file.data(), 1, file.size(), f) == file.size();
    fclose(f);
    ACHECK(read_ok);
    CharacterData c;
    std::vector<uint8_t> copy = file;
    ACHECK(parseCharacter(copy.data(), uint32_t(copy.size()), &c) == LoadError::None);
    if (!c.root_motion) {
        printf("anim root motion real: converted without root motion (older file), loader accepts it\n");
        return;
    }
    int back = -1;
    for (uint32_t i = 0; i < c.anim_count; i++)
        if (c.anims[i].id == 701) back = int(i);
    ACHECK(back >= 0);
    if (back >= 0) {
        ACHECK(rootMotionDelta(c, uint32_t(back), 0, c.anims[back].duration, &d, &yaw));
        ACHECK(d.z < -2.3f && d.z > -2.6f && std::fabs(d.x) < 0.05f && std::fabs(yaw) < 1e-3f);
        printf("anim root motion real: c2500 701 moves %.2f m (model frame %.2f %.2f %.2f) in %.2f s\n", length(d), d.x, d.y,
               d.z, c.anims[back].duration);
    }
    dsf::FileHeader h;
    memcpy(&h, file.data(), sizeof(h));
    auto sectionOffset = [&](uint32_t type, uint32_t* entry) {
        for (uint32_t i = 0; i < h.section_count; i++) {
            dsf::SectionEntry e;
            memcpy(&e, &file[sizeof(h) + i * sizeof(e)], sizeof(e));
            if (e.type == type) {
                *entry = uint32_t(sizeof(h) + i * sizeof(e));
                return e.offset;
            }
        }
        return 0u;
    };
    auto reseal = [&](std::vector<uint8_t>* b) {
        uint32_t crc = crc32(b->data() + sizeof(h), h.meta_end - uint32_t(sizeof(h)));
        memcpy(b->data() + offsetof(dsf::FileHeader, meta_crc32), &crc, 4);
    };
    uint32_t ix_entry = 0, rm_entry = 0;
    const uint32_t ix = sectionOffset(dsf::kSecCharRootMotionIndex, &ix_entry), rm = sectionOffset(dsf::kSecCharRootMotion, &rm_entry);
    ACHECK(ix && rm);
    auto damaged = [&](auto&& fn) {
        std::vector<uint8_t> b = file;
        fn(&b);
        reseal(&b);
        CharacterData x;
        return parseCharacter(b.data(), uint32_t(b.size()), &x);
    };
    ACHECK(damaged([&](std::vector<uint8_t>* b) {  // index shorter than ANIM
               dsf::SectionEntry e;
               memcpy(&e, &(*b)[ix_entry], sizeof(e));
               e.count -= 1;
               e.size -= sizeof(dsf::CharRootMotion);
               memcpy(&(*b)[ix_entry], &e, sizeof(e));
           }) == LoadError::BadSectionTable);
    ACHECK(damaged([&](std::vector<uint8_t>* b) {  // range past RMOT
               uint32_t first = 0x7FFFFFF0u;
               memcpy(&(*b)[ix + uint32_t(back) * sizeof(dsf::CharRootMotion)], &first, 4);
           }) == LoadError::BadReference);
    ACHECK(damaged([&](std::vector<uint8_t>* b) {  // a single sample
               uint32_t one = 1;
               memcpy(&(*b)[ix + uint32_t(back) * sizeof(dsf::CharRootMotion) + 4], &one, 4);
           }) == LoadError::BadReference);
    ACHECK(damaged([&](std::vector<uint8_t>* b) {  // NaN sample
               float nan = NAN;
               memcpy(&(*b)[rm + 4], &nan, 4);
           }) == LoadError::BadReference);
}

// evaluatePoseLayered: no layer is exactly evaluatePose; a full-weight layer over the whole skeleton
// is exactly the layer clip; masked bones take the layer, the others keep the base clip.
void test_pose_layer(const CharacterData& c) {
    const uint32_t n = c.bone_count;
    std::vector<Mat34> bm(n), bs(n), lm(n), ls(n), xm(n), xs(n);
    std::vector<uint8_t> mask(n);
    ACHECK(!boneSubtreeMask(c, -1, mask.data()));
    for (uint32_t b = 0; b < n; b++) ACHECK(mask[b] == 0);
    ACHECK(boneSubtreeMask(c, 1, mask.data()));  // bones 1 -> 2 -> 3
    for (uint32_t b = 0; b < n; b++) ACHECK(mask[b] == (b >= 1 && b <= 3 ? 1 : 0));
    const float tb = 0.37f, tl = 0.21f;
    evaluatePose(c, 0, tb, bm.data(), bs.data());
    evaluatePose(c, 1, tl, lm.data(), ls.data());
    evaluatePoseLayered(c, 0, tb, 1, tl, 0.0f, mask.data(), xm.data(), xs.data());
    ACHECK(!memcmp(xm.data(), bm.data(), n * sizeof(Mat34)) && !memcmp(xs.data(), bs.data(), n * sizeof(Mat34)));
    evaluatePoseLayered(c, 0, tb, -1, tl, 1.0f, mask.data(), xm.data(), xs.data());
    ACHECK(!memcmp(xm.data(), bm.data(), n * sizeof(Mat34)));
    evaluatePoseLayered(c, 0, tb, 1, tl, 1.0f, nullptr, xm.data(), xs.data());
    ACHECK(!memcmp(xm.data(), bm.data(), n * sizeof(Mat34)));
    std::vector<uint8_t> all(n);
    ACHECK(boneSubtreeMask(c, 0, all.data()));
    evaluatePoseLayered(c, 0, tb, 1, tl, 1.0f, all.data(), xm.data(), xs.data());
    ACHECK(!memcmp(xm.data(), lm.data(), n * sizeof(Mat34)) && !memcmp(xs.data(), ls.data(), n * sizeof(Mat34)));
    evaluatePoseLayered(c, -1, tb, 1, tl, 1.0f, all.data(), xm.data(), xs.data());  // over the reference pose
    float worst = 0;
    for (uint32_t b = 0; b < n; b++) worst = std::fmax(worst, maxDiff(xm[b], lm[b]));
    ACHECK(worst < 1e-5f);
    // the upper subtree takes the layer; the other bones keep the base clip exactly
    evaluatePoseLayered(c, 0, tb, 1, tl, 1.0f, mask.data(), xm.data(), xs.data());
    for (uint32_t b = 0; b < n; b++)
        if (!mask[b]) ACHECK(!memcmp(&xm[b], &bm[b], sizeof(Mat34)));
    ACHECK(maxDiff(xm[2], bm[2]) > 1e-3f);
    // half weight lies between the two (the masked root's position, its parent being the base's)
    std::vector<Mat34> hm(n), hs(n);
    evaluatePoseLayered(c, 0, tb, 1, tl, 0.5f, mask.data(), hm.data(), hs.data());
    const float full = maxDiff(xm[2], bm[2]), half = maxDiff(hm[2], bm[2]);
    ACHECK(half > 0.2f * full && half < 0.8f * full);
    // A fade: from the pose shown last (kept by every call) to the clip's own.
    std::vector<LocalTq> from(c.anim_count ? n : 0), shown(from.size());
    PoseFade fade{from.data(), shown.data(), 1.0f};
    evaluatePoseLayered(c, 0, tb, -1, 0.0f, 0.0f, nullptr, xm.data(), xs.data(), &fade);
    ACHECK(!memcmp(xm.data(), bm.data(), n * sizeof(Mat34)));  // done: the clip alone
    from = shown;
    fade.weight = 0.0f;
    evaluatePoseLayered(c, 1, tl, -1, 0.0f, 0.0f, nullptr, xm.data(), xs.data(), &fade);
    worst = 0;
    for (uint32_t b = 0; b < n; b++) worst = std::fmax(worst, maxDiff(xm[b], bm[b]));
    ACHECK(worst < 1e-5f);  // just begun: still the old pose
    fade.weight = 0.5f;
    evaluatePoseLayered(c, 1, tl, -1, 0.0f, 0.0f, nullptr, hm.data(), hs.data(), &fade);
    ACHECK(maxDiff(hm[2], bm[2]) < maxDiff(lm[2], bm[2]) && maxDiff(hm[2], lm[2]) < maxDiff(lm[2], bm[2]));
    from = shown;  // a clip that changes during a fade goes on from the pose between the two
    fade.weight = 0.0f;
    evaluatePoseLayered(c, 0, tb, 1, tl, 1.0f, all.data(), xm.data(), xs.data(), &fade);
    worst = 0;
    for (uint32_t b = 0; b < n; b++) worst = std::fmax(worst, maxDiff(xm[b], hm[b]));
    ACHECK(worst < 1e-5f);
}

static void test_gameplay_loop_admission() {
    SyntheticCharacter fixture;
    AnimationSystem animation;ACHECK(animation.init());
    const int model=animation.registerModel(&fixture.data);ACHECK(model>=0);
    const AnimHandle live=animation.create(model),absent=animation.create(model);
    ACHECK(bool(live)&&bool(absent));
    ACHECK(ds::gameplay::playActorLoop(animation,live,0,0.18f));
    ACHECK(ds::gameplay::playActorLoop(animation,absent,0,0.18f));
    // Loading queues Begin before the visit filter is known. The sound collector
    // must reject those records too; stopping only prevents subsequent events.
    bool queued_absent=false;
    for(const auto& e:drain(animation))queued_absent|=e.instance==absent&&e.kind==AnimEventKind::Begin;
    ACHECK(queued_absent);ACHECK(animation.stop(absent));drain(animation);
    float peak=0;unsigned loops=0,started=0,absent_begin=0;
    for(int tick=0;tick<600;++tick) {
        ACHECK(ds::gameplay::playActorLoop(animation,live,0,0.18f));
        animation.update(1.f/60);
        peak=std::fmax(peak,animation.time(live));
        for(const auto& e:drain(animation)) {
            loops+=e.instance==live&&e.kind==AnimEventKind::ClipLooped;
            started+=e.instance==live&&e.kind==AnimEventKind::Begin&&(e.flags&kAnimEvStarted);
            absent_begin+=e.instance==absent&&e.kind==AnimEventKind::Begin;
        }
    }
    ACHECK(peak>0.9f&&loops>=9&&loops<=10);
    ACHECK(started==0&&absent_begin==0&&animation.state(absent)==AnimState::Stopped);
    ACHECK(ds::gameplay::playActorLoop(animation,live,1,0.18f));
    ACHECK(animation.clip(live)==1);
    ACHECK(animation.pause(live));
    ACHECK(ds::gameplay::playActorLoop(animation,live,1,0.18f));
    ACHECK(animation.state(live)==AnimState::Playing);
    ACHECK(!ds::gameplay::playActorLoop(animation,live,-1,0.18f));
    // A movement admission failure replaces a stale action with source idle;
    // if idle is missing too, the actor is stationary with its clock stopped.
    ACHECK(!ds::gameplay::playActorLocomotion(animation,live,-1,0,0.18f));
    ACHECK(animation.clip(live)==0 && animation.state(live)==AnimState::Playing);
    animation.update(.25f);ACHECK(animation.time(live)>.2f);
    ACHECK(!ds::gameplay::playActorLocomotion(animation,live,-1,-1,0.18f));
    ACHECK(animation.state(live)==AnimState::Stopped && animation.time(live)==0);
    ACHECK(ds::gameplay::playActorLocomotion(animation,live,1,0,0.18f));
    std::printf("animation gameplay loops: 600 idle requests, %u loops, no restarts or absent-actor Begin events\n",loops);
}

void runAnimationTests(const std::string& real, int* checks, int* failures) {
    SyntheticCharacter ch;
    test_pose_equivalence(ch.data, "synthetic");
    test_pose_layer(ch.data);
    test_events_basic();
    test_once_seek_speed_switch();
    test_handles_and_queue();
    test_crossfade_and_bones();
    test_lod_keeps_clock_and_events();
    test_character_world();
    test_character_demo();
    test_gameplay_loop_admission();
    test_fuzz(ch.data, "synthetic", 1, 40000);
    test_fuzz(ch.data, "synthetic", 2, 40000);
    if (!real.empty()) test_real_character(real);
    test_root_motion(real);
    *checks += g_checks;
    *failures += g_failures;
}
