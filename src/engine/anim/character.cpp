#include "character.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <type_traits>

#include "../core/finite.h"
#include "pose_kernels.h"

namespace ds {

namespace {

struct View {
    const uint8_t* data = nullptr;
    uint32_t size = 0, count = 0;
    bool present = false;
};

View section(const uint8_t* buf, const dsf::SectionEntry* table, uint32_t n, uint32_t type) {
    View v;
    for (uint32_t i = 0; i < n; i++)
        if (table[i].type == type) {
            v.data = buf + table[i].offset;
            v.size = table[i].size;
            v.count = table[i].count;
            v.present = true;
        }
    return v;
}

template <typename T>
bool bind(const View& v, const T** p, uint32_t* n) {
    if (!v.present || uint64_t(v.count) * sizeof(T) != v.size) return false;
    *p = reinterpret_cast<const T*>(v.data);
    *n = v.count;
    return true;
}

bool finiteRange(float x, float lo, float hi) { return isFinite(x) && x > lo && x < hi; }

constexpr uint32_t kRotBytes=4*sizeof(int16_t),kPosBytes=3*sizeof(int16_t);
// Both channels' slots, padded to one rotation.
constexpr uint32_t compactSlotBytes(uint32_t tracks) { return (2u*tracks*sizeof(uint16_t)+7u)&~7u; }
uint64_t compactBytes(uint32_t frames,uint32_t tracks,uint32_t rot_constant,uint32_t pos_constant) {
    return compactSlotBytes(tracks)+(uint64_t(rot_constant)+uint64_t(frames)*(tracks-rot_constant))*kRotBytes+
           (uint64_t(pos_constant)+uint64_t(frames)*(tracks-pos_constant))*kPosBytes;
}
bool compactInFile(const CharacterData& c,uint32_t anim) { return c.clip_channels && (c.anims[anim].flags&dsf::kAnimCompactKeys); }
// The bytes of clip `anim` in the KEYS section of its file.
uint64_t clipFileBytes(const CharacterData& c,uint32_t anim) {
    const uint32_t frames=c.anims[anim].frame_count,tracks=c.info->track_count;
    if(!compactInFile(c,anim))return uint64_t(frames)*tracks*sizeof(dsf::AnimKey);
    return compactBytes(frames,tracks,tracks-c.clip_channels[anim].rot_animated,tracks-c.clip_channels[anim].pos_animated);
}
// A compact block as the runtime reads it (the layout of writeCompactClip).
CompactClipKeys compactView(const uint8_t* block,uint32_t frames,uint32_t tracks,dsf::CharClipChannels n) {
    const auto* rot_constants=reinterpret_cast<const int16_t*>(block+compactSlotBytes(tracks));
    const int16_t* rot_rows=rot_constants+size_t(tracks-n.rot_animated)*4;
    const int16_t* pos_constants=rot_rows+size_t(frames)*n.rot_animated*4;
    return {reinterpret_cast<const uint16_t*>(block),rot_constants,rot_rows,pos_constants,
            pos_constants+size_t(tracks-n.pos_animated)*3,n.rot_animated,n.pos_animated};
}
// Every slot of a compact block names a constant or an animated track it has.
bool validCompactBlock(const uint8_t* block,uint32_t tracks,dsf::CharClipChannels n) {
    const auto* slots=reinterpret_cast<const uint16_t*>(block);
    for(uint32_t t=0;t<2*tracks;++t) {
        const uint32_t animated=t<tracks?n.rot_animated:n.pos_animated,slot=slots[t]&uint16_t(kConstantKeySlot-1);
        if(slot>=(slots[t]&kConstantKeySlot?tracks-animated:animated))return false;
    }
    return true;
}
// The clips of a whole compact file held in one block: views into its own keys, for the readers of clip_keys-less data.
bool bindFileClips(CharacterData& c) {
    if(!c.clip_channels || !c.anim_count)return true;
    auto* compact=const_cast<CompactClipKeys*>(c.compact_clips);
    if(!compact)compact=static_cast<CompactClipKeys*>(malloc(size_t(c.anim_count)*sizeof(*compact)));
    if(!compact)return false;
    const auto* keys=reinterpret_cast<const uint8_t*>(c.keys);
    for(uint32_t i=0;i<c.anim_count;++i)
        compact[i]=compactInFile(c,i)?compactView(keys+c.anims[i].key_offset,c.anims[i].frame_count,c.info->track_count,c.clip_channels[i]):CompactClipKeys();
    c.compact_clips=compact;return true;
}

// The KEYS section of a file read without it (loadSegmentedCharacter): the buffer holds every other
// byte of the file, so a section behind the keys starts `size` bytes earlier in it.
struct KeyGap {
    uint32_t offset = 0, size = 0;
};

// parseCharacter, or with `gap` the same checks on a buffer without the KEYS bytes. The caller then
// checks meta_crc32 itself (it covers the keys) and c.keys is null; c.key_count is set.
LoadError parseCharacterIn(uint8_t* buf, uint32_t size, CharacterData* out, const KeyGap* gap) {
    if (size < sizeof(dsf::FileHeader)) return LoadError::Truncated;
    dsf::FileHeader h;
    memcpy(&h, buf, sizeof(h));
    const uint64_t file_size = uint64_t(size) + (gap ? gap->size : 0);
    if (h.magic != dsf::kCharMagic) return LoadError::BadMagic;
    const bool compact = h.version & dsf::kCharCompactKeys;
    h.version = uint16_t(h.version & ~dsf::kCharCompactKeys);
    if (h.version != dsf::kCharVersion && h.version != dsf::kCharWearableVersion) return LoadError::BadVersion;
    if (h.file_size != file_size || h.header_size != sizeof(h) || h.section_table_offset != sizeof(h)) return LoadError::Truncated;
    uint64_t table_end = sizeof(h) + uint64_t(h.section_count) * sizeof(dsf::SectionEntry);
    if (h.section_count > 64 || table_end > h.meta_end || h.meta_end > file_size) return LoadError::BadSectionTable;
    if (!gap && crc32(buf + sizeof(h), h.meta_end - sizeof(h)) != h.meta_crc32) return LoadError::CrcMismatch;
    const auto* table = reinterpret_cast<const dsf::SectionEntry*>(buf + sizeof(h));
    for (uint32_t i = 0; i < h.section_count; i++)
        if (table[i].offset % 4 || table[i].offset < table_end || uint64_t(table[i].offset) + table[i].size > h.meta_end)
            return LoadError::BadSectionTable;
    uint32_t n = h.section_count;
    dsf::SectionEntry moved[64];
    if (gap) {
        // Only the gap's own KEYS entry may touch it; every other section keeps its bytes, shifted.
        const uint64_t gap_end = uint64_t(gap->offset) + gap->size;
        if (gap->offset < table_end || gap_end > h.meta_end || gap->size % sizeof(dsf::AnimKey)) return LoadError::BadSectionTable;
        for (uint32_t i = 0; i < n; i++) {
            moved[i] = table[i];
            const bool keys = table[i].type == dsf::kSecCharKeys && table[i].offset == gap->offset && table[i].size == gap->size;
            if (!keys && table[i].offset < gap_end && uint64_t(table[i].offset) + table[i].size > gap->offset)
                return LoadError::BadSectionTable;
            if (!keys && table[i].offset >= gap_end) moved[i].offset -= gap->size;
        }
        table = moved;
    }
    CharacterData c;
    c.format_version = h.version;
    c.data = buf;
    c.size = size;
    uint32_t info_n = 0;
    View vdat = section(buf, table, n, dsf::kSecCharVertexData);
    View keys = section(buf, table, n, dsf::kSecCharKeys);
    if (!bind(section(buf, table, n, dsf::kSecCharInfo), &c.info, &info_n) || info_n != 1 ||
        !bind(section(buf, table, n, dsf::kSecCharBones), &c.bones, &c.bone_count) ||
        !bind(section(buf, table, n, dsf::kSecCharTextures), &c.textures, &c.texture_count) ||
        !bind(section(buf, table, n, dsf::kSecCharMaterials), &c.materials, &c.material_count) ||
        !bind(section(buf, table, n, dsf::kSecCharBatches), &c.batches, &c.batch_count) ||
        !bind(section(buf, table, n, dsf::kSecCharAnims), &c.anims, &c.anim_count) ||
        !bind(section(buf, table, n, dsf::kSecCharEvents), &c.events, &c.event_count) ||
        !bind(section(buf, table, n, dsf::kSecCharInstances), &c.instances, &c.instance_count) || !vdat.present ||
        !keys.present || keys.size != keys.count * sizeof(dsf::AnimKey))
        return LoadError::MissingSection;
    if (gap && (keys.data != buf + gap->offset || keys.size != gap->size)) return LoadError::BadSectionTable;
    c.vdat = vdat.data;
    c.vdat_size = vdat.size;
    c.keys = gap ? nullptr : reinterpret_cast<const dsf::AnimKey*>(keys.data);
    c.key_count = keys.count;
    const dsf::CharInfo& in = *c.info;
    if (compact) {
        uint32_t count = 0;
        if (!bind(section(buf, table, n, dsf::kSecCharClipChannels), &c.clip_channels, &count) || count != c.anim_count)
            return LoadError::MissingSection;
    }
    if (in.bone_count != c.bone_count || in.track_count > c.bone_count || in.vertex_bytes > c.vdat_size ||
        in.vertex_bytes % 16 || reinterpret_cast<uintptr_t>(c.vdat) % 4)
        return LoadError::BadReference;
    for (uint32_t i = 0; i < c.bone_count; i++) {
        const auto& b = c.bones[i];
        if (b.parent >= int32_t(i) || b.track >= int32_t(in.track_count)) return LoadError::BadReference;
    }
    for (uint32_t i = 0; i < c.texture_count; i++) {
        const auto& t = c.textures[i];
        if (t.width < 8 || t.height < 8 || t.width > 1024 || t.height > 1024 || t.file[sizeof(t.file) - 1])
            return LoadError::BadReference;
    }
    for (uint32_t i = 0; i < c.material_count; i++)
        if (c.materials[i].reserved > (h.version == dsf::kCharVersion ? 32 : 64) ||
            (h.version == dsf::kCharWearableVersion && c.materials[i].reserved == 32) ||
            c.materials[i].tex[0] >= c.texture_count || c.materials[i].blend > dsf::kBlendAdd ||
            !isFinite(c.materials[i].lightmap_scale) || c.materials[i].lightmap_scale<0)
            return LoadError::BadReference;
    for (uint32_t i = 0; i < c.batch_count; i++) {
        const auto& b = c.batches[i];
        uint64_t vend = uint64_t(b.vertex_offset) + uint64_t(b.vertex_count) * dsf::kSkinnedStride;
        uint64_t iend = uint64_t(b.index_offset) + uint64_t(b.index_count) * 2;
        if (b.material >= c.material_count || b.palette_count == 0 || b.palette_count > dsf::kMaxPalette ||
            b.vertex_offset % 16 || vend > in.vertex_bytes || b.index_offset % 4 || b.index_offset < in.vertex_bytes ||
            iend > c.vdat_size || b.index_count % 3 || b.vertex_count == 0 || b.vertex_count > 0xFFFF)
            return LoadError::BadReference;
        for (uint32_t k = 0; k < b.palette_count; k++)
            if (b.palette[k] >= c.bone_count) return LoadError::BadReference;
        const uint16_t* idx = reinterpret_cast<const uint16_t*>(c.vdat + b.index_offset);
        for (uint32_t k = 0; k < b.index_count; k++)
            if (idx[k] >= b.vertex_count) return LoadError::BadReference;
        const uint8_t* v = c.vdat + b.vertex_offset;
        for (uint32_t k = 0; k < b.vertex_count; k++, v += dsf::kSkinnedStride)
            for (int j = 0; j < 4; j++)
                if (v[12 + j] % 3 || v[12 + j] / 3 >= b.palette_count) return LoadError::BadReference;
    }
    for (uint32_t i = 0; i < c.anim_count; i++) {
        const auto& a = c.anims[i];
        const bool external = a.flags & dsf::kAnimExternal;  // bound from the donor when the clips are stored one by one
        if (!external && (a.flags & dsf::kAnimCompactKeys) &&
            (!compact || in.track_count >= kConstantKeySlot || c.clip_channels[i].rot_animated > in.track_count ||
             c.clip_channels[i].pos_animated > in.track_count))
            return LoadError::BadReference;
        if (a.frame_count == 0 || (!external && (a.key_offset % sizeof(dsf::AnimKey) ||
            a.key_offset + clipFileBytes(c, i) > uint64_t(c.key_count) * sizeof(dsf::AnimKey))) || !(a.fps > 0.0f) || !(a.duration >= 0.0f) ||
            uint64_t(a.first_event) + a.event_count > c.event_count)
            return LoadError::BadReference;
    }
    // optional lighter surfaces: the same checks for their indices as for the batches' own
    View lod1 = section(buf, table, n, dsf::kSecCharLevels);
    if (lod1.present) {
        uint32_t count = 0;
        if (!bind(lod1, &c.levels, &count) || !c.batch_count || count % c.batch_count) return LoadError::BadSectionTable;
        c.level_count = count / c.batch_count;
        for (uint32_t i = 0; i < count; i++) {
            const auto& l = c.levels[i];
            const auto& b = c.batches[i % c.batch_count];
            const uint64_t end = uint64_t(l.index_offset) + uint64_t(l.index_count) * 2;
            const float finer = i < c.batch_count ? 0.0f : c.levels[i - c.batch_count].stray;
            if (l.index_offset % 4 || l.index_offset < in.vertex_bytes || end > c.vdat_size || l.index_count % 3 ||
                !isFinite(l.stray) || l.stray < finer || l.stray != c.levels[i - i % c.batch_count].stray)
                return LoadError::BadReference;
            const uint16_t* idx = reinterpret_cast<const uint16_t*>(c.vdat + l.index_offset);
            for (uint32_t k = 0; k < l.index_count; k++)
                if (idx[k] >= b.vertex_count) return LoadError::BadReference;
        }
    }
    View bsp1 = section(buf, table, n, dsf::kSecCharBoneSpheres);
    if (bsp1.present) {
        uint32_t count = 0;
        if (!bind(bsp1, &c.bone_spheres, &count) || count != c.bone_count) return LoadError::BadSectionTable;
        for (uint32_t i = 0; i < count; i++) {
            const auto& s = c.bone_spheres[i];
            if (!isFinite(s.center[0]) || !isFinite(s.center[1]) || !isFinite(s.center[2]) || !isFinite(s.radius))
                return LoadError::BadReference;
        }
    }
    // optional root motion (RMIX + RMOT, both or neither)
    View rmix = section(buf, table, n, dsf::kSecCharRootMotionIndex), rmot = section(buf, table, n, dsf::kSecCharRootMotion);
    if (rmix.present || rmot.present) {
        uint32_t ni = 0;
        if (!bind(rmix, &c.root_motion, &ni) || !bind(rmot, &c.root_samples, &c.root_sample_count) || ni != c.anim_count)
            return LoadError::BadSectionTable;
        for (uint32_t i = 0; i < c.anim_count; i++) {
            const dsf::CharRootMotion& r = c.root_motion[i];
            if (r.count == 1 || uint64_t(r.first) + r.count > c.root_sample_count) return LoadError::BadReference;
        }
        for (uint32_t i = 0; i < c.root_sample_count; i++) {
            const dsf::RootMotionSample& s = c.root_samples[i];
            const float v[4] = {s.t[0], s.t[1], s.t[2], s.yaw};
            for (float x : v)
                if (!(x > -1e5f && x < 1e5f)) return LoadError::BadReference;  // also rejects NaN
        }
    }
    // optional object action (OACT, one record)
    View oact = section(buf, table, n, dsf::kSecCharObjAction);
    if (oact.present) {
        uint32_t no = 0;
        if (!bind(oact, &c.obj_action, &no) || no != 1) return LoadError::BadSectionTable;
        const dsf::CharObjAction& a = *c.obj_action;
        const float* p = a.dummy_pos;
        const float* f = a.dummy_forward;
        const float flen = std::sqrt(f[0] * f[0] + f[2] * f[2]);
        if (!(a.valid_distance > 0.0f && a.valid_distance < 100.0f) || !(a.player_angle_deg >= 0.0f && a.player_angle_deg <= 180.0f) ||
            !(a.object_angle_deg >= 0.0f && a.object_angle_deg <= 180.0f) || !(flen > 0.5f && flen < 1.5f) ||
            !(p[0] > -1e4f && p[0] < 1e4f && p[1] > -1e4f && p[1] < 1e4f && p[2] > -1e4f && p[2] < 1e4f))
            return LoadError::BadReference;  // also rejects NaN
    }
    // optional hit volumes (HITV)
    View hitv = section(buf, table, n, dsf::kSecCharHitVolumes);
    if (hitv.present) {
        if (!bind(hitv, &c.hit_volumes, &c.hit_volume_count)) return LoadError::BadSectionTable;
        for (uint32_t i = 0; i < c.hit_volume_count; i++) {
            const dsf::CharHitVolume& v = c.hit_volumes[i];
            bool ok = v.bone < c.bone_count && finiteRange(v.radius, 0.0f, 2.0f);
            for (int k = 0; k < 3 && ok; k++)
                ok = finiteRange(v.a[k], -100.0f, 100.0f) && finiteRange(v.b[k], -100.0f, 100.0f);
            if (!ok) return LoadError::BadReference;  // also rejects NaN
        }
    }
    // optional combat data (CMB1, DMY1, ATK1, BDV1); NaN is rejected by a bit test, since under the 3DS
    // build's -ffast-math a range comparison alone lets it through
    constexpr float kMaxReach = 200.0f;  // a point on a bone, metres from the origin: the hydra c3530 is 114 long
    auto finite_pt = [&](const float* p, float lim) {
        return finiteRange(p[0], -lim, lim) && finiteRange(p[1], -lim, lim) && finiteRange(p[2], -lim, lim);
    };
    View cmb = section(buf, table, n, dsf::kSecCharCombat);
    if (cmb.present) {
        uint32_t nc = 0;
        if (!bind(cmb, &c.combat, &nc) || nc != 1) return LoadError::BadSectionTable;
        const dsf::CharCombat& k = *c.combat;
        if (!(finiteRange(k.hp, 0.0f, 1.0e8f) && finiteRange(k.body_radius, 0.0f, 20.0f) &&
              finiteRange(k.body_height, 0.0f, 50.0f) && k.body_height >= 2.0f * k.body_radius &&
              finiteRange(k.turn_speed_deg, -1e-6f, 1e4f) && finiteRange(k.body_y_offset, -1e4f, 1e4f)))
            return LoadError::BadReference;
    }
    View dmy = section(buf, table, n, dsf::kSecCharDummies);
    if (dmy.present) {
        if (!bind(dmy, &c.dummies, &c.dummy_count)) return LoadError::BadSectionTable;
        for (uint32_t i = 0; i < c.dummy_count; i++)
            if (c.dummies[i].bone >= c.bone_count || !finite_pt(c.dummies[i].pos, kMaxReach)) return LoadError::BadReference;
    }
    View atk = section(buf, table, n, dsf::kSecCharAttacks);
    if (atk.present) {
        if (!bind(atk, &c.attacks, &c.attack_count)) return LoadError::BadSectionTable;
        for (uint32_t i = 0; i < c.attack_count; i++) {
            const dsf::CharAttack& a = c.attacks[i];
            if (a.hit_count > 4 || (a.ref_type != dsf::kAttackRefAtkParam && a.hit_count)) return LoadError::BadReference;
            for (uint32_t k = 0; k < a.hit_count; k++) {
                const dsf::CharAttackHit& h = a.hits[k];
                if (h.dummy_a < 0 || uint32_t(h.dummy_a) >= c.dummy_count || h.dummy_b < -1 ||
                    (h.dummy_b >= 0 && uint32_t(h.dummy_b) >= c.dummy_count) || !finiteRange(h.radius, 0.0f, 20.0f))
                    return LoadError::BadReference;
            }
            for (uint32_t k = 0; k < i; k++)
                if (c.attacks[k].behavior_judge_id == a.behavior_judge_id) return LoadError::BadReference;
        }
    }
    View bdv = section(buf, table, n, dsf::kSecCharBodyVolumes);
    if (bdv.present) {
        if (!bind(bdv, &c.body_volumes, &c.body_volume_count)) return LoadError::BadSectionTable;
        for (uint32_t i = 0; i < c.body_volume_count; i++) {
            const dsf::CharHitVolume& v = c.body_volumes[i];
            if (v.bone >= c.bone_count || !finiteRange(v.radius, 0.0f, 20.0f) || !finite_pt(v.a, kMaxReach) ||
                !finite_pt(v.b, kMaxReach) || v.name[sizeof(v.name) - 1] != 0)
                return LoadError::BadReference;
        }
    }
    if (compact && !gap)
        for (uint32_t i = 0; i < c.anim_count; i++)
            if (compactInFile(c, i) && !(c.anims[i].flags & dsf::kAnimExternal) &&
                !validCompactBlock(keys.data + c.anims[i].key_offset, in.track_count, c.clip_channels[i]))
                return LoadError::BadReference;
    *out = c;
    return LoadError::None;
}

}  // namespace

LoadError parseCharacter(uint8_t* buf, uint32_t size, CharacterData* out) { return parseCharacterIn(buf, size, out, nullptr); }

const dsf::CharAttack* findAttack(const CharacterData& c, uint32_t behavior_judge_id) {
    for (uint32_t i = 0; i < c.attack_count; i++)
        if (c.attacks[i].behavior_judge_id == behavior_judge_id) return &c.attacks[i];
    return nullptr;
}

bool rootMotionDelta(const CharacterData& c, uint32_t anim, float t0, float t1, Vec3* delta, float* yaw) {
    uint32_t sample_count = 0;
    const dsf::RootMotionSample* samples = characterClipRootSamples(c, anim, &sample_count);
    if (!samples || sample_count < 2) return false;
    const dsf::CharRootMotion r{0, sample_count};
    const float duration = c.anims[anim].duration;
    auto at = [&](float t, float out[4]) {
        float u = duration > 0 ? t / duration : 0.0f;
        u = (u > 0 ? (u < 1 ? u : 1.0f) : 0.0f) * float(r.count - 1);  // also maps NaN to 0
        uint32_t i = uint32_t(u);
        if (i > r.count - 2) i = r.count - 2;
        const float f = u - float(i);
        const dsf::RootMotionSample& a = samples[i];
        const dsf::RootMotionSample& b = samples[i + 1];
        for (int k = 0; k < 3; k++) out[k] = a.t[k] + (b.t[k] - a.t[k]) * f;
        out[3] = a.yaw + (b.yaw - a.yaw) * f;
    };
    float p0[4], p1[4];
    at(t0, p0);
    at(t1, p1);
    if (delta) *delta = Vec3(p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2]);
    if (yaw) *yaw = p1[3] - p0[3];
    return true;
}

