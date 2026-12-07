// Shared by the animation tests and the benchmark: a synthetic character built in memory (no game
// data needed) and the original evaluatePose kept as the reference implementation.
#pragma once

#include <cmath>
#include <cstring>
#include <vector>

#include "engine/anim/character.h"

namespace animtest {

// The pre-optimisation evaluatePose, verbatim: reference for equivalence and benchmarks.
inline void referenceEvaluatePose(const ds::CharacterData& c, int anim, float time, ds::Mat34* model, ds::Mat34* skin) {
    using namespace ds;
    const dsf::CharAnim* a = (anim >= 0 && uint32_t(anim) < c.anim_count) ? &c.anims[anim] : nullptr;
    const dsf::AnimKey* k0 = nullptr;
    const dsf::AnimKey* k1 = nullptr;
    float frac = 0.0f;
    if (a) {
        float frames = float(a->frame_count - 1);
        float f = time * a->fps;
        if (a->flags & dsf::kAnimLooping && frames > 0) f = std::fmod(f, frames) + (f < 0 ? frames : 0.0f);
        if (f < 0) f = 0;
        if (f > frames) f = frames;
        uint32_t i0 = uint32_t(f);
        uint32_t i1 = i0 + 1 < a->frame_count ? i0 + 1 : i0;
        frac = f - float(i0);
        const dsf::AnimKey* base = c.keys + a->key_offset / sizeof(dsf::AnimKey);
        k0 = base + i0 * c.info->track_count;
        k1 = base + i1 * c.info->track_count;
    }
    const float qs = 1.0f / 32767.0f;
    for (uint32_t i = 0; i < c.bone_count; i++) {
        const dsf::CharBone& b = c.bones[i];
        Mat34 local;
        if (a && b.track >= 0) {
            const dsf::AnimKey& p = k0[b.track];
            const dsf::AnimKey& n = k1[b.track];
            float q[4], t[3];
            float len = 0;
            for (int j = 0; j < 4; j++) {
                q[j] = (float(p.q[j]) + (float(n.q[j]) - float(p.q[j])) * frac) * qs;
                len += q[j] * q[j];
            }
            float inv = len > 1e-12f ? 1.0f / std::sqrt(len) : 1.0f;
            for (int j = 0; j < 4; j++) q[j] *= inv;
            for (int j = 0; j < 3; j++) t[j] = (float(p.t[j]) + (float(n.t[j]) - float(p.t[j])) * frac) * a->trans_scale;
            local = mat34FromTq(t, q);
        } else {
            local = mat34FromTq(b.local_t, b.local_q);
        }
        model[i] = b.parent >= 0 ? mul34(model[b.parent], local) : local;
        Mat34 inv_bind;
        memcpy(inv_bind.m, b.inv_bind, sizeof(inv_bind.m));
        skin[i] = mul34(model[i], inv_bind);
    }
}

inline float maxDiff(const ds::Mat34& a, const ds::Mat34& b) {
    float d = 0;
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 4; c++) d = std::fmax(d, std::fabs(a.m[r][c] - b.m[r][c]));
    return d;
}

// Seven bones: 0 root(t0) -> 1(t1) -> 2(t2) -> 3 static leaf (no palette); 0 -> 4(t3) -> 5 static (palette);
// 0 -> 6(t4) animated leaf outside the palette (like a "Nub").
// Clip 0 (id 100): looping, 1.0 s, events E0 [0,0.25) E1 [0.5,0.5] zero-length E2 [0.75,2.0) clamps
// to 1.0, E3 [0.2,0.4). Clip 1 (id 200): once, 0.5 s, events F0 [0.1,0.3) F1 [0.45,0.5].
// Clip 2 (id 300): looping, 0.1 s, event G0 [0.02,0.05) (many wraps per step).
struct SyntheticCharacter {
    std::vector<dsf::CharBone> bones;
    std::vector<dsf::SkinBatch> batches;
    std::vector<dsf::CharAnim> anims;
    std::vector<dsf::AnimKey> keys;
    std::vector<dsf::TaeEvent> events;
    dsf::CharInfo info{};
    ds::CharacterData data;

