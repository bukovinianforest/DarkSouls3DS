// Host tests of CompositeCharacter: one CharacterData view over a base character and up to three
// parts that share its skeleton (the player and the resident weapon class packs). Synthetic data only.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "anim_test_util.h"
#include "engine/anim/composite_character.h"

using namespace ds;
using animtest::SyntheticCharacter;

namespace {

int g_checks = 0, g_failures = 0;
#define CCHECK(cond)                                                                 \
    do {                                                                             \
        g_checks++;                                                                  \
        if (!(cond)) {                                                               \
            g_failures++;                                                            \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                            \
    } while (0)

int findClip(const CharacterData& c, uint32_t id) {
    for (uint32_t i = 0; i < c.anim_count; i++)
        if (c.anims[i].id == id) return int(i);
    return -1;
}

// A synthetic character with optional root motion and hit volumes (contiguous keys, like a whole-file load).
struct Source {
    SyntheticCharacter s;
    std::vector<dsf::CharRootMotion> rm;
    std::vector<dsf::RootMotionSample> rs;
    std::vector<dsf::CharHitVolume> hv;
    CharacterData& c() { return s.data; }

    // Clip ids become base + the synthetic id (100, 200, 300 -> base+100, ...).
    void renumber(uint32_t base) {
        for (auto& a : s.anims) a.id += base;
    }
    void addClip(uint32_t id, uint32_t frames, float speed) {
        s.addClip(id, frames, false, {SyntheticCharacter::ev(1, 0.1f, 0.2f)}, speed);
        refresh();
    }
    // Root motion for every clip: clip i walks (i + 1) * 0.5 m forward over its duration.
    void addRootMotion() {
        rm.clear();
        rs.clear();
        for (uint32_t i = 0; i < s.anims.size(); i++) {
            dsf::CharRootMotion r{};
            r.first = uint32_t(rs.size());
            r.count = 3;
            rm.push_back(r);
            for (uint32_t k = 0; k < 3; k++) {
                dsf::RootMotionSample x{};
                x.t[2] = float(k) * 0.25f * float(i + 1);
                x.yaw = 0.1f * float(k);
                rs.push_back(x);
            }
        }
        refresh();
    }
    void addHitVolume(uint16_t bone, const char* name) {
        dsf::CharHitVolume h{};
        h.bone = bone;
        h.b[1] = 1.0f;
        h.radius = 0.05f;
        snprintf(h.name, sizeof(h.name), "%s", name);
        hv.push_back(h);
        refresh();
    }
    void refresh() {
        CharacterData& d = s.data;
        d.anims = s.anims.data();
        d.anim_count = uint32_t(s.anims.size());
        d.keys = s.keys.data();
        d.key_count = uint32_t(s.keys.size());
        d.events = s.events.data();
        d.event_count = uint32_t(s.events.size());
        d.root_motion = rm.empty() ? nullptr : rm.data();
        d.root_samples = rs.empty() ? nullptr : rs.data();
        d.root_sample_count = uint32_t(rs.size());
        d.hit_volumes = hv.empty() ? nullptr : hv.data();
        d.hit_volume_count = uint32_t(hv.size());
    }
};

// `in` as one contiguous DSA-like block (keys last), the input cloneSegmentedCharacter takes.
struct Packed {
    CharacterData c;
    explicit Packed(const CharacterData& in) {
        size_t size = 0;
        auto reserve = [&](size_t bytes) { size_t at = size; size += bytes; return at; };
        const size_t info = reserve(sizeof(dsf::CharInfo)), bones = reserve(in.bone_count * sizeof(dsf::CharBone)),
                     batches = reserve(in.batch_count * sizeof(dsf::SkinBatch)),
                     anims = reserve(in.anim_count * sizeof(dsf::CharAnim)),
                     events = reserve(in.event_count * sizeof(dsf::TaeEvent)),
                     rm = reserve(in.root_motion ? in.anim_count * sizeof(dsf::CharRootMotion) : 0),
                     rs = reserve(in.root_sample_count * sizeof(dsf::RootMotionSample)),
                     hv = reserve(in.hit_volume_count * sizeof(dsf::CharHitVolume)),
                     keys = reserve(in.key_count * sizeof(dsf::AnimKey));
        auto* b = static_cast<uint8_t*>(malloc(size));
        auto put = [&](size_t at, const void* p, size_t bytes) { if (bytes) memcpy(b + at, p, bytes); };
        put(info, in.info, sizeof(dsf::CharInfo));
        put(bones, in.bones, in.bone_count * sizeof(dsf::CharBone));
        put(batches, in.batches, in.batch_count * sizeof(dsf::SkinBatch));
        put(anims, in.anims, in.anim_count * sizeof(dsf::CharAnim));
        put(events, in.events, in.event_count * sizeof(dsf::TaeEvent));
        if (in.root_motion) put(rm, in.root_motion, in.anim_count * sizeof(dsf::CharRootMotion));
        put(rs, in.root_samples, in.root_sample_count * sizeof(dsf::RootMotionSample));
        put(hv, in.hit_volumes, in.hit_volume_count * sizeof(dsf::CharHitVolume));
        put(keys, in.keys, in.key_count * sizeof(dsf::AnimKey));
        c = in;
        c.data = b;
        c.size = uint32_t(size);
        c.info = reinterpret_cast<const dsf::CharInfo*>(b + info);
        c.bones = reinterpret_cast<const dsf::CharBone*>(b + bones);
        c.batches = reinterpret_cast<const dsf::SkinBatch*>(b + batches);
        c.anims = reinterpret_cast<const dsf::CharAnim*>(b + anims);
        c.events = reinterpret_cast<const dsf::TaeEvent*>(b + events);
        c.root_motion = in.root_motion ? reinterpret_cast<const dsf::CharRootMotion*>(b + rm) : nullptr;
        c.root_samples = in.root_sample_count ? reinterpret_cast<const dsf::RootMotionSample*>(b + rs) : nullptr;
        c.hit_volumes = in.hit_volume_count ? reinterpret_cast<const dsf::CharHitVolume*>(b + hv) : nullptr;
        c.keys = reinterpret_cast<const dsf::AnimKey*>(b + keys);
    }
    ~Packed() { free(c.data); }
};

// A segmented copy of `in` (per-clip key blocks, compact where smaller), freed with freeCharacter.
struct Segmented {
    CharacterData c;
    LoadError error;
    explicit Segmented(const CharacterData& in) {
        Packed packed(in);
        error = cloneSegmentedCharacter(packed.c, &c, [](size_t n, void*) { return malloc(n); }, free, nullptr, nullptr,
                                        nullptr, true);
    }
    ~Segmented() { freeCharacter(&c); }
};

bool samePose(const CharacterData& a, int ai, const CharacterData& b, int bi) {
    std::vector<Mat34> ma(a.bone_count), sa(a.bone_count), mb(b.bone_count), sb(b.bone_count);
    if (a.bone_count != b.bone_count || ai < 0 || bi < 0) return false;
    for (float t : {0.0f, 0.04f, 0.13f, 0.5f, 0.97f}) {
        evaluatePose(a, ai, t, ma.data(), sa.data());
        evaluatePose(b, bi, t, mb.data(), sb.data());
        if (memcmp(sa.data(), sb.data(), sa.size() * sizeof(Mat34)) || memcmp(ma.data(), mb.data(), ma.size() * sizeof(Mat34)))
            return false;
    }
    return true;
}

// The fixtures: base (contiguous keys, root motion, one hit volume), part A (segmented + compact keys,
// root motion, a blade), part B (contiguous keys, no root motion).
struct Fixture {
    Source base, a_src, b;
    Segmented* a = nullptr;
    Fixture() {
        base.addRootMotion();
        base.addHitVolume(1, "WP_BASE");
        a_src.renumber(4000);
        a_src.addClip(4400, 12, 0.0f);  // constant rotations: stored compact
        a_src.addRootMotion();
        a_src.addHitVolume(2, "WP_A_0204");
        a = new Segmented(a_src.c());
        b.renumber(5000);
    }
    ~Fixture() { delete a; }
};

void compositeFindsPartClip() {
    Fixture f;
    CCHECK(f.a->error == LoadError::None);
    CompositeCharacter comp;
    const CharacterData* parts[2] = {&f.a->c, &f.b.c()};
    CCHECK(comp.build(f.base.c(), parts, 2) == LoadError::None);
    const CharacterData& v = comp.view();
    CCHECK(v.anim_count == 3 + 4 + 3);
    CCHECK(findClip(v, 100) >= 0 && findClip(v, 4100) >= 0 && findClip(v, 4400) >= 0 && findClip(v, 5300) >= 0);
    CCHECK(comp.partOfClip(uint32_t(findClip(v, 200))) == 0);
    CCHECK(comp.partOfClip(uint32_t(findClip(v, 4400))) == 1);
    CCHECK(comp.partOfClip(uint32_t(findClip(v, 5100))) == 2);
    CCHECK(comp.partOfClip(v.anim_count) == CompositeCharacter::kNoPart);
    CCHECK(comp.partCount() == 2);
    // Every clip is borrowed: the view owns no key block.
    bool all_borrowed = v.borrowed_clip_keys && v.clip_keys && v.keys;
    for (uint32_t i = 0; all_borrowed && i < v.anim_count; i++) all_borrowed = v.borrowed_clip_keys[i] == 1;
    CCHECK(all_borrowed);
    // Base-only data stays the base's.
    CCHECK(v.info == f.base.c().info && v.bones == f.base.c().bones && v.bone_count == f.base.c().bone_count);
    CCHECK(v.batches == f.base.c().batches && v.batch_count == f.base.c().batch_count);
    CCHECK(v.dummies == f.base.c().dummies && v.combat == f.base.c().combat && v.attacks == f.base.c().attacks);
    CCHECK(v.vdat == f.base.c().vdat && v.materials == f.base.c().materials && v.instances == f.base.c().instances);
}

void compositePoseEqualsPart() {
    Fixture f;
    CompositeCharacter comp;
    const CharacterData* parts[2] = {&f.a->c, &f.b.c()};
    CCHECK(comp.build(f.base.c(), parts, 2) == LoadError::None);
    const CharacterData& v = comp.view();
    const CharacterData* owners[3] = {&f.base.c(), &f.a->c, &f.b.c()};
    bool compact_seen = false;
    for (const CharacterData* o : owners)
        for (uint32_t i = 0; i < o->anim_count; i++) {
            const int vi = findClip(v, o->anims[i].id);
            CCHECK(samePose(v, vi, *o, int(i)));
            if (vi >= 0 && o->compact_clips && o->compact_clips[i].slots) {
                compact_seen = true;
                CCHECK(v.compact_clips && v.compact_clips[vi].slots == o->compact_clips[i].slots);
                CCHECK(characterClipKeys(v, uint32_t(vi)) == nullptr);
            }
        }
    CCHECK(compact_seen);  // the fixture covers the compact form
    // A base clip layered over by a part clip samples both owners' keys.
    std::vector<uint8_t> mask(v.bone_count);
    CCHECK(boneSubtreeMask(v, 4, mask.data()));
    std::vector<Mat34> m(v.bone_count), s(v.bone_count);
    evaluatePoseLayered(v, findClip(v, 100), 0.3f, findClip(v, 4400), 0.2f, 0.5f, mask.data(), m.data(), s.data());
    bool finite = true;
    for (const Mat34& x : s)
        for (int r = 0; r < 3; r++)
            for (int col = 0; col < 4; col++) finite = finite && x.m[r][col] == x.m[r][col];
    CCHECK(finite);
}

void compositeRebasesEvents() {
    Fixture f;
    CompositeCharacter comp;
    const CharacterData* parts[2] = {&f.a->c, &f.b.c()};
    CCHECK(comp.build(f.base.c(), parts, 2) == LoadError::None);
    const CharacterData& v = comp.view();
    const CharacterData* owners[3] = {&f.base.c(), &f.a->c, &f.b.c()};
    for (const CharacterData* o : owners)
        for (uint32_t i = 0; i < o->anim_count; i++) {
            const int vi = findClip(v, o->anims[i].id);
            if (vi < 0) { CCHECK(vi >= 0); continue; }
            const dsf::CharAnim& va = v.anims[vi];
            const dsf::CharAnim& oa = o->anims[i];
            CCHECK(va.event_count == oa.event_count && characterClipEvents(v, uint32_t(vi)));
            CCHECK(!memcmp(characterClipEvents(v, uint32_t(vi)), o->events + oa.first_event, oa.event_count * sizeof(dsf::TaeEvent)));
        }
    // The TAE type-1 window of part clip 4100 is the part's.
    const int vi = findClip(v, 4100), pi = findClip(f.a->c, 4100);
    const dsf::TaeEvent* ve[8];
    const dsf::TaeEvent* pe[8];
    const uint32_t vn = activeEvents(v, vi, 0.1f, ve, 8), pn = activeEvents(f.a->c, pi, 0.1f, pe, 8);
    CCHECK(vn == pn && vn > 0);
    bool window = false;
    for (uint32_t k = 0; k < vn && k < pn; k++)
        if (ve[k]->type == 1) window = ve[k]->start == pe[k]->start && ve[k]->end == pe[k]->end && pe[k]->type == 1;
    CCHECK(window);
}

void compositeRootMotion() {
    Fixture f;
    CompositeCharacter comp;
    const CharacterData* parts[2] = {&f.a->c, &f.b.c()};
    CCHECK(comp.build(f.base.c(), parts, 2) == LoadError::None);
    const CharacterData& v = comp.view();
    CCHECK(v.root_motion != nullptr);
    for (uint32_t id : {100u, 300u}) {
        Vec3 dv, db;
        float yv = 0, yb = 0;
        const int vi = findClip(v, id), bi = findClip(f.base.c(), id);
        CCHECK(rootMotionDelta(v, uint32_t(vi), 0, 1, &dv, &yv) && rootMotionDelta(f.base.c(), uint32_t(bi), 0, 1, &db, &yb));
        CCHECK(dv.x == db.x && dv.y == db.y && dv.z == db.z && yv == yb);
    }
    for (uint32_t id : {4100u, 4400u}) {  // part with RMIX/RMOT
        Vec3 dv, dp;
        float yv = 0, yp = 0;
        const int vi = findClip(v, id), pi = findClip(f.a->c, id);
        CCHECK(rootMotionDelta(v, uint32_t(vi), 0, 1, &dv, &yv) && rootMotionDelta(f.a->c, uint32_t(pi), 0, 1, &dp, &yp));
        CCHECK(dv.x == dp.x && dv.y == dp.y && dv.z == dp.z && yv == yp && dp.z != 0.0f);
    }
    Vec3 d;  // part without root motion: none for its clips
    CCHECK(!rootMotionDelta(v, uint32_t(findClip(v, 5100)), 0, 1, &d));
    // No source with root motion: none in the view.
    Source plain;
    Source other;
    other.renumber(7000);
    const CharacterData* only[1] = {&other.c()};
    CompositeCharacter none;
    CCHECK(none.build(plain.c(), only, 1) == LoadError::None);
    CCHECK(none.view().root_motion == nullptr && !rootMotionDelta(none.view(), 0, 0, 1, &d));
}

void compositeRejectsOtherSkeleton() {
    Source base, moved, fewer, tracks;
    moved.renumber(4000);
    fewer.renumber(5000);
    tracks.renumber(6000);
    moved.s.bones[3].local_t[0] += 0.5f;
    fewer.c().bone_count = 6;
    tracks.s.info.track_count = 4;
    CompositeCharacter comp;
    for (Source* bad : {&moved, &fewer, &tracks}) {
        const CharacterData* parts[1] = {&bad->c()};
        CCHECK(comp.build(base.c(), parts, 1) == LoadError::Format);
        CCHECK(comp.view().anim_count == 0 && comp.view().anims == nullptr);
    }
    const CharacterData* null_part[1] = {nullptr};
    CCHECK(comp.build(base.c(), null_part, 1) == LoadError::BadReference);
    const CharacterData* many[CompositeCharacter::kMaxParts + 1];
    for (const CharacterData*& part : many) part = &base.c();
    CCHECK(comp.build(base.c(), many, CompositeCharacter::kMaxParts + 1) == LoadError::BadReference);
}

void compositeSkipsIdenticalDuplicate() {
    // Part C repeats base clip 100 bit for bit (stored compact here, contiguous in the base), the
    // same events and root motion; its other clips are new.
    Source base, c_src;
    base.addRootMotion();
    c_src.s.anims[1].id = 6200;
    c_src.s.anims[2].id = 6300;
    c_src.addRootMotion();
    Segmented c(c_src.c());
    CCHECK(c.error == LoadError::None);
    CompositeCharacter comp;
    const CharacterData* parts[1] = {&c.c};
    CCHECK(comp.build(base.c(), parts, 1) == LoadError::None);
    const CharacterData& v = comp.view();
    CCHECK(v.anim_count == 3 + 2);
    const int vi = findClip(v, 100);
    CCHECK(vi == findClip(base.c(), 100) && comp.partOfClip(uint32_t(vi)) == 0);
    CCHECK(samePose(v, vi, base.c(), findClip(base.c(), 100)));
    CCHECK(comp.partOfClip(uint32_t(findClip(v, 6200))) == 1 && comp.partOfClip(uint32_t(findClip(v, 6300))) == 1);
    // The same pack twice: every clip of the second copy is a duplicate.
    const CharacterData* twice[2] = {&c.c, &c.c};
    CCHECK(comp.build(base.c(), twice, 2) == LoadError::None);
    CCHECK(comp.view().anim_count == 3 + 2 && comp.partOfClip(uint32_t(findClip(comp.view(), 6200))) == 1);
}

void compositeRejectsDifferingDuplicate() {
    Source base;
    base.addRootMotion();
    Source other;
    other.renumber(7000);
    CompositeCharacter comp;
    const CharacterData* good[1] = {&other.c()};
    CCHECK(comp.build(base.c(), good, 1) == LoadError::None);
    const dsf::CharAnim* before = comp.view().anims;
    const uint32_t count = comp.view().anim_count;
    for (int variant = 0; variant < 5; variant++) {
        Source d;
        d.addRootMotion();
        d.s.anims[1].id = 8200;
        d.s.anims[2].id = 8300;  // clip 100 repeats the base's id
        if (variant == 0) d.s.keys[3].q[0] ^= 1;                // one key
        if (variant == 1) d.s.events[1].end += 0.01f;           // one TAE event
        if (variant == 2) d.rs[1].t[2] += 0.01f;                // root motion
        if (variant == 3) { d.rm.clear(); d.rs.clear(); d.refresh(); }  // root motion missing
        if (variant == 4) d.s.anims[0].fps = 60.0f;             // clip header
        const CharacterData* parts[2] = {&other.c(), &d.c()};
        CCHECK(comp.build(base.c(), parts, 2) == LoadError::Format);
        CCHECK(comp.view().anims == before && comp.view().anim_count == count);
    }
    // A differing duplicate between two parts.
    Source p1, p2;
    p1.renumber(9000);
    p2.renumber(9000);
    p2.s.keys[p2.s.keys.size() - 1].t[0] ^= 2;
    const CharacterData* clash[2] = {&p1.c(), &p2.c()};
    CCHECK(comp.build(base.c(), clash, 2) == LoadError::Format);
    CCHECK(comp.view().anims == before && findClip(comp.view(), 7100) >= 0);
}

void compositeRebuildDropsRemovedPart() {
    Fixture f;
    CompositeCharacter comp;
    const CharacterData* both[2] = {&f.a->c, &f.b.c()};
    CCHECK(comp.build(f.base.c(), both, 2) == LoadError::None);
    const CharacterData* only_b[1] = {&f.b.c()};
    CCHECK(comp.build(f.base.c(), only_b, 1) == LoadError::None);
    const CharacterData& v = comp.view();
    CCHECK(findClip(v, 4100) < 0 && findClip(v, 4400) < 0 && findClip(v, 5100) >= 0);
    CCHECK(v.anim_count == 3 + 3 && comp.partCount() == 1);
    CCHECK(comp.partOfClip(uint32_t(findClip(v, 5100))) == 1);
    CCHECK(v.hit_volume_count == 1);  // the blade of part A left with it
    CCHECK(samePose(v, findClip(v, 5200), f.b.c(), findClip(f.b.c(), 5200)));
    // No parts: the base's clips, nothing else.
    CCHECK(comp.build(f.base.c(), nullptr, 0) == LoadError::None);
    CCHECK(comp.view().anim_count == f.base.c().anim_count && comp.partCount() == 0);
    for (uint32_t i = 0; i < f.base.c().anim_count; i++) {
        CCHECK(comp.view().anims[i].id == f.base.c().anims[i].id);
        CCHECK(samePose(comp.view(), int(i), f.base.c(), int(i)));
    }
    comp.reset();
    CCHECK(comp.view().anim_count == 0 && comp.view().anims == nullptr && comp.partCount() == 0);
}

void compositeFailureKeepsPreviousView() {
    Fixture f;
    CompositeCharacter comp;
    const CharacterData* parts[1] = {&f.a->c};
    CCHECK(comp.build(f.base.c(), parts, 1) == LoadError::None);
    const CharacterData before = comp.view();
    Source bad;
    bad.renumber(6000);
    bad.s.bones[0].parent = 0;
    const CharacterData* bad_parts[2] = {&f.b.c(), &bad.c()};
    CCHECK(comp.build(f.base.c(), bad_parts, 2) == LoadError::Format);
    CCHECK(!memcmp(&before, &comp.view(), sizeof(before)));
    CCHECK(comp.partCount() == 1 && comp.partOfClip(uint32_t(findClip(comp.view(), 4100))) == 1);
    CCHECK(samePose(comp.view(), findClip(comp.view(), 4100), f.a->c, findClip(f.a->c, 4100)));
    // A base without keys (released) cannot be sampled: refused, view kept.
    Source keyless;
    keyless.c().keys = nullptr;
    CCHECK(comp.build(keyless.c(), nullptr, 0) == LoadError::BadReference);
    CCHECK(!memcmp(&before, &comp.view(), sizeof(before)));
}

void compositeHitVolumesFromParts() {
    Fixture f;
    CompositeCharacter comp;
    const CharacterData* parts[2] = {&f.a->c, &f.b.c()};
    CCHECK(comp.build(f.base.c(), parts, 2) == LoadError::None);
    const CharacterData& v = comp.view();
    CCHECK(v.hit_volume_count == 2);
    int base_at = -1, blade_at = -1;
    for (uint32_t i = 0; i < v.hit_volume_count; i++) {
        if (!strcmp(v.hit_volumes[i].name, "WP_BASE")) base_at = int(i);
        if (!strcmp(v.hit_volumes[i].name, "WP_A_0204")) blade_at = int(i);
    }
    CCHECK(base_at == 0 && blade_at == 1);
    if (blade_at >= 0) CCHECK(!memcmp(&v.hit_volumes[blade_at], &f.a->c.hit_volumes[0], sizeof(dsf::CharHitVolume)));
    // A blade on a bone the shared skeleton does not have is refused.
    Source bad;
    bad.renumber(6000);
    bad.addHitVolume(uint16_t(bad.c().bone_count), "WP_BAD");
    const CharacterData* bad_parts[1] = {&bad.c()};
    CCHECK(comp.build(f.base.c(), bad_parts, 1) == LoadError::Format);
    CCHECK(comp.view().hit_volume_count == 2);
}

// Task 11a: the view borrows every source's TAE events and root-motion samples instead of copying
// them (the real c0000 view copied 177 KB of base tables): its block holds per-clip tables only, so
// its size does not grow with the sources' events or samples.
void compositeSharesBaseTables() {
    Fixture f;
    CompositeCharacter comp;
    const CharacterData* parts[2] = {&f.a->c, &f.b.c()};
    CCHECK(comp.build(f.base.c(), parts, 2) == LoadError::None);
    const CharacterData& v = comp.view();
    const CharacterData* owners[3] = {&f.base.c(), &f.a->c, &f.b.c()};
    for (const CharacterData* o : owners)
        for (uint32_t i = 0; i < o->anim_count; i++) {
            const int vi = findClip(v, o->anims[i].id);
            if (vi < 0) { CCHECK(vi >= 0); continue; }
            CCHECK(v.anims[vi].event_count == o->anims[i].event_count);
            CCHECK(characterClipEvents(v, uint32_t(vi)) == characterClipEvents(*o, i));  // the owner's, not a copy
            uint32_t vn = 0, on = 0;
            const dsf::RootMotionSample* vs = characterClipRootSamples(v, uint32_t(vi), &vn);
            const dsf::RootMotionSample* os = characterClipRootSamples(*o, i, &on);
            CCHECK(vs == os && vn == on);
        }
    // Per clip: the header, its key/compact/event/root-sample pointers, root range, two flags.
    const size_t per_clip = sizeof(dsf::CharAnim) + sizeof(CompactClipKeys) + sizeof(dsf::CharRootMotion) +
                            3 * sizeof(void*) + 2;
    CCHECK(comp.memoryBytes() <= v.anim_count * per_clip + v.hit_volume_count * sizeof(dsf::CharHitVolume) + 64);
    // A base whose clips carry 40 more events each gives a view of the same size.
    Source heavy;
    heavy.addRootMotion();
    heavy.addHitVolume(1, "WP_BASE");
    std::vector<dsf::TaeEvent> events;
    for (auto& a : heavy.s.anims) {
        const uint32_t first = uint32_t(events.size());
        for (uint32_t k = 0; k < a.event_count; k++) events.push_back(heavy.s.events[a.first_event + k]);
        for (uint32_t k = 0; k < 40; k++) events.push_back(SyntheticCharacter::ev(300 + k, 0.01f * float(k), 0.5f));
        a.first_event = first;
        a.event_count = uint32_t(events.size()) - first;
    }
    heavy.s.events = events;
    heavy.refresh();
    CompositeCharacter heavy_comp;
    CCHECK(heavy_comp.build(heavy.c(), parts, 2) == LoadError::None);
    CCHECK(heavy_comp.view().anim_count == v.anim_count && heavy_comp.memoryBytes() == comp.memoryBytes());
    const int hi = findClip(heavy_comp.view(), 200);
    CCHECK(hi >= 0 && heavy_comp.view().anims[hi].event_count == 2 + 40);  // clip 200: its two, then 40 more
    if (hi >= 0) CCHECK(characterClipEvents(heavy_comp.view(), uint32_t(hi))[41].type == 339);
}

}  // namespace

void runCompositeCharacterTests(int* checks, int* failures) {
    g_checks = g_failures = 0;
    compositeFindsPartClip();
    compositePoseEqualsPart();
    compositeRebasesEvents();
    compositeRootMotion();
    compositeRejectsOtherSkeleton();
    compositeSkipsIdenticalDuplicate();
    compositeRejectsDifferingDuplicate();
    compositeRebuildDropsRemovedPart();
    compositeFailureKeepsPreviousView();
    compositeHitVolumesFromParts();
    compositeSharesBaseTables();
    printf("composite character: %d checks, %d failures\n", g_checks, g_failures);
    *checks += g_checks;
    *failures += g_failures;
}