LoadError loadCharacter(const char* path, CharacterData* out) {
    FILE* f = fopen(path, "rb");
    if (!f) return LoadError::FileNotFound;
    LoadError err = LoadError::None;
    uint8_t* buf = nullptr;
    long size = 0;
    if (fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) < long(sizeof(dsf::FileHeader))) err = LoadError::Truncated;
    else if (!(buf = static_cast<uint8_t*>(malloc(size_t(size))))) err = LoadError::OutOfMemory;
    else if ((err = readAt(f, 0, buf, uint32_t(size))) == LoadError::None &&
             (err = parseCharacter(buf, uint32_t(size), out)) == LoadError::None) {
        // Clips whose keys lie in another file need the loaders that take a donor.
        for (uint32_t i = 0; i < out->anim_count && err == LoadError::None; i++)
            if (out->anims[i].flags & dsf::kAnimExternal) err = LoadError::BadReference;
        if (err == LoadError::None && !bindFileClips(*out)) err = LoadError::OutOfMemory;
        if (err != LoadError::None) *out = CharacterData();
    }
    fclose(f);
    if (err != LoadError::None) free(buf);
    return err;
}

LoadError loadCharacterBody(const char* path, CharacterData* out, void* (*allocate)(size_t), void (*release)(void*)) {
    FILE* f = fopen(path, "rb");
    if (!f) return LoadError::FileNotFound;
    dsf::FileHeader h;
    dsf::SectionEntry table[64];
    KeyGap gap;
    CharacterData c;
    bool keys = false;
    long end = 0;
    LoadError err = fseek(f, 0, SEEK_END) != 0 || (end = ftell(f)) < long(sizeof(h)) ? LoadError::Truncated : readAt(f, 0, &h, sizeof(h));
    const uint32_t size = uint32_t(end);
    if (err == LoadError::None && h.magic != dsf::kCharMagic) err = LoadError::BadMagic;
    if (err == LoadError::None && (h.section_count > 64 || h.header_size != sizeof(h) || h.section_table_offset != sizeof(h)))
        err = LoadError::BadSectionTable;
    if (err == LoadError::None) err = readAt(f, sizeof(h), table, h.section_count * uint32_t(sizeof(dsf::SectionEntry)));
    if (err == LoadError::None) {
        for (uint32_t i = 0; i < h.section_count; ++i)
            if (table[i].type == dsf::kSecCharKeys) { gap.offset = table[i].offset; gap.size = table[i].size; keys = true; }
        const uint64_t table_end = sizeof(h) + uint64_t(h.section_count) * sizeof(dsf::SectionEntry);
        if (!keys || gap.offset < table_end || uint64_t(gap.offset) + gap.size > h.meta_end || h.meta_end > size)
            err = LoadError::BadSectionTable;
    }
    uint8_t* block = err == LoadError::None ? static_cast<uint8_t*>(allocate(size - gap.size)) : nullptr;
    if (err == LoadError::None && !block) err = LoadError::OutOfMemory;
    if (err == LoadError::None) err = readAt(f, 0, block, gap.offset);
    if (err == LoadError::None) err = readAt(f, gap.offset + gap.size, block + gap.offset, size - gap.size - gap.offset);
    fclose(f);
    if (err == LoadError::None) err = parseCharacterIn(block, size - gap.size, &c, &gap);
    if (err != LoadError::None) {
        if (block) release(block);
        return err;
    }
    c.release_data = release;
    c.anims = nullptr; c.anim_count = 0;
    c.keys = nullptr; c.key_count = 0;
    c.clip_channels = nullptr;
    c.root_motion = nullptr; c.root_samples = nullptr; c.root_sample_count = 0;
    *out = c;
    return LoadError::None;
}