    static dsf::TaeEvent ev(uint32_t type, float s, float e) {
        dsf::TaeEvent x{};
        x.type = type;
        x.start = s;
        x.end = e;
        x.param_size = 20;
        for (int i = 0; i < 16; i++) x.params[i] = uint8_t(type + i);
        return x;
    }

    void addClip(uint32_t id, uint32_t frames, bool loop, std::vector<dsf::TaeEvent> evs, float speed_rad) {
        dsf::CharAnim a{};
        a.id = id;
        a.frame_count = frames;
        a.flags = loop ? dsf::kAnimLooping : 0;
        a.fps = 30.0f;
        a.duration = float(frames - 1) / 30.0f;
        a.trans_scale = 1.0f / 4096.0f;
        a.key_offset = uint32_t(keys.size() * sizeof(dsf::AnimKey));
        a.first_event = uint32_t(events.size());
        a.event_count = uint32_t(evs.size());
        for (auto& e : evs) events.push_back(e);
        for (uint32_t f = 0; f < frames; f++)
            for (uint32_t t = 0; t < info.track_count; t++) {
                float ang = speed_rad * float(f) * (1.0f + 0.3f * float(t));
                float ax[3] = {t % 2 ? 1.0f : 0.0f, t % 2 ? 0.0f : 1.0f, 0.3f};
                float n = std::sqrt(ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2]);
                dsf::AnimKey k{};
                float s = std::sin(ang * 0.5f);
                for (int j = 0; j < 3; j++) k.q[j] = int16_t(std::lround(ax[j] / n * s * 32767.0f));
                k.q[3] = int16_t(std::lround(std::cos(ang * 0.5f) * 32767.0f));
                k.t[0] = int16_t(t == 0 ? 0 : 1200);
                k.t[1] = int16_t(t == 0 ? 3000 + 10 * f : 400);
                k.t[2] = int16_t(-200 * int(t));
                keys.push_back(k);
            }
        anims.push_back(a);
    }

    SyntheticCharacter() {
        const int16_t parents[7] = {-1, 0, 1, 2, 0, 4, 0};
        const int16_t tracks[7] = {0, 1, 2, -1, 3, -1, 4};
        info.track_count = 5;
        for (int i = 0; i < 7; i++) {
            dsf::CharBone b{};
            b.parent = parents[i];
            b.track = tracks[i];
            b.local_q[3] = 1.0f;
            b.local_t[0] = i ? 0.1f * float(i) : 0.0f;
            b.local_t[1] = i ? 0.2f : 1.0f;
            // inverse bind = inverse of the reference model transform (pure translations here)
            float tx = 0, ty = 0;
            for (int j = i; j >= 0; j = parents[j]) {
                tx += j ? 0.1f * float(j) : 0.0f;
                ty += j ? 0.2f : 1.0f;
            }
            float ib[12] = {1, 0, 0, -tx, 0, 1, 0, -ty, 0, 0, 1, 0};
            memcpy(b.inv_bind, ib, sizeof(ib));
            snprintf(b.name, sizeof(b.name), "bone%d", i);
            bones.push_back(b);
        }
        dsf::SkinBatch sb{};
        const uint16_t pal[5] = {0, 1, 2, 4, 5};
        sb.palette_count = 5;
        memcpy(sb.palette, pal, sizeof(pal));
        batches.push_back(sb);
        addClip(100, 31, true, {ev(1, 0.0f, 0.25f), ev(2, 0.5f, 0.5f), ev(3, 0.75f, 2.0f), ev(4, 0.2f, 0.4f)}, 0.05f);
        addClip(200, 16, false, {ev(10, 0.1f, 0.3f), ev(11, 0.45f, 0.5f)}, 0.08f);
        addClip(300, 4, true, {ev(20, 0.02f, 0.05f)}, 0.2f);
        info.bone_count = uint32_t(bones.size());
        info.radius = 1.0f;
        data.info = &info;
        data.bones = bones.data();
        data.bone_count = uint32_t(bones.size());
        data.batches = batches.data();
        data.batch_count = uint32_t(batches.size());
        data.anims = anims.data();
        data.anim_count = uint32_t(anims.size());
        data.keys = keys.data();
        data.key_count = uint32_t(keys.size());
        data.events = events.data();
        data.event_count = uint32_t(events.size());
    }
    SyntheticCharacter(const SyntheticCharacter&) = delete;
};

}  // namespace animtest
