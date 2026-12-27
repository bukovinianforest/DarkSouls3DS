// Skinned characters: loading/validation of <model>.dsa and CPU-side pose evaluation.
// Platform independent (host-tested); the PICA200 does the per-vertex skinning.
#pragma once

#include <cstdint>
#include "character_visibility.h"
#include <cstddef>

#include "../assets/scene_file.h"
#include "../math3d.h"

namespace ds {

// Lossless in-memory form of one clip's keys. A key's rotation (4 int16) and translation (3 int16)
// are separate channels: a channel that never changes is stored once, an animated one as a column
// of its channel's rows; the key's unused reserved field is not stored. slots[track] (rotation) and
// slots[track_count + track] (translation) are the channel's column in its rows, or
// kConstantKeySlot | its index in its constants.
constexpr uint16_t kConstantKeySlot = 0x8000;
struct CompactClipKeys {
    const uint16_t* slots = nullptr;          // null: this clip is stored as full rows
    const int16_t* rot_constants = nullptr;   // 4 int16 each
    const int16_t* rot_rows = nullptr;        // frame_count rows of rot_animated * 4 int16
    const int16_t* pos_constants = nullptr;   // 3 int16 each
    const int16_t* pos_rows = nullptr;        // frame_count rows of pos_animated * 3 int16
    uint16_t rot_animated = 0, pos_animated = 0;
};

struct CharacterData {
    uint8_t* data = nullptr;
    uint32_t size = 0;
    uint16_t format_version = dsf::kCharVersion;
    const dsf::CharInfo* info = nullptr;
    const dsf::CharBone* bones = nullptr;
    uint32_t bone_count = 0;
    const dsf::TextureEntry* textures = nullptr;
    uint32_t texture_count = 0;
    const dsf::Material* materials = nullptr;
    uint32_t material_count = 0;
    const dsf::SkinBatch* batches = nullptr;
    uint32_t batch_count = 0;
    const dsf::CharLevel* levels = nullptr;            // optional LOD1: level_count times batch_count, finest first
    uint32_t level_count = 0;
    const dsf::CharBoneSphere* bone_spheres = nullptr; // optional BSP1: bone_count
    const uint8_t* vdat = nullptr;      // vertices then indices (copied to GPU memory by the renderer)
    uint32_t vdat_size = 0;
    const dsf::CharAnim* anims = nullptr;
    uint32_t anim_count = 0;
    const dsf::AnimKey* keys = nullptr;
    uint32_t key_count = 0;
    const dsf::TaeEvent* events = nullptr;
    uint32_t event_count = 0;
    const dsf::CharInstance* instances = nullptr;
    uint32_t instance_count = 0;
    const dsf::CharRootMotion* root_motion = nullptr;  // anim_count entries, or nullptr (optional sections)
    const dsf::RootMotionSample* root_samples = nullptr;
    uint32_t root_sample_count = 0;
    const dsf::CharObjAction* obj_action = nullptr;    // optional OACT section (doors), or nullptr
    const dsf::CharHitVolume* hit_volumes = nullptr;   // optional HITV section (weapon blades)
    uint32_t hit_volume_count = 0;
    // optional combat data (CMB1, DMY1, ATK1, BDV1), or nullptr / 0
    const dsf::CharCombat* combat = nullptr;
    const dsf::CharDummy* dummies = nullptr;
    uint32_t dummy_count = 0;
    const dsf::CharAttack* attacks = nullptr;
    uint32_t attack_count = 0;
    const dsf::CharHitVolume* body_volumes = nullptr;
    uint32_t body_volume_count = 0;
    // Optional CPU storage after a contiguous DSA allocation failed. Source
    // offsets/IDs remain unchanged; each distinct clip owns an exact key block.
    const dsf::AnimKey** clip_keys = nullptr;
    void (*release_clip_keys)(void*) = nullptr; // optional matching owner for segmented immutable keys
    void (*release_data)(void*) = nullptr;  // how `data` is freed; null: free()
    // One flag per clip when a clone borrowed keys from another character (key_donor below).
    // Borrowed blocks stay owned by that character and are never released through this one.
    uint8_t* borrowed_clip_keys = nullptr;
    // One entry per clip when a clone stored keys compactly (compact_keys below), or null.
    const CompactClipKeys* compact_clips = nullptr;
    const dsf::CharClipChannels* clip_channels = nullptr;  // a file with compact clips (dsf::kCharCompactKeys): anim_count
    // Optional per-clip tables of a view that borrows its clips' events and root-motion samples from
    // other characters (CompositeCharacter): clip i's anims[i].event_count TAE events start at
    // clip_events[i] and its root_motion[i].count samples at clip_root_samples[i]. Such a view has no
    // flat events / root_samples arrays (null, count 0): read every clip through characterClipEvents
    // and characterClipRootSamples.
    const dsf::TaeEvent* const* clip_events = nullptr;
    const dsf::RootMotionSample* const* clip_root_samples = nullptr;
};

// The TAE events of clip `anim` (c.anims[anim].event_count of them), wherever they are stored: the
// clip's range of c.events or a view's clip_events. Null for no such clip or a range outside c.events.
// Not inlined (one shared copy): it is called from some forty sites and inlining each cost code size,
// which on the console comes out of the normal heap.
[[gnu::noinline]] inline const dsf::TaeEvent* characterClipEvents(const CharacterData& c, uint32_t anim) {
    if (anim >= c.anim_count || !c.anims) return nullptr;
    if (c.clip_events) return c.clip_events[anim];
    const dsf::CharAnim& a = c.anims[anim];
    if (!c.events || a.first_event > c.event_count || a.event_count > c.event_count - a.first_event) return nullptr;
    return c.events + a.first_event;
}
// True when c has TAE event storage (a flat events array or a view's per-clip table).
inline bool characterHasEvents(const CharacterData& c) { return c.events || c.clip_events; }
// The root-motion samples of clip `anim` (*count of them, 0 = none): its root_motion range of
// c.root_samples or a view's clip_root_samples. Null with *count 0 when the clip has none or its
// range lies outside c.root_samples.
[[gnu::noinline]] inline const dsf::RootMotionSample* characterClipRootSamples(const CharacterData& c, uint32_t anim, uint32_t* count) {
    *count = 0;
    if (!c.root_motion || anim >= c.anim_count) return nullptr;
    const dsf::CharRootMotion& r = c.root_motion[anim];
    const dsf::RootMotionSample* s = nullptr;
    if (c.clip_root_samples) s = c.clip_root_samples[anim];
    else if (c.root_samples && r.first <= c.root_sample_count && r.count <= c.root_sample_count - r.first)
        s = c.root_samples + r.first;
    if (s) *count = r.count;
    return s;
}

// Full key rows of a clip; null for a compact clip, which has no such rows (use characterClipRows).
inline const dsf::AnimKey* characterClipKeys(const CharacterData& c,uint32_t anim) {
    if(c.compact_clips && c.compact_clips[anim].slots)return nullptr;
    return c.clip_keys?c.clip_keys[anim]:c.keys+c.anims[anim].key_offset/sizeof(dsf::AnimKey);
}

// How to read a clip's keys (int16 units): frame f's rotations start at rot + f * rot_stride and its
// translations at pos + f * pos_stride; read a track with clipTrackKey. Full rows are AnimKey rows.
struct ClipKeyRows {
    const int16_t* rot = nullptr;
    const int16_t* pos = nullptr;
    const int16_t* rot_constants = nullptr;
    const int16_t* pos_constants = nullptr;
    const uint16_t* slots = nullptr;  // null: full AnimKey rows
    uint32_t rot_stride = 0, pos_stride = 0;
    uint32_t tracks = 0;
};

// One track's key in key units: rotation q[0..3] (x32767) and translation t[0..2] (/trans_scale).
struct KeyRef {
    const int16_t* q;
    const int16_t* t;
};

inline ClipKeyRows characterClipRows(const CharacterData& c,uint32_t anim) {
    const uint32_t tracks=c.info->track_count;
    if(c.compact_clips && c.compact_clips[anim].slots) {
        const CompactClipKeys& k=c.compact_clips[anim];
        return {k.rot_rows,k.pos_rows,k.rot_constants,k.pos_constants,k.slots,
                uint32_t(k.rot_animated)*4u,uint32_t(k.pos_animated)*3u,tracks};
    }
    const auto* rows=reinterpret_cast<const int16_t*>(
        c.clip_keys?c.clip_keys[anim]:c.keys+c.anims[anim].key_offset/sizeof(dsf::AnimKey));
    constexpr uint32_t kKey=sizeof(dsf::AnimKey)/sizeof(int16_t);
    static_assert(offsetof(dsf::AnimKey,t)==4*sizeof(int16_t),"AnimKey translation follows the rotation");
    return {rows,rows?rows+4:nullptr,nullptr,nullptr,nullptr,tracks*kKey,tracks*kKey,tracks};
}

// `rot` and `pos` are one frame's rows of `r`.
inline KeyRef clipTrackKey(const int16_t* rot,const int16_t* pos,const ClipKeyRows& r,uint32_t track) {
    constexpr uint32_t kKey=sizeof(dsf::AnimKey)/sizeof(int16_t);
    if(!r.slots)return {rot+track*kKey,pos+track*kKey};
    // Selected by index, not by a branch: the compiler must not learn that both keys of a constant
    // channel are the same object, or -ffast-math reassociates the pose arithmetic differently.
    const uint16_t rs=r.slots[track],ps=r.slots[r.tracks+track];
    const int16_t* const rot_bases[2]={rot,r.rot_constants};
    const int16_t* const pos_bases[2]={pos,r.pos_constants};
    return {rot_bases[rs>>15]+uint32_t(rs&uint16_t(kConstantKeySlot-1))*4u,
            pos_bases[ps>>15]+uint32_t(ps&uint16_t(kConstantKeySlot-1))*3u};
}

inline KeyRef clipFrameKey(const ClipKeyRows& r,uint32_t frame,uint32_t track) {
    return clipTrackKey(r.rot+frame*r.rot_stride,r.pos+frame*r.pos_stride,r,track);
}

// True if `k` holds exactly the rotation and translation of `key`.
inline bool sameKey(KeyRef k,const dsf::AnimKey& key) {
    return k.q[0]==key.q[0] && k.q[1]==key.q[1] && k.q[2]==key.q[2] && k.q[3]==key.q[3] &&
           k.t[0]==key.t[0] && k.t[1]==key.t[1] && k.t[2]==key.t[2];
}

LoadError parseCharacter(uint8_t* buffer, uint32_t size, CharacterData* out);
// The ATK1 record with this behaviorJudgeId (a TAE type 1 event's third int32), or nullptr.
const dsf::CharAttack* findAttack(const CharacterData& c, uint32_t behavior_judge_id);
// Root motion of clip `anim` between clip times t0 and t1 (seconds, clamped to the clip, linear
// between samples): translation in model space (runtime coordinates, bind pose facing +z) and the
// change of yaw about +y. False if the clip has no root motion (older files, or none extracted).
bool rootMotionDelta(const CharacterData& c, uint32_t anim, float t0, float t1, Vec3* delta, float* yaw = nullptr);
// The whole file as one block. Refuses (BadReference) a file with kAnimExternal clips: their keys are in another file.
LoadError loadCharacter(const char* path, CharacterData* out);
void freeCharacter(CharacterData* c);
// The body alone, for a character that another file poses: bones, mesh, materials and tables, no clip (anim_count 0). The
// KEYS bytes are never read, so meta_crc32, which covers them, is not checked; every other check of parseCharacter is.
// The one block comes from `allocate`; freeCharacter gives it back with `release`. `out` is untouched on failure.
LoadError loadCharacterBody(const char* path, CharacterData* out, void* (*allocate)(size_t), void (*release)(void*));
// Clone a validated contiguous DSA into a small metadata/mesh block and exact
// per-clip key blocks. Caller retains source ownership; failure leaves out empty.
LoadError cloneSegmentedCharacter(const CharacterData& source,CharacterData* out);
// Same exact metadata/key copy and failure cleanup; permits a caller to place
// immutable keys in an existing bounded memory pool. Metadata stays on malloc.
// The keys of two clips of one file are one range. A clip without keys (kAnimExternal) has none to share.
inline bool sharesKeys(const dsf::CharAnim& a, const dsf::CharAnim& b) {
    return a.key_offset == b.key_offset && a.frame_count == b.frame_count && !((a.flags | b.flags) & dsf::kAnimExternal);
}
// A file with kAnimExternal clips needs key_donor, the character that has them.
// With key_donor, a clip with the same id and length as a donor clip and byte-identical keys
// points at the donor's keys instead of a copy (borrowed_bytes reports how many). The donor must
// stay loaded for as long as this character can be sampled.
// With compact_keys, a clip with constant tracks is stored in the lossless compact form when that
// is smaller; allocate_keys then receives compactClipKeyBytes() and compact_saved reports the gain.
LoadError cloneSegmentedCharacter(const CharacterData& source,CharacterData* out,
                                 void* (*allocate_keys)(size_t,void*), void (*release_keys)(void*),void* context=nullptr,
                                 const CharacterData* key_donor=nullptr,uint32_t* borrowed_bytes=nullptr,
                                 bool compact_keys=false,uint32_t* compact_saved=nullptr);
// cloneSegmentedCharacter of the file at `path` without a contiguous copy of it in memory: every
// byte but the KEYS section goes into the core block (malloc) and each distinct clip's keys are read
// once into a scratch block (allocate_scratch, the largest clip's size, released before returning),
// then stored exactly as cloneSegmentedCharacter stores them. Checks what parseCharacter checks,
// meta_crc32 included. On failure nothing stays allocated and out is untouched. A character without
// clips (a mesh-only weapon pack) needs an empty KEYS section and loads as the core block alone
// (keys and clip_keys null); an animated one needs a non-empty KEYS section.
LoadError loadSegmentedCharacter(const char* path,CharacterData* out,
                                 void* (*allocate_keys)(size_t,void*),void (*release_keys)(void*),void* context,
                                 void* (*allocate_scratch)(size_t),void (*release_scratch)(void*),
                                 const CharacterData* key_donor=nullptr,uint32_t* borrowed_bytes=nullptr,
                                 bool compact_keys=false,uint32_t* compact_saved=nullptr,uint32_t* scratch_bytes=nullptr);
// loadSegmentedCharacter spread over calls, for a load during play: begin() opens the file and reads
// every byte but the KEYS section; each step() stores the clips whose bytes fit in `byte_budget`
// (at least one clip per call), and the call that reads the last key checks meta_crc32 and moves the
// character to `out` (*done). Same checks, storage and allocation order as loadSegmentedCharacter,
// which is one step without a budget. A failed call, abort() or the destructor releases everything
// taken so far (core block, stored clips, scratch block, file) and leaves `out` untouched.
// allocate_core (null: malloc) gives the core block, which the character then frees with release_core.
class SegmentedCharacterStream {
public:
    SegmentedCharacterStream() = default;
    SegmentedCharacterStream(const SegmentedCharacterStream&) = delete;
    SegmentedCharacterStream& operator=(const SegmentedCharacterStream&) = delete;
    ~SegmentedCharacterStream() { abort(); }
    LoadError begin(const char* path, void* (*allocate_keys)(size_t,void*), void (*release_keys)(void*), void* context,
                    void* (*allocate_scratch)(size_t), void (*release_scratch)(void*),
                    const CharacterData* key_donor = nullptr, bool compact_keys = false,
                    void* (*allocate_core)(size_t) = nullptr, void (*release_core)(void*) = nullptr);
    // step() reads the core block too, so that begin() only opens the file: what the core holds (its version, tables,
    // clips and scratch block) is then refused by a step. Kept until the next begin() ends or fails.
    void deferCore() { defer_core_ = true; }
    LoadError step(uint32_t byte_budget, CharacterData* out, bool* done);
    void abort();
    bool active() const { return file_ != nullptr; }
    uint32_t bytesRead() const { return read_; }          // file bytes read so far
    uint32_t scratchBytes() const { return scratch_size_; }  // the largest clip: the scratch block
    // What the load asks for, known once begin has read the core block (0 before that) and kept after a
    // failure until the next begin: the KEYS section's bytes (the keys before compaction and block
    // headers) and the scratch block requested, whether or not allocate_scratch gave it.
    uint32_t keySectionBytes() const { return key_section_; }
    uint32_t scratchRequested() const { return scratch_request_; }
    uint32_t borrowedBytes() const { return borrowed_; }
    uint32_t compactSaved() const { return saved_; }
private:
    FILE* file_ = nullptr;
    CharacterData c_;
    CompactClipKeys* compact_ = nullptr;
    uint8_t* scratch_ = nullptr;
    void* (*allocate_keys_)(size_t,void*) = nullptr;
    void (*release_scratch_)(void*) = nullptr;
    void* context_ = nullptr;
    const CharacterData* donor_ = nullptr;
    static constexpr uint32_t kCorePiece = 16u << 10;  // of a deferred core block, the least one step reads
    LoadError readCore(uint32_t budget);
    LoadError bindCore();  // every core byte is in c_.data: parse it, check the clips, allocate their tables and scratch
    bool compact_keys_ = false, defer_core_ = false;
    void* (*allocate_scratch_)(size_t) = nullptr;
    uint32_t core_size_ = 0, core_read_ = 0;  // core_size_ 0: bound (or none)
    uint32_t borrowed_ = 0, saved_ = 0, scratch_size_ = 0, largest_ = 0, read_ = 0, next_ = 0, crc_ = 0;
    uint32_t key_section_ = 0, scratch_request_ = 0;
    uint32_t gap_offset_ = 0, gap_size_ = 0, meta_end_ = 0, meta_crc32_ = 0;
    uint64_t checked_ = 0;
};
// Bytes clip `anim` of a contiguous character takes with compact_keys (its full size if not smaller).
uint64_t compactClipKeyBytes(const CharacterData& source,uint32_t anim);
// Call only after a successful independent GPU upload and before registering
// animation/scene pointers. Discard CPU vertex/index bytes; keep animation,
// material/batch metadata and combat volumes. Returns actual bytes released.
uint32_t releaseCharacterUploadData(CharacterData* character);
// Releases the key blocks a segmented character owns (borrowed ones stay with their donor) and
// keeps every other byte: clips, events, instances, combat volumes. Nothing may sample the
// character until adoptCharacterKeys gives it keys again. Returns the blocks released, 0 for a
// character without segmented keys (left unchanged).
uint32_t releaseCharacterKeys(CharacterData* c);
// The key block of segmented clip `anim` was copied to `to`: the clip and every clip that shares the block
// read it there, compact parts included. The caller frees the old block; nothing may sample the character
// meanwhile, and no other character may borrow the block.
void rebindClipKeys(CharacterData* c, uint32_t anim, const void* to);
// Moves the keys of `fresh`, a segmented load of the same file, into `core`, whose keys were
// released, then frees the rest of `fresh`. Both stay untouched (BadReference) unless they have
// the same clips (ids, frame counts, key ranges, durations) and track count.
LoadError adoptCharacterKeys(CharacterData* core,CharacterData* fresh);

// 3x4 row-major affine matrix (rotation | translation).
struct Mat34 {
    float m[3][4];
};

inline Mat34 mul34(const Mat34& a, const Mat34& b) {
    Mat34 r;
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 4; j++)
            r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j] + (j == 3 ? a.m[i][3] : 0.0f);
    }
    return r;
}