void freeCharacter(CharacterData* c) {
    if(c->clip_keys) {
        for(uint32_t i=0;i<c->anim_count;++i) {
            if(c->borrowed_clip_keys && c->borrowed_clip_keys[i])continue;
            bool duplicate=false;for(uint32_t j=0;j<i;++j)duplicate|=c->clip_keys[j]==c->clip_keys[i];
            if(!duplicate && c->clip_keys[i]) {
                auto release=c->release_clip_keys?c->release_clip_keys:std::free;
                release(const_cast<dsf::AnimKey*>(c->clip_keys[i]));
            }
        }
        free(c->clip_keys);
        free(c->borrowed_clip_keys);
    }
    free(const_cast<CompactClipKeys*>(c->compact_clips));
    (c->release_data?c->release_data:std::free)(c->data);
    *c = CharacterData();
}

namespace {
template<class T> const T* relocated(const CharacterData& source,uint8_t* core,uint32_t begin,uint32_t removed,
                                   const T* pointer,uint64_t bytes,bool& valid) {
    if(!pointer){if(bytes)valid=false;return nullptr;}
    const auto base=reinterpret_cast<uintptr_t>(source.data),p=reinterpret_cast<uintptr_t>(pointer);
    if(p<base || p-base>source.size || bytes>source.size-(p-base)){valid=false;return nullptr;}
    const auto offset=uint32_t(p-base);
    if(offset>=begin && offset<begin+removed){valid=false;return nullptr;}
    if(offset<begin && bytes>begin-offset){valid=false;return nullptr;}
    return reinterpret_cast<const T*>(core+offset-(offset>=begin+removed?removed:0));
}
}
LoadError cloneSegmentedCharacter(const CharacterData& source,CharacterData* out) {
    return cloneSegmentedCharacter(source,out,[](size_t n,void*){return std::malloc(n);},std::free);
}
namespace {
bool sameClipKeys(const CharacterData& donor,uint32_t anim,const dsf::AnimKey* keys,uint32_t frames,uint32_t tracks) {
    const ClipKeyRows rows=characterClipRows(donor,anim);
    if(!rows.slots)return rows.rot && !std::memcmp(rows.rot,keys,size_t(frames)*tracks*sizeof(dsf::AnimKey));
    for(uint32_t f=0;f<frames;++f)
        for(uint32_t t=0;t<tracks;++t)
            if(!sameKey(clipFrameKey(rows,f,t),keys[f*tracks+t]))return false;
    return true;
}
// The same for a clip whose block is compact already: its views `rows`.
bool sameClipRows(const CharacterData& donor,uint32_t anim,const ClipKeyRows& rows,uint32_t frames) {
    const ClipKeyRows held=characterClipRows(donor,anim);
    if(!held.rot)return false;
    for(uint32_t f=0;f<frames;++f)
        for(uint32_t t=0;t<rows.tracks;++t) {
            const KeyRef a=clipFrameKey(held,f,t),b=clipFrameKey(rows,f,t);
            if(std::memcmp(a.q,b.q,kRotBytes) || std::memcmp(a.t,b.t,kPosBytes))return false;
        }
    return true;
}
// The donor clip for `clip` (its full rows `keys`): same id and frame count, identical keys. -1 if none.
int identicalDonorClip(const dsf::CharAnim& clip,const dsf::AnimKey* keys,uint32_t tracks,const CharacterData& donor) {
    if(!donor.info || !donor.anims || donor.info->track_count!=tracks)return -1;
    for(uint32_t i=0;i<donor.anim_count;++i) {
        const auto& candidate=donor.anims[i];
        if(candidate.id!=clip.id || candidate.frame_count!=clip.frame_count)continue;
        if(sameClipKeys(donor,i,keys,clip.frame_count,tracks))return int(i);
    }
    return -1;
}
bool constantRotation(const dsf::AnimKey* keys,uint32_t frames,uint32_t tracks,uint32_t track) {
    for(uint32_t f=1;f<frames;++f)
        if(std::memcmp(keys[f*tracks+track].q,keys[track].q,sizeof(keys[track].q)))return false;
    return true;
}
bool constantTranslation(const dsf::AnimKey* keys,uint32_t frames,uint32_t tracks,uint32_t track) {
    for(uint32_t f=1;f<frames;++f)
        if(std::memcmp(keys[f*tracks+track].t,keys[track].t,sizeof(keys[track].t)))return false;
    return true;
}
// Layout of a block: slots, constant rotations, rotation rows, constant translations, translation rows.
void writeCompactClip(const dsf::AnimKey* keys,uint32_t frames,uint32_t tracks,uint8_t* block,CompactClipKeys* out) {
    auto* slots=reinterpret_cast<uint16_t*>(block);
    std::memset(block,0,compactSlotBytes(tracks));
    uint32_t rot_constant=0,pos_constant=0;
    for(uint32_t t=0;t<tracks;++t) {
        rot_constant+=constantRotation(keys,frames,tracks,t);
        pos_constant+=constantTranslation(keys,frames,tracks,t);
    }
    const uint32_t rot_animated=tracks-rot_constant,pos_animated=tracks-pos_constant;
    auto* rot_constants=reinterpret_cast<int16_t*>(block+compactSlotBytes(tracks));
    int16_t* rot_rows=rot_constants+size_t(rot_constant)*4;
    int16_t* pos_constants=rot_rows+size_t(frames)*rot_animated*4;
    int16_t* pos_rows=pos_constants+size_t(pos_constant)*3;
    uint32_t rc=0,ra=0,pc=0,pa=0;
    for(uint32_t t=0;t<tracks;++t) {
        if(constantRotation(keys,frames,tracks,t)) {
            std::memcpy(rot_constants+size_t(rc)*4,keys[t].q,kRotBytes);
            slots[t]=uint16_t(kConstantKeySlot|rc++);
        } else slots[t]=uint16_t(ra++);
        if(constantTranslation(keys,frames,tracks,t)) {
            std::memcpy(pos_constants+size_t(pc)*3,keys[t].t,kPosBytes);
            slots[tracks+t]=uint16_t(kConstantKeySlot|pc++);
        } else slots[tracks+t]=uint16_t(pa++);
    }
    for(uint32_t f=0;f<frames;++f)
        for(uint32_t t=0;t<tracks;++t) {
            const dsf::AnimKey& key=keys[f*tracks+t];
            if(!(slots[t]&kConstantKeySlot))
                std::memcpy(rot_rows+(size_t(f)*rot_animated+slots[t])*4,key.q,kRotBytes);
            if(!(slots[tracks+t]&kConstantKeySlot))
                std::memcpy(pos_rows+(size_t(f)*pos_animated+slots[tracks+t])*3,key.t,kPosBytes);
        }
    *out={slots,rot_constants,rot_rows,pos_constants,pos_rows,uint16_t(rot_animated),uint16_t(pos_animated)};
}
uint64_t compactKeyBytes(const dsf::AnimKey* keys,uint32_t frames,uint32_t tracks) {
    const uint64_t full=uint64_t(frames)*tracks*sizeof(dsf::AnimKey);
    if(tracks>=kConstantKeySlot)return full;
    uint32_t rot_constant=0,pos_constant=0;
    for(uint32_t t=0;t<tracks;++t) {
        rot_constant+=constantRotation(keys,frames,tracks,t);
        pos_constant+=constantTranslation(keys,frames,tracks,t);
    }
    const uint64_t stored=compactBytes(frames,tracks,rot_constant,pos_constant);
    return stored<full?stored:full;
}
struct KeyOwner {
    void* (*allocate)(size_t,void*);
    void* context;
    const CharacterData* donor;
    bool compact;
    uint32_t borrowed=0,saved=0;
};
void borrowClip(CharacterData& c,CompactClipKeys* compact,uint32_t i,const CharacterData& donor,uint32_t shared) {
    c.clip_keys[i]=donor.clip_keys?donor.clip_keys[shared]:characterClipKeys(donor,shared);
    if(donor.compact_clips)compact[i]=donor.compact_clips[shared];
    c.borrowed_clip_keys[i]=1;
}
// A clip without keys in its file: the donor's of the same id and length.
bool bindExternalClip(CharacterData& c,CompactClipKeys* compact,uint32_t i,const CharacterData* donor) {
    if(!donor || !donor->info || !donor->anims || donor->info->track_count!=c.info->track_count)return false;
    for(uint32_t k=0;k<donor->anim_count;++k)if(donor->anims[k].id==c.anims[i].id && donor->anims[k].frame_count==c.anims[i].frame_count) {
        borrowClip(c,compact,i,*donor,k);return true;
    }
    return false;
}
// Clip `i` of `c` from its full rows `keys`, which no earlier clip shares: borrowed from the donor
// when identical, else a block of its own, compact when that is smaller.
bool storeClipKeys(CharacterData& c,CompactClipKeys* compact,uint32_t i,const dsf::AnimKey* keys,KeyOwner& owner) {
    const auto& a=c.anims[i];const uint32_t tracks=c.info->track_count;
    const uint64_t bytes=uint64_t(a.frame_count)*tracks*sizeof(dsf::AnimKey);
    if(owner.donor) {
        const int shared=identicalDonorClip(a,keys,tracks,*owner.donor);
        if(shared>=0) {
            borrowClip(c,compact,i,*owner.donor,uint32_t(shared));
            owner.borrowed+=uint32_t(bytes);return true;
        }
    }
    if(owner.compact) {
        const uint64_t stored=compactKeyBytes(keys,a.frame_count,tracks);
        if(stored<bytes) {
            auto* block=static_cast<uint8_t*>(owner.allocate(size_t(stored),owner.context));
            if(!block)return false;
            writeCompactClip(keys,a.frame_count,tracks,block,&compact[i]);
            c.clip_keys[i]=reinterpret_cast<const dsf::AnimKey*>(block);owner.saved+=uint32_t(bytes-stored);
            return true;
        }
    }
    auto* block=static_cast<dsf::AnimKey*>(owner.allocate(size_t(bytes),owner.context));
    if(!block)return false;
    memcpy(block,keys,size_t(bytes));c.clip_keys[i]=block;
    return true;
}
// The same for a clip that is compact in its file: its block as it stands there. A damaged one is BadReference.
LoadError storeCompactBlock(CharacterData& c,CompactClipKeys* compact,uint32_t i,const uint8_t* source,KeyOwner& owner) {
    const auto& a=c.anims[i];const uint32_t tracks=c.info->track_count;const dsf::CharClipChannels n=c.clip_channels[i];
    if(!validCompactBlock(source,tracks,n))return LoadError::BadReference;
    const uint64_t bytes=clipFileBytes(c,i);
    if(const CharacterData* donor=owner.donor;donor && donor->info && donor->anims && donor->info->track_count==tracks) {
        const CompactClipKeys k=compactView(source,a.frame_count,tracks,n);
        const ClipKeyRows rows{k.rot_rows,k.pos_rows,k.rot_constants,k.pos_constants,k.slots,k.rot_animated*4u,k.pos_animated*3u,tracks};
        for(uint32_t j=0;j<donor->anim_count;++j)
            if(donor->anims[j].id==a.id && donor->anims[j].frame_count==a.frame_count && sameClipRows(*donor,j,rows,a.frame_count)) {
                borrowClip(c,compact,i,*donor,j);owner.borrowed+=uint32_t(bytes);return LoadError::None;
            }
    }
    auto* block=static_cast<uint8_t*>(owner.allocate(size_t(bytes),owner.context));
    if(!block)return LoadError::OutOfMemory;
    memcpy(block,source,size_t(bytes));compact[i]=compactView(block,a.frame_count,tracks,n);
    c.clip_keys[i]=reinterpret_cast<const dsf::AnimKey*>(block);
    owner.saved+=uint32_t(uint64_t(a.frame_count)*tracks*sizeof(dsf::AnimKey)-bytes);
    return LoadError::None;
}
// The per-clip arrays of a segmented character; false (nothing to free but c.data) without memory.
bool allocateClipArrays(CharacterData& c,const CharacterData* key_donor,bool compact_keys,CompactClipKeys** compact) {
    c.clip_keys=static_cast<const dsf::AnimKey**>(malloc(size_t(c.anim_count)*sizeof(*c.clip_keys)));
    if(!c.clip_keys)return false;
    memset(c.clip_keys,0,size_t(c.anim_count)*sizeof(*c.clip_keys));
    if(key_donor) {
        c.borrowed_clip_keys=static_cast<uint8_t*>(malloc(c.anim_count));
        if(!c.borrowed_clip_keys)return false;
        memset(c.borrowed_clip_keys,0,c.anim_count);
    }
    *compact=nullptr;
    if(compact_keys || c.clip_channels || (key_donor && key_donor->compact_clips)) {
        *compact=static_cast<CompactClipKeys*>(malloc(size_t(c.anim_count)*sizeof(**compact)));
        if(!*compact)return false;
        for(uint32_t i=0;i<c.anim_count;++i)(*compact)[i]=CompactClipKeys();
        c.compact_clips=*compact;
    }
    return true;
}
// An earlier clip with the same key range: clip i shares its keys (and how they are stored).
bool shareEarlierClip(CharacterData& c,CompactClipKeys* compact,uint32_t i) {
    const auto& a=c.anims[i];
    for(uint32_t j=0;j<i;++j)if(sharesKeys(c.anims[j],a)) {
        c.clip_keys[i]=c.clip_keys[j];
        if(c.borrowed_clip_keys)c.borrowed_clip_keys[i]=c.borrowed_clip_keys[j];
        if(compact)compact[i]=compact[j];
        return true;
    }
    return false;
}
}  // namespace

