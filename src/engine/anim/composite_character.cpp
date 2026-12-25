#include "composite_character.h"

#include <cstdlib>
#include <cstring>

namespace ds {
namespace {

bool sameBits(float a, float b) {
    uint32_t x, y;
    memcpy(&x, &a, sizeof(x));
    memcpy(&y, &b, sizeof(y));
    return x == y;
}

bool clipHasKeys(const CharacterData& c, uint32_t anim) {
    if (c.compact_clips && c.compact_clips[anim].slots) return true;
    return c.clip_keys ? c.clip_keys[anim] != nullptr : c.keys != nullptr;
}

// What sampling a clip of `c` needs: info, bones, keys, and event / root motion ranges inside their arrays
// (a loaded character, not another view).
LoadError checkSource(const CharacterData& c) {
    if (c.clip_events || c.clip_root_samples) return LoadError::BadReference;  // a view: its sources may go
    if (!c.info || !c.bones || (c.anim_count && !c.anims) || (c.event_count && !c.events) ||
        (c.hit_volume_count && !c.hit_volumes) || (c.root_motion && c.root_sample_count && !c.root_samples))
        return LoadError::BadReference;
    for (uint32_t i = 0; i < c.anim_count; i++) {
        const dsf::CharAnim& a = c.anims[i];
        if (!clipHasKeys(c, i) || uint64_t(a.first_event) + a.event_count > c.event_count) return LoadError::BadReference;
        if (c.root_motion && uint64_t(c.root_motion[i].first) + c.root_motion[i].count > c.root_sample_count)
            return LoadError::BadReference;
    }
    return LoadError::None;
}

// The part shares the base's skeleton and its hit volumes sit on bones of it.
LoadError checkPart(const CharacterData& base, const CharacterData& p) {
    if (p.bone_count != base.bone_count || p.info->bone_count != base.info->bone_count ||
        p.info->track_count != base.info->track_count ||
        memcmp(p.bones, base.bones, size_t(base.bone_count) * sizeof(dsf::CharBone)))
        return LoadError::Format;
    for (uint32_t i = 0; i < p.hit_volume_count; i++)
        if (p.hit_volumes[i].bone >= base.bone_count) return LoadError::Format;
    return LoadError::None;
}

// Clips with the same header, decoded keys (any storage form), TAE events and root motion.
bool sameClip(const CharacterData& a, uint32_t ai, const CharacterData& b, uint32_t bi) {
    const dsf::CharAnim& x = a.anims[ai];
    const dsf::CharAnim& y = b.anims[bi];
    if (x.frame_count != y.frame_count || x.flags != y.flags || !sameBits(x.fps, y.fps) ||
        !sameBits(x.duration, y.duration) || !sameBits(x.trans_scale, y.trans_scale) || x.event_count != y.event_count ||
        a.info->track_count != b.info->track_count)
        return false;
    if (x.event_count && memcmp(characterClipEvents(a, ai), characterClipEvents(b, bi), size_t(x.event_count) * sizeof(dsf::TaeEvent)))
        return false;
    uint32_t na = 0, nb = 0;
    const dsf::RootMotionSample* sa = characterClipRootSamples(a, ai, &na);
    const dsf::RootMotionSample* sb = characterClipRootSamples(b, bi, &nb);
    if (na != nb || (na && memcmp(sa, sb, size_t(na) * sizeof(dsf::RootMotionSample)))) return false;
    const ClipKeyRows ka = characterClipRows(a, ai), kb = characterClipRows(b, bi);
    for (uint32_t f = 0; f < x.frame_count; f++)
        for (uint32_t t = 0; t < ka.tracks; t++) {
            const KeyRef p = clipFrameKey(ka, f, t), q = clipFrameKey(kb, f, t);
            if (p.q[0] != q.q[0] || p.q[1] != q.q[1] || p.q[2] != q.q[2] || p.q[3] != q.q[3] || p.t[0] != q.t[0] ||
                p.t[1] != q.t[1] || p.t[2] != q.t[2])
                return false;
        }
    return true;
}

// The first clip with `id` before clip `anim` of source `src` (0 base, k = parts[k - 1]), in source
// order: base clips first, then each part's. False when clip `anim` itself is the first.
bool earlierClip(const CharacterData* const* sources, uint32_t src, uint32_t anim, uint32_t id, uint32_t* owner,
                 uint32_t* index) {
    for (uint32_t s = 0; s <= src; s++) {
        const CharacterData& c = *sources[s];
        const uint32_t end = s == src ? anim : c.anim_count;
        for (uint32_t i = 0; i < end; i++)
            if (c.anims[i].id == id) {
                *owner = s;
                *index = i;
                return true;
            }
    }
    return false;
}

// A source pointer already listed earlier adds nothing (the same pack passed twice).
bool repeatedSource(const CharacterData* const* sources, uint32_t src) {
    for (uint32_t s = 0; s < src; s++)
        if (sources[s] == sources[src]) return true;
    return false;
}

size_t take(size_t* offset, uint64_t bytes, size_t align) {
    *offset = (*offset + align - 1) & ~(align - 1);
    const size_t at = *offset;
    *offset += size_t(bytes);
    return at;
}

}  // namespace

LoadError CompositeCharacter::build(const CharacterData& base, const CharacterData* const* parts, uint32_t part_count) {
    if (part_count > kMaxParts || (part_count && !parts)) return LoadError::BadReference;
    const CharacterData* sources[kMaxParts + 1] = {&base};
    for (uint32_t p = 0; p < part_count; p++) {
        if (!parts[p]) return LoadError::BadReference;
        sources[p + 1] = parts[p];
    }
    const uint32_t source_count = part_count + 1;
    for (uint32_t s = 0; s < source_count; s++) {
        const LoadError e = checkSource(*sources[s]);
        if (e != LoadError::None) return e;
        if (s) {
            const LoadError f = checkPart(base, *sources[s]);
            if (f != LoadError::None) return f;
        }
    }
    // Pass 1: which clips the view takes, table sizes; a differing duplicate refuses the build.
    uint64_t clips = 0, hits = 0;
    bool any_root_motion = false, any_compact = false;
    for (uint32_t s = 0; s < source_count; s++) {
        const CharacterData& c = *sources[s];
        if (s && repeatedSource(sources, s)) continue;
        hits += c.hit_volume_count;
        for (uint32_t i = 0; i < c.anim_count; i++) {
            uint32_t owner = 0, index = 0;
            if (s && earlierClip(sources, s, i, c.anims[i].id, &owner, &index)) {
                if (!sameClip(*sources[owner], index, c, i)) return LoadError::Format;
                continue;
            }
            // Tables only for the clips the view takes.
            uint32_t samples = 0;
            characterClipRootSamples(c, i, &samples);
            clips++;
            any_root_motion = any_root_motion || samples;
            any_compact = any_compact || (c.compact_clips && c.compact_clips[i].slots);
        }
    }
    // Every count fits in uint32 and the block in a 32-bit size_t (one entry is at most 48 bytes).
    if (clips > 0x00FFFFFFu || hits > 0x00FFFFFFu) return LoadError::BadReference;
    const bool own_hits = hits != base.hit_volume_count;
    size_t size = 0;
    const size_t at_keys = take(&size, clips * sizeof(const dsf::AnimKey*), alignof(const dsf::AnimKey*));
    const size_t at_compact = take(&size, any_compact ? clips * sizeof(CompactClipKeys) : 0, alignof(CompactClipKeys));
    const size_t at_anims = take(&size, clips * sizeof(dsf::CharAnim), alignof(dsf::CharAnim));
    const size_t at_events = take(&size, clips * sizeof(const dsf::TaeEvent*), alignof(const dsf::TaeEvent*));
    const size_t at_rm = take(&size, any_root_motion ? clips * sizeof(dsf::CharRootMotion) : 0, alignof(dsf::CharRootMotion));
    const size_t at_rs = take(&size, any_root_motion ? clips * sizeof(const dsf::RootMotionSample*) : 0,
                              alignof(const dsf::RootMotionSample*));
    const size_t at_hits = take(&size, own_hits ? hits * sizeof(dsf::CharHitVolume) : 0, alignof(dsf::CharHitVolume));
    const size_t at_borrowed = take(&size, clips, 1);
    const size_t at_part = take(&size, clips, 1);
    auto* block = static_cast<uint8_t*>(malloc(size ? size : 1));
    if (!block) return LoadError::OutOfMemory;

    // Pass 2: fill the fresh tables.
    auto* clip_keys = reinterpret_cast<const dsf::AnimKey**>(block + at_keys);
    auto* compact = any_compact ? reinterpret_cast<CompactClipKeys*>(block + at_compact) : nullptr;
    auto* anims = reinterpret_cast<dsf::CharAnim*>(block + at_anims);
    auto* clip_events = reinterpret_cast<const dsf::TaeEvent**>(block + at_events);
    auto* rm = any_root_motion ? reinterpret_cast<dsf::CharRootMotion*>(block + at_rm) : nullptr;
    auto* clip_samples = any_root_motion ? reinterpret_cast<const dsf::RootMotionSample**>(block + at_rs) : nullptr;
    auto* hv = own_hits ? reinterpret_cast<dsf::CharHitVolume*>(block + at_hits) : nullptr;
    uint8_t* borrowed = block + at_borrowed;
    uint8_t* part_of = block + at_part;
    uint32_t n = 0, event_base = 0, hit_n = 0;
    uint64_t logical_keys = 0;
    for (uint32_t s = 0; s < source_count; s++) {
        const CharacterData& c = *sources[s];
        if (s && repeatedSource(sources, s)) continue;
        for (uint32_t i = 0; i < c.anim_count; i++) {
            uint32_t owner = 0, index = 0;
            if (s && earlierClip(sources, s, i, c.anims[i].id, &owner, &index)) continue;
            const dsf::CharAnim& a = c.anims[i];
            anims[n] = a;
            anims[n].first_event = event_base;  // a running count; the events stay where clip_events points
            clip_events[n] = characterClipEvents(c, i);
            event_base += a.event_count;
            clip_keys[n] = c.clip_keys ? c.clip_keys[i] : c.keys + c.anims[i].key_offset / sizeof(dsf::AnimKey);
            if (compact) compact[n] = c.compact_clips ? c.compact_clips[i] : CompactClipKeys();
            if (rm) {
                uint32_t samples = 0;
                clip_samples[n] = characterClipRootSamples(c, i, &samples);
                rm[n] = {0, samples};
            }
            borrowed[n] = 1;
            part_of[n] = uint8_t(s);
            logical_keys += uint64_t(a.frame_count) * base.info->track_count;
            n++;
        }
        if (hv && c.hit_volume_count) {
            memcpy(hv + hit_n, c.hit_volumes, size_t(c.hit_volume_count) * sizeof(dsf::CharHitVolume));
            hit_n += c.hit_volume_count;
        }
    }

    CharacterData v = base;  // geometry, materials, textures, instances, object action, dummies, combat
    v.anims = anims;
    v.anim_count = n;
    // Events and root-motion samples stay in their owners' storage: per-clip pointers only.
    v.events = nullptr;
    v.event_count = 0;
    v.clip_events = clip_events;
    v.root_motion = rm;
    v.root_samples = nullptr;
    v.root_sample_count = 0;
    v.clip_root_samples = clip_samples;
    if (hv) {
        v.hit_volumes = hv;
        v.hit_volume_count = hit_n;
    }
    v.clip_keys = clip_keys;
    v.compact_clips = compact;
    v.clip_channels = nullptr;  // the clips are bound already
    v.borrowed_clip_keys = borrowed;
    v.release_clip_keys = nullptr;
    v.keys = n ? clip_keys[0] : nullptr;  // non-null: the clips have keys (segmented characters do the same)
    v.key_count = logical_keys > 0xFFFFFFFFu ? 0xFFFFFFFFu : uint32_t(logical_keys);

    free(block_);  // the previous view's tables, only now that the new view is complete
    block_ = block;
    view_ = v;
    part_of_ = part_of;
    part_count_ = part_count;
    block_bytes_ = uint32_t(size);
    return LoadError::None;
}

uint32_t CompositeCharacter::partOfClip(uint32_t anim) const {
    return anim < view_.anim_count ? part_of_[anim] : kNoPart;
}

void CompositeCharacter::reset() {
    free(block_);
    block_ = nullptr;
    view_ = CharacterData();
    part_of_ = nullptr;
    part_count_ = 0;
    block_bytes_ = 0;
}

}  // namespace ds