Mat34 mat34FromTq(const float t[3], const float q[4]);

// Local transform of one animation track: rotation as a unit-scale (not exactly normalised)
// quaternion x, y, z, w and translation in metres.
struct LocalTq {
    float q[4];
    float t[3];
};
struct PoseFade {
    const LocalTq* from;  // the earlier pose, one entry per bone (a former `shown`); read while weight < 1
    LocalTq* shown;       // receives the pose of this call, to fade from later
    float weight;         // of the new pose, 0..1
};

// Evaluates animation `anim` at `time` (seconds, wrapped for looping animations) and writes
// model-space bone matrices and skin matrices (model * inverse bind) for every bone.
// anim < 0 evaluates the static (bind/reference) pose. `model` and `skin` hold bone_count entries.
void evaluatePose(const CharacterData& c, int anim, float time, Mat34* model, Mat34* skin);
// evaluatePose with a second clip layered over part of the skeleton (an upper-body action over the
// legs' walk): bones with mask[bone] != 0 blend `layer_anim` at `layer_time` over the base clip by
// `weight` (0..1, per bone nlerp of the local transforms); the others play the base clip alone.
// layer_anim < 0, weight <= 0 or no mask: exactly evaluatePose.
// `fade`: the blend from an earlier pose to this one (layer included); a weight of 1 shows this one alone.
void evaluatePoseLayered(const CharacterData& c, int anim, float time, int layer_anim, float layer_time, float weight,
                         const uint8_t* mask, Mat34* model, Mat34* skin, const PoseFade* fade = nullptr);
// mask[i] = 1 for bone `root` and every bone below it, else 0 (bone_count entries); false if `root`
// is not a bone (the mask is then all 0).
bool boneSubtreeMask(const CharacterData& c, int root, uint8_t* mask);

// Events of `anim` active at `time` (start <= t < end); returns how many were written to `out`.
uint32_t activeEvents(const CharacterData& c, int anim, float time, const dsf::TaeEvent** out, uint32_t max);

}  // namespace ds