uint64_t compactClipKeyBytes(const CharacterData& source,uint32_t anim) {
    const auto& clip=source.anims[anim];
    if(compactInFile(source,anim))return clipFileBytes(source,anim);
    const auto* keys=reinterpret_cast<const dsf::AnimKey*>(reinterpret_cast<const uint8_t*>(source.keys)+clip.key_offset);
    return compactKeyBytes(keys,clip.frame_count,source.info->track_count);
}

LoadError cloneSegmentedCharacter(const CharacterData& source,CharacterData* out,
                                 void* (*allocate_keys)(size_t,void*),void (*release_keys)(void*),void* context,
                                 const CharacterData* key_donor,uint32_t* borrowed_bytes,
                                 bool compact_keys,uint32_t* compact_saved) {
    if(borrowed_bytes)*borrowed_bytes=0;
    if(compact_saved)*compact_saved=0;
    if(!allocate_keys || !release_keys)return LoadError::BadReference;
    if(!out || out->data || !source.data || source.clip_keys || !source.info || !source.anims ||
       !source.keys || !source.anim_count || !source.info->track_count)return LoadError::BadReference;
    const auto base=reinterpret_cast<uintptr_t>(source.data),keys=reinterpret_cast<uintptr_t>(source.keys);
    const uint64_t key_bytes=uint64_t(source.key_count)*sizeof(dsf::AnimKey);
    if(keys<base || keys-base>source.size || key_bytes>source.size-(keys-base) || !key_bytes)return LoadError::BadReference;
    const auto begin=uint32_t(keys-base),removed=uint32_t(key_bytes),core_size=source.size-removed;
    CharacterData c=source;c.clip_keys=nullptr;c.compact_clips=nullptr;c.release_clip_keys=release_keys;
    c.data=static_cast<uint8_t*>(malloc(core_size));c.release_data=nullptr;
    if(!c.data)return LoadError::OutOfMemory;
    CompactClipKeys* compact=nullptr;
    if(!allocateClipArrays(c,key_donor,compact_keys,&compact)){freeCharacter(&c);return LoadError::OutOfMemory;}
    KeyOwner owner{allocate_keys,context,key_donor,compact_keys};
    memcpy(c.data,source.data,begin);memcpy(c.data+begin,source.data+begin+removed,source.size-begin-removed);
    bool valid=true;
#define REBASE(field,count) c.field=relocated(source,c.data,begin,removed,source.field,uint64_t(count)*sizeof(*source.field),valid)
    REBASE(info,1);REBASE(bones,c.bone_count);REBASE(textures,c.texture_count);REBASE(materials,c.material_count);
    REBASE(batches,c.batch_count);REBASE(levels,c.level_count*c.batch_count);REBASE(bone_spheres,source.bone_spheres?c.bone_count:0);
    REBASE(vdat,c.vdat_size);REBASE(anims,c.anim_count);REBASE(events,c.event_count);
    REBASE(instances,c.instance_count);REBASE(root_motion,source.root_motion?c.anim_count:0);REBASE(root_samples,c.root_sample_count);
    REBASE(obj_action,source.obj_action?1:0);REBASE(hit_volumes,c.hit_volume_count);REBASE(combat,source.combat?1:0);
    REBASE(dummies,c.dummy_count);REBASE(attacks,c.attack_count);REBASE(body_volumes,c.body_volume_count);
    REBASE(clip_channels,source.clip_channels?c.anim_count:0);
#undef REBASE
    if(!valid){freeCharacter(&c);return LoadError::BadReference;}
    for(uint32_t i=0;i<c.anim_count;++i) {
        const auto& a=source.anims[i];const uint64_t bytes=clipFileBytes(source,i);
        if(a.flags&dsf::kAnimExternal) {
            if(!bindExternalClip(c,compact,i,key_donor)){freeCharacter(&c);return LoadError::BadReference;}
            continue;
        }
        if(a.key_offset>key_bytes || bytes>key_bytes-a.key_offset){freeCharacter(&c);return LoadError::BadReference;}
        if(shareEarlierClip(c,compact,i))continue;
        const auto* rows=reinterpret_cast<const dsf::AnimKey*>(reinterpret_cast<const uint8_t*>(source.keys)+a.key_offset);
        if(compactInFile(c,i)) {
            if(const LoadError e=storeCompactBlock(c,compact,i,reinterpret_cast<const uint8_t*>(rows),owner);e!=LoadError::None)
                {freeCharacter(&c);return e;}
            continue;
        }
        if(!storeClipKeys(c,compact,i,rows,owner)){freeCharacter(&c);return LoadError::OutOfMemory;}
    }
    if(borrowed_bytes)*borrowed_bytes=owner.borrowed;
    if(compact_saved)*compact_saved=owner.saved;
    c.keys=c.clip_keys[0];*out=c;return LoadError::None;
}

