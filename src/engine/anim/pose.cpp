#include "pose.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

#include "pose_kernels.h"

namespace ds {

bool buildSkeleton(const CharacterData& c, Skeleton* out) {
    *out = Skeleton();
    uint32_t n = c.bone_count;
    if (!n || !c.info) return false;
    size_t mats = sizeof(Mat34) * n * 2;
    size_t bytes = mats + sizeof(int16_t) * n * 2 + n;
    auto* block = static_cast<uint8_t*>(malloc(bytes));
    if (!block) return false;
    Skeleton s;
    s.block = block;
    s.bone_count = n;
    s.track_count = c.info->track_count;
    s.inv_bind = reinterpret_cast<Mat34*>(block);
    s.static_local = s.inv_bind + n;
    s.parent = reinterpret_cast<int16_t*>(block + mats);
    s.track = s.parent + n;
    s.flags = reinterpret_cast<uint8_t*>(s.track + n);
    for (uint32_t i = 0; i < n; i++) {
        const dsf::CharBone& b = c.bones[i];
        s.parent[i] = b.parent;
        s.track[i] = b.track;
        s.flags[i] = b.track >= 0 ? kBoneAnimated : 0;
        memcpy(s.inv_bind[i].m, b.inv_bind, sizeof(Mat34));
        s.static_local[i] = mat34FromTq(b.local_t, b.local_q);
    }
    for (uint32_t bi = 0; bi < c.batch_count; bi++)
        for (uint32_t k = 0; k < c.batches[bi].palette_count; k++) s.flags[c.batches[bi].palette[k]] |= kBoneSkin;
    for (uint32_t i = 0; i < n; i++)
        if (s.flags[i] & kBoneSkin) trackBone(&s, i);
    *out = s;
    return true;
}

void freeSkeleton(Skeleton* s) {
    free(s->block);
    *s = Skeleton();
}

uint32_t trackBone(Skeleton* s, uint32_t bone) {
    uint32_t changed = 0;
    for (int32_t b = int32_t(bone); b >= 0 && uint32_t(b) < s->bone_count; b = s->parent[b]) {
        if (s->flags[b] & kBoneEval) break;  // ancestors of an evaluated bone are evaluated
        s->flags[b] |= kBoneEval;
        changed++;
    }
    return changed;
}

uint32_t countFlag(const Skeleton& s, uint8_t flag) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < s.bone_count; i++) n += (s.flags[i] & flag) ? 1 : 0;
    return n;
}

bool sampleClip(const CharacterData& c, int clip, float time, bool loop, ClipSample* out) {
    if (clip < 0 || uint32_t(clip) >= c.anim_count || (!c.clip_keys && !c.keys)) return false;  // keys released: the model sleeps
    const dsf::CharAnim& a = c.anims[clip];
    uint32_t i0, i1;
    kernels::keyPosition(a, time, loop, &i0, &i1, &out->frac);
    const ClipKeyRows rows = characterClipRows(c,uint32_t(clip));
    out->rot0 = rows.rot + i0 * rows.rot_stride;
    out->pos0 = rows.pos + i0 * rows.pos_stride;
    out->rot1 = rows.rot + i1 * rows.rot_stride;
    out->pos1 = rows.pos + i1 * rows.pos_stride;
    out->rows = rows;
    out->trans_scale = a.trans_scale;
    return true;
}

void sampleLocals(const ClipSample& s, uint32_t track_count, LocalTq* out) {
    const float qs = 1.0f / 32767.0f;
    for (uint32_t i = 0; i < track_count; i++) {
        float q[4];
        kernels::lerpKey(s.key0(i), s.key1(i), s.frac, s.trans_scale, q, out[i].t);
        out[i].q[0] = q[0] * qs;
        out[i].q[1] = q[1] * qs;
        out[i].q[2] = q[2] * qs;
        out[i].q[3] = q[3] * qs;
    }
}

void bindLocals(const CharacterData& c, LocalTq* out) {
    for (uint32_t i = 0; i < c.bone_count; i++) {
        const dsf::CharBone& b = c.bones[i];
        if (b.track < 0) continue;
        memcpy(out[b.track].q, b.local_q, sizeof(out[b.track].q));
        memcpy(out[b.track].t, b.local_t, sizeof(out[b.track].t));
    }
}

void blendLocals(const LocalTq* a, const LocalTq* b, float w, uint32_t n, LocalTq* out) {
    for (uint32_t i = 0; i < n; i++) {
        LocalTq x = a[i], y = b[i];
        float dot = x.q[0] * y.q[0] + x.q[1] * y.q[1] + x.q[2] * y.q[2] + x.q[3] * y.q[3];
        float wb = dot < 0.0f ? -w : w;
        float wa = 1.0f - w;
        for (int k = 0; k < 4; k++) out[i].q[k] = x.q[k] * wa + y.q[k] * wb;
        for (int k = 0; k < 3; k++) out[i].t[k] = x.t[k] * wa + y.t[k] * w;
    }
}

namespace {

inline void finishBone(const Skeleton& s, uint32_t i, uint8_t fl, const Mat34& local, Mat34* model, Mat34* skin) {
    int p = s.parent[i];
    if (p >= 0) kernels::compose(model[p], local, model[i]);
    else model[i] = local;
    if (fl & kBoneSkin) kernels::compose(model[i], s.inv_bind[i], skin[i]);
}

}  // namespace

void buildPose(const Skeleton& s, const ClipSample* clip, Mat34* model, Mat34* skin) {
    for (uint32_t i = 0; i < s.bone_count; i++) {
        uint8_t fl = s.flags[i];
        if (!(fl & kBoneEval)) continue;
        int tr = s.track[i];
        if (clip && tr >= 0) {
            float q[4], t[3];
            kernels::lerpKey(clip->key0(tr), clip->key1(tr), clip->frac, clip->trans_scale, q, t);
            Mat34 local;
            kernels::tqToMat(q[0], q[1], q[2], q[3], t[0], t[1], t[2], local);
            finishBone(s, i, fl, local, model, skin);
        } else {
            finishBone(s, i, fl, s.static_local[i], model, skin);
        }
    }
}

void buildPoseLocals(const Skeleton& s, const LocalTq* locals, Mat34* model, Mat34* skin) {
    for (uint32_t i = 0; i < s.bone_count; i++) {
        uint8_t fl = s.flags[i];
        if (!(fl & kBoneEval)) continue;
        int tr = s.track[i];
        if (tr >= 0) {
            const LocalTq& l = locals[tr];
            Mat34 local;
            kernels::tqToMat(l.q[0], l.q[1], l.q[2], l.q[3], l.t[0], l.t[1], l.t[2], local);
            finishBone(s, i, fl, local, model, skin);
        } else {
            finishBone(s, i, fl, s.static_local[i], model, skin);
        }
    }
}

}  // namespace ds
