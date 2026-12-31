// One CharacterData over a base character and up to kMaxParts parts that share its skeleton (the
// player c0000 plus the resident weapon class packs), so code that takes one character sees every
// clip. Platform independent (host-tested); pure table assembly, no float arithmetic.
#pragma once

#include <cstdint>

#include "character.h"

namespace ds {

// view() holds copies of the clip headers (anims) and hit volumes of the base followed by the parts,
// and per-clip pointers into the owners' storage: keys (contiguous keys, segmented blocks or compact
// clips, every clip marked borrowed), TAE events (clip_events) and root-motion samples
// (clip_root_samples, with root_motion[i].count); it has no flat events or root_samples arrays, so
// read its clips through characterClipEvents / characterClipRootSamples. Everything else (info,
// bones, geometry, materials, textures, instances, object action, dummies and combat data) is the
// base's. Its block holds per-clip tables only (about 90 bytes a clip), whatever the event count.
//
// Ownership: the base and the parts keep their keys, events and root samples and stay loaded (and
// unchanged: no releaseCharacterUploadData, which moves the core block) until the view is rebuilt
// without them or reset. Never pass view() to freeCharacter, releaseCharacterKeys,
// adoptCharacterKeys, releaseCharacterUploadData or build() as a source: its tables belong to this
// object.
class CompositeCharacter {
public:
    static constexpr uint32_t kMaxParts = 12;         // two hands + ten pinned (a two-handed guard, a map's clips, Solaire, a spell cast, a ring's rolls, the warp, stones, binoculars, reactions, a death)
    static constexpr uint32_t kNoPart = 0xFFFFFFFFu;  // partOfClip of a clip the view does not have

    CompositeCharacter() = default;
    CompositeCharacter(const CompositeCharacter&) = delete;
    CompositeCharacter& operator=(const CompositeCharacter&) = delete;
    ~CompositeCharacter() { reset(); }

    // Builds the view of `base` and parts[0..part_count). Each part must have the base's skeleton
    // (bone count, track count and BONE bytes) and hit volumes on its bones; a clip id that an earlier
    // owner (base, then parts in order) already has is skipped when both clips are identical (header,
    // decoded keys, TAE events, root motion) and refused otherwise. Every clip of every source must
    // have keys. A part pointer equal to the base or an earlier part adds nothing. Event and root-motion
    // ranges are referenced only for the clips the view takes. Errors: BadReference (null part,
    // part_count > kMaxParts, a source without info, bones or keys, or a source that is a view), Format (skeleton, hit volume or
    // duplicate clip mismatch), OutOfMemory. On error the previous view stays as it was. The only
    // allocation: one block per successful build.
    LoadError build(const CharacterData& base, const CharacterData* const* parts, uint32_t part_count);
    const CharacterData& view() const { return view_; }  // the base's clips alone when part_count == 0
    // Owner of view clip `anim`: 0 base, 1..partCount() the part at parts[n - 1]; kNoPart if out of range.
    uint32_t partOfClip(uint32_t anim) const;
    uint32_t partCount() const { return part_count_; }
    // Bytes of the one block holding the view's own tables (0 when empty).
    uint32_t memoryBytes() const { return block_bytes_; }
    // Frees the tables; view() becomes empty.
    void reset();

private:
    CharacterData view_{};
    void* block_ = nullptr;           // every table of view_ below that is not the base's
    const uint8_t* part_of_ = nullptr;  // anim_count entries
    uint32_t part_count_ = 0;
    uint32_t block_bytes_ = 0;
};

}  // namespace ds