void SegmentedCharacterStream::abort() {
    if(scratch_)release_scratch_(scratch_);
    scratch_=nullptr;
    freeCharacter(&c_);c_=CharacterData();compact_=nullptr; // releases the clips stored so far
    if(file_)fclose(file_);
    file_=nullptr;
}

LoadError SegmentedCharacterStream::begin(const char* path,void* (*allocate_keys)(size_t,void*),void (*release_keys)(void*),
                                          void* context,void* (*allocate_scratch)(size_t),void (*release_scratch)(void*),
                                          const CharacterData* key_donor,bool compact_keys,
                                          void* (*allocate_core)(size_t),void (*release_core)(void*)) {
    abort();
    const bool defer=defer_core_;defer_core_=false;core_size_=core_read_=0;
    allocate_keys_=allocate_keys;context_=context;donor_=key_donor;compact_keys_=compact_keys;release_scratch_=release_scratch;
    borrowed_=saved_=scratch_size_=read_=next_=0;checked_=0;key_section_=scratch_request_=0;
    if(!path || !allocate_keys || !release_keys || !allocate_scratch || !release_scratch)return LoadError::BadReference;
    FILE* f=fopen(path,"rb");
    if(!f)return LoadError::FileNotFound;
    file_=f;
    long file_size=0;
    if(fseek(f,0,SEEK_END)!=0 || (file_size=ftell(f))<long(sizeof(dsf::FileHeader)) || uint64_t(file_size)>UINT32_MAX)
        {abort();return LoadError::Truncated;}
    const uint32_t size=uint32_t(file_size);
    dsf::FileHeader h;
    LoadError e=readAt(f,0,&h,sizeof(h));
    if(e!=LoadError::None){abort();return e;}
    if(h.magic!=dsf::kCharMagic){abort();return LoadError::BadMagic;}
    if(h.section_count>64 || h.header_size!=sizeof(h) || h.section_table_offset!=sizeof(h)){abort();return LoadError::BadSectionTable;}
    // The KEYS entry parseCharacter binds (the last one) is left out of the core block.
    dsf::SectionEntry table[64];
    if((e=readAt(f,sizeof(h),table,h.section_count*uint32_t(sizeof(dsf::SectionEntry))))!=LoadError::None){abort();return e;}
    KeyGap gap;bool keys=false;
    for(uint32_t i=0;i<h.section_count;++i)if(table[i].type==dsf::kSecCharKeys){gap.offset=table[i].offset;gap.size=table[i].size;keys=true;}
    const uint64_t table_end=sizeof(h)+uint64_t(h.section_count)*sizeof(dsf::SectionEntry);
    // An empty KEYS section only for a character without clips (a mesh-only weapon pack); checked below.
    if(!keys || gap.offset<table_end || uint64_t(gap.offset)+gap.size>h.meta_end || h.meta_end>size)
        {abort();return LoadError::BadSectionTable;}
    key_section_=gap.size;
    if(!allocate_core || !release_core){allocate_core=[](size_t n){return std::malloc(n);};release_core=std::free;}
    c_.data=static_cast<uint8_t*>(allocate_core(size-gap.size));
    if(!c_.data){abort();return LoadError::OutOfMemory;}
    c_.release_data=release_core;c_.release_clip_keys=release_keys;
    allocate_scratch_=allocate_scratch;gap_offset_=gap.offset;gap_size_=gap.size;meta_end_=h.meta_end;meta_crc32_=h.meta_crc32;
    core_size_=size-gap.size;
    if(defer){return LoadError::None;}
    if((e=readCore(UINT32_MAX))!=LoadError::None || (e=bindCore())!=LoadError::None){abort();return e;}
    return LoadError::None;
}

// The core block: the file without its KEYS section. A step always makes progress, also with a budget of one clip.
LoadError SegmentedCharacterStream::readCore(uint32_t budget) {
    if(budget<kCorePiece)budget=kCorePiece;
    while(core_read_<core_size_ && budget) {
        const bool tail=core_read_>=gap_offset_;
        const uint32_t left=(tail?core_size_:gap_offset_)-core_read_,n=left<budget?left:budget;
        const LoadError e=readAt(file_,core_read_+(tail?gap_size_:0),c_.data+core_read_,n);
        if(e!=LoadError::None)return e;
        core_read_+=n;read_+=n;budget-=n;
    }
    return LoadError::None;
}

LoadError SegmentedCharacterStream::bindCore() {
    KeyGap gap;gap.offset=gap_offset_;gap.size=gap_size_;
    const uint32_t core=core_size_;
    CharacterData c;c.data=c_.data;
    LoadError e=parseCharacterIn(c.data,core,&c,&gap);
    if(e!=LoadError::None)return e; // c_ still owns the block
    if(!c.info->track_count || !c.anim_count!=!gap.size)return LoadError::BadReference;
    // As cloneSegmentedCharacter leaves it: the size of the file, keys included.
    c.size=core+gap.size;c.release_clip_keys=c_.release_clip_keys;c.release_data=c_.release_data;
    c_=c;core_size_=0;
    // meta_crc32 covers the keys: every KEYS byte passes through the scratch block once, in file order.
    crc_=crc32(c_.data+sizeof(dsf::FileHeader),gap.offset-sizeof(dsf::FileHeader));
    // No clips: no clip tables, no scratch; the next step checks meta_crc32 and completes.
    if(!c_.anim_count)return LoadError::None;
    if(!allocateClipArrays(c_,donor_,compact_keys_,&compact_))return LoadError::OutOfMemory;
    uint64_t largest=0;
    for(uint32_t i=0;i<c_.anim_count;++i) {
        const auto& a=c_.anims[i];const uint64_t bytes=clipFileBytes(c_,i);
        if(a.flags&dsf::kAnimExternal) {
            if(!bindExternalClip(c_,compact_,i,donor_))return LoadError::BadReference;
            continue;
        }
        if(a.key_offset>gap.size || bytes>gap.size-a.key_offset)return LoadError::BadReference;
        largest=bytes>largest?bytes:largest;
    }
    scratch_request_=uint32_t(largest);
    scratch_=static_cast<uint8_t*>(allocate_scratch_(size_t(largest)));
    if(!scratch_)return LoadError::OutOfMemory;
    largest_=scratch_size_=uint32_t(largest);
    return LoadError::None;
}

LoadError SegmentedCharacterStream::step(uint32_t byte_budget,CharacterData* out,bool* done) {
    *done=false;
    if(!file_ || !out || out->data)return LoadError::BadReference;
    LoadError e=LoadError::None;
    if(core_size_) { // a deferred core block, then a step of its own that binds it
        if((e=readCore(byte_budget))!=LoadError::None || (core_read_==core_size_ && (e=bindCore())!=LoadError::None)){abort();return e;}
        if(byte_budget!=UINT32_MAX)return LoadError::None;
    }
    const uint32_t start=read_;
    auto checkTo=[&](uint64_t end) {
        while(checked_<end) {
            const uint32_t n=uint32_t(end-checked_<largest_?end-checked_:largest_);
            if((e=readAt(file_,uint32_t(gap_offset_+checked_),scratch_,n))!=LoadError::None)return false;
            crc_=crc32(scratch_,n,crc_);checked_+=n;read_+=n;
        }
        return true;
    };
    KeyOwner owner{allocate_keys_,context_,donor_,compact_keys_};owner.borrowed=borrowed_;owner.saved=saved_;
    for(;next_<c_.anim_count;++next_) {
        const uint32_t i=next_;
        if((c_.anims[i].flags&dsf::kAnimExternal) || shareEarlierClip(c_,compact_,i))continue;
        const auto& a=c_.anims[i];const uint32_t bytes=uint32_t(clipFileBytes(c_,i));
        // The clip with the keys before it that are not yet checked: stop before it would pass the
        // budget, unless it is the first of this call (a step always makes progress).
        const uint64_t ahead=bytes+(a.key_offset>checked_?a.key_offset-checked_:0);
        if(read_>start && read_-start+ahead>byte_budget){borrowed_=owner.borrowed;saved_=owner.saved;return LoadError::None;}
        if(a.key_offset>=checked_) {
            if(!checkTo(a.key_offset)){abort();return e;}
        }
        if((e=readAt(file_,gap_offset_+a.key_offset,scratch_,bytes))!=LoadError::None){abort();return e;}
        read_+=bytes;
        if(a.key_offset+uint64_t(bytes)>checked_) {
            crc_=crc32(scratch_+(checked_-a.key_offset),size_t(a.key_offset+uint64_t(bytes)-checked_),crc_);
            checked_=a.key_offset+uint64_t(bytes);
        }
        if(compactInFile(c_,i)) {
            if((e=storeCompactBlock(c_,compact_,i,scratch_,owner))!=LoadError::None){abort();return e;}
        } else if(!storeClipKeys(c_,compact_,i,reinterpret_cast<const dsf::AnimKey*>(scratch_),owner)){abort();return LoadError::OutOfMemory;}
    }
    borrowed_=owner.borrowed;saved_=owner.saved;
    if(!checkTo(gap_size_)){abort();return e;}
    crc_=crc32(c_.data+gap_offset_,meta_end_-gap_offset_-gap_size_,crc_);
    if(crc_!=meta_crc32_){abort();return LoadError::CrcMismatch;}
    c_.keys=c_.anim_count?c_.clip_keys[0]:nullptr;*out=c_;c_=CharacterData();compact_=nullptr;
    abort(); // releases the scratch block and closes the file; the character is out's now
    *done=true;return LoadError::None;
}

LoadError loadSegmentedCharacter(const char* path,CharacterData* out,
                                 void* (*allocate_keys)(size_t,void*),void (*release_keys)(void*),void* context,
                                 void* (*allocate_scratch)(size_t),void (*release_scratch)(void*),
                                 const CharacterData* key_donor,uint32_t* borrowed_bytes,
                                 bool compact_keys,uint32_t* compact_saved,uint32_t* scratch_bytes) {
    if(borrowed_bytes)*borrowed_bytes=0;
    if(compact_saved)*compact_saved=0;
    if(scratch_bytes)*scratch_bytes=0;
    if(!allocate_keys || !release_keys || !allocate_scratch || !release_scratch || !out || out->data)return LoadError::BadReference;
    SegmentedCharacterStream stream;
    LoadError e=stream.begin(path,allocate_keys,release_keys,context,allocate_scratch,release_scratch,key_donor,compact_keys);
    if(scratch_bytes)*scratch_bytes=stream.scratchBytes();
    bool done=false;
    while(e==LoadError::None && !done)e=stream.step(UINT32_MAX,out,&done);
    if(e==LoadError::None) {
        if(borrowed_bytes)*borrowed_bytes=stream.borrowedBytes();
        if(compact_saved)*compact_saved=stream.compactSaved();
    }
    return e;
}

uint32_t releaseCharacterUploadData(CharacterData* character) {
    if(!character || !character->data || !character->vdat || !character->vdat_size ||
       character->vdat_size%16 || (character->release_data && character->release_data!=std::free))return 0; // realloc below
    const CharacterData source=*character;
    const uint64_t external=source.clip_keys?uint64_t(source.key_count)*sizeof(dsf::AnimKey):0;
    if(external>source.size)return 0;
    CharacterData view=source;view.size-=uint32_t(external);
    const auto base=reinterpret_cast<uintptr_t>(source.data),vertices=reinterpret_cast<uintptr_t>(source.vdat);
    if(vertices<base || vertices-base>view.size || source.vdat_size>view.size-(vertices-base))return 0;
    const uint32_t begin=uint32_t(vertices-base),removed=source.vdat_size;
    // Validate all retained ranges before modifying storage. The same rebasing
    // handles contiguous files and the existing segmented-key owner.
    auto rebase=[&](uint8_t* data,CharacterData& result) {
        bool valid=true;result=source;result.data=data;
#define REBASE_UPLOAD(field,count) result.field=relocated(view,data,begin,removed,source.field,uint64_t(count)*sizeof(*source.field),valid)
        REBASE_UPLOAD(info,1);REBASE_UPLOAD(bones,source.bone_count);REBASE_UPLOAD(textures,source.texture_count);
        REBASE_UPLOAD(materials,source.material_count);REBASE_UPLOAD(batches,source.batch_count);
        REBASE_UPLOAD(levels,source.level_count*source.batch_count);REBASE_UPLOAD(bone_spheres,source.bone_spheres?source.bone_count:0);
        REBASE_UPLOAD(anims,source.anim_count);REBASE_UPLOAD(events,source.event_count);REBASE_UPLOAD(instances,source.instance_count);
        REBASE_UPLOAD(root_motion,source.root_motion?source.anim_count:0);REBASE_UPLOAD(root_samples,source.root_sample_count);
        REBASE_UPLOAD(obj_action,source.obj_action?1:0);REBASE_UPLOAD(hit_volumes,source.hit_volume_count);
        REBASE_UPLOAD(combat,source.combat?1:0);REBASE_UPLOAD(dummies,source.dummy_count);
        REBASE_UPLOAD(attacks,source.attack_count);REBASE_UPLOAD(body_volumes,source.body_volume_count);
        REBASE_UPLOAD(clip_channels,source.clip_channels?source.anim_count:0);
        if(!source.clip_keys){REBASE_UPLOAD(keys,source.key_count);}
#undef REBASE_UPLOAD
        result.vdat=nullptr;result.vdat_size=0;return valid;
    };
    CharacterData compact;
    if(!rebase(source.data,compact))return 0;
    std::memmove(source.data+begin,source.data+begin+removed,view.size-begin-removed);
    uint8_t* shrunk=static_cast<uint8_t*>(std::realloc(source.data,view.size-removed));
    // Shrink failure retains the allocation and the valid compacted fields;
    // do not claim reclaimed bytes or leave pointers into discarded mesh data.
    rebase(shrunk?shrunk:source.data,compact);
    compact.size=source.size-(shrunk?removed:0);
    if(!compact.clip_keys)(void)bindFileClips(compact); // in place: the keys moved with the block
    *character=compact;return shrunk?removed:0;
}

uint32_t releaseCharacterKeys(CharacterData* c) {
    if(!c || !c->clip_keys)return 0;
    uint32_t released=0;
    auto release=c->release_clip_keys?c->release_clip_keys:std::free;
    // The ownership rules of freeCharacter: a shared range is one block, a borrowed one the donor's.
    for(uint32_t i=0;i<c->anim_count;++i) {
        if(!c->clip_keys[i] || (c->borrowed_clip_keys && c->borrowed_clip_keys[i]))continue;
        bool duplicate=false;for(uint32_t j=0;j<i;++j)duplicate|=c->clip_keys[j]==c->clip_keys[i];
        if(!duplicate){release(const_cast<dsf::AnimKey*>(c->clip_keys[i]));++released;}
    }
    free(c->clip_keys);
    free(c->borrowed_clip_keys);
    free(const_cast<CompactClipKeys*>(c->compact_clips));
    c->clip_keys=nullptr;c->borrowed_clip_keys=nullptr;c->compact_clips=nullptr;c->keys=nullptr;
    return released;
}

void rebindClipKeys(CharacterData* c,uint32_t anim,const void* to) {
    const auto* from=reinterpret_cast<const uint8_t*>(c->clip_keys[anim]);const auto* base=static_cast<const uint8_t*>(to);
    auto* compact=const_cast<CompactClipKeys*>(c->compact_clips); // allocateClipArrays' own block
    // Every part of a compact clip lies in its key block (writeCompactClip).
    auto rebase=[&](auto*& part){part=reinterpret_cast<std::remove_reference_t<decltype(part)>>(base+(reinterpret_cast<const uint8_t*>(part)-from));};
    for(uint32_t i=0;i<c->anim_count;++i) {
        if(reinterpret_cast<const uint8_t*>(c->clip_keys[i])!=from)continue;
        c->clip_keys[i]=static_cast<const dsf::AnimKey*>(to);
        if(!compact || !compact[i].slots)continue;
        CompactClipKeys& k=compact[i];
        rebase(k.slots);rebase(k.rot_constants);rebase(k.rot_rows);rebase(k.pos_constants);rebase(k.pos_rows);
    }
    if(reinterpret_cast<const uint8_t*>(c->keys)==from)c->keys=static_cast<const dsf::AnimKey*>(to);
}

LoadError adoptCharacterKeys(CharacterData* core,CharacterData* fresh) {
    if(!core || !fresh || core==fresh || core->clip_keys || !fresh->clip_keys || !core->info || !fresh->info ||
       !core->anims || !fresh->anims)return LoadError::BadReference;
    if(core->anim_count!=fresh->anim_count || core->key_count!=fresh->key_count ||
       core->info->track_count!=fresh->info->track_count ||
       std::memcmp(core->anims,fresh->anims,size_t(core->anim_count)*sizeof(*core->anims)))return LoadError::BadReference;
    core->clip_keys=fresh->clip_keys;core->borrowed_clip_keys=fresh->borrowed_clip_keys;
    core->compact_clips=fresh->compact_clips;core->release_clip_keys=fresh->release_clip_keys;core->keys=fresh->keys;
    (fresh->release_data?fresh->release_data:std::free)(fresh->data);
    *fresh=CharacterData();
    return LoadError::None;
}

Mat34 mat34FromTq(const float t[3], const float q[4]) {
    float x = q[0], y = q[1], z = q[2], w = q[3];
    Mat34 r;
    r.m[0][0] = 1 - 2 * (y * y + z * z); r.m[0][1] = 2 * (x * y - z * w);     r.m[0][2] = 2 * (x * z + y * w);     r.m[0][3] = t[0];
    r.m[1][0] = 2 * (x * y + z * w);     r.m[1][1] = 1 - 2 * (x * x + z * z); r.m[1][2] = 2 * (y * z - x * w);     r.m[1][3] = t[1];
    r.m[2][0] = 2 * (x * z - y * w);     r.m[2][1] = 2 * (y * z + x * w);     r.m[2][2] = 1 - 2 * (x * x + y * y); r.m[2][3] = t[2];
    return r;
}

namespace {

// The key rows of `anim` around `time` (evaluatePose rules); false for no or an invalid clip.
struct KeyRows {
    const int16_t* rot0 = nullptr;
    const int16_t* pos0 = nullptr;
    const int16_t* rot1 = nullptr;
    const int16_t* pos1 = nullptr;
    ClipKeyRows rows;
    float frac = 0.0f, trans_scale = 0.0f;
    KeyRef key0(uint32_t track) const { return clipTrackKey(rot0, pos0, rows, track); }
    KeyRef key1(uint32_t track) const { return clipTrackKey(rot1, pos1, rows, track); }
};

bool keyRows(const CharacterData& c, int anim, float time, KeyRows* r) {
    if (anim < 0 || uint32_t(anim) >= c.anim_count) return false;
    const dsf::CharAnim& a = c.anims[anim];
    uint32_t i0, i1;
    kernels::keyPosition(a, time, (a.flags & dsf::kAnimLooping) != 0, &i0, &i1, &r->frac);
    const ClipKeyRows rows = characterClipRows(c, uint32_t(anim));
    r->rot0 = rows.rot + i0 * rows.rot_stride;
    r->pos0 = rows.pos + i0 * rows.pos_stride;
    r->rot1 = rows.rot + i1 * rows.rot_stride;
    r->pos1 = rows.pos + i1 * rows.pos_stride;
    r->rows = rows;
    r->trans_scale = a.trans_scale;
    return true;
}

}  // namespace

void evaluatePose(const CharacterData& c, int anim, float time, Mat34* model, Mat34* skin) {
    evaluatePoseLayered(c, anim, time, -1, 0.0f, 0.0f, nullptr, model, skin);
}

void evaluatePoseLayered(const CharacterData& c, int anim, float time, int layer_anim, float layer_time, float weight,
                         const uint8_t* mask, Mat34* model, Mat34* skin, const PoseFade* fade) {
    // Every bone, no precomputed skeleton (AnimationSystem uses buildPose with a Skeleton instead).
    // Self-contained (inline kernels only): gameplay tests link this file without pose.cpp.
    KeyRows base, layer;
    const bool has_base = keyRows(c, anim, time, &base);
    const bool has_layer = mask && weight > 0.0f && keyRows(c, layer_anim, layer_time, &layer);
    const float w = weight < 1.0f ? weight : 1.0f;
    for (uint32_t i = 0; i < c.bone_count; i++) {
        const dsf::CharBone& b = c.bones[i];
        const bool layered = has_layer && b.track >= 0 && mask[i];
        Mat34 local;
        if (b.track >= 0 && (has_base || layered)) {  // nlerp (signs made continuous by the converter)
            float q[4], t[3];
            if (has_base) {
                kernels::lerpKey(base.key0(b.track), base.key1(b.track), base.frac, base.trans_scale, q, t);
            } else {  // the reference pose under a layer, in key units like lerpKey's quaternion
                for (int k = 0; k < 4; k++) q[k] = b.local_q[k] * 32767.0f;
                for (int k = 0; k < 3; k++) t[k] = b.local_t[k];
            }
            if (layered) {
                float lq[4], lt[3];
                kernels::lerpKey(layer.key0(b.track), layer.key1(b.track), layer.frac, layer.trans_scale, lq, lt);
                const float d = q[0] * lq[0] + q[1] * lq[1] + q[2] * lq[2] + q[3] * lq[3];
                const float wa = 1.0f - w, wb = d < 0.0f ? -w : w;  // shortest arc
                for (int k = 0; k < 4; k++) q[k] = q[k] * wa + lq[k] * wb;
                for (int k = 0; k < 3; k++) t[k] = t[k] * wa + lt[k] * w;
            }
            if (fade) {
                if (fade->weight < 1.0f) {
                    const LocalTq& from = fade->from[i];
                    const float d = q[0] * from.q[0] + q[1] * from.q[1] + q[2] * from.q[2] + q[3] * from.q[3];
                    const float wf = d < 0.0f ? fade->weight - 1.0f : 1.0f - fade->weight;  // shortest arc
                    for (int k = 0; k < 4; k++) q[k] = q[k] * fade->weight + from.q[k] * wf;
                    for (int k = 0; k < 3; k++) t[k] = t[k] * fade->weight + from.t[k] * (1.0f - fade->weight);
                }
                LocalTq& shown = fade->shown[i];
                for (int k = 0; k < 4; k++) shown.q[k] = q[k];
                for (int k = 0; k < 3; k++) shown.t[k] = t[k];
            }
            kernels::tqToMat(q[0], q[1], q[2], q[3], t[0], t[1], t[2], local);
        } else {
            local = mat34FromTq(b.local_t, b.local_q);
        }
        if (b.parent >= 0) kernels::compose(model[b.parent], local, model[i]);
        else model[i] = local;
        kernels::compose(model[i], b.inv_bind, skin[i]);
    }
}

bool boneSubtreeMask(const CharacterData& c, int root, uint8_t* mask) {
    for (uint32_t i = 0; i < c.bone_count; i++)  // parents precede children (parseCharacter checks it)
        mask[i] = (int(i) == root || (c.bones[i].parent >= 0 && mask[c.bones[i].parent])) ? 1 : 0;
    return root >= 0 && uint32_t(root) < c.bone_count;
}

uint32_t activeEvents(const CharacterData& c, int anim, float time, const dsf::TaeEvent** out, uint32_t max) {
    if (anim < 0 || uint32_t(anim) >= c.anim_count) return 0;
    const dsf::CharAnim& a = c.anims[anim];
    float t = (a.flags & dsf::kAnimLooping) && a.duration > 0 ? std::fmod(time, a.duration) : time;
    uint32_t n = 0;
    const dsf::TaeEvent* evs = characterClipEvents(c, uint32_t(anim));
    for (uint32_t i = 0; evs && i < a.event_count && n < max; i++)
        if (evs[i].start <= t && t < evs[i].end) out[n++] = &evs[i];
    return n;
}

}  // namespace ds
