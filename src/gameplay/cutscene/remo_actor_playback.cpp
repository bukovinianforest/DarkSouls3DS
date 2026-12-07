#include "remo_actor_playback.h"
#include "remo_pose_bits.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "../../engine/assets/dsm_format.h"
#include "../../engine/core/crc32.h"

namespace ds::gameplay {
namespace {

constexpr float kTickRate = 30.0f;

bool finite(float v) {
    uint32_t bits;
    std::memcpy(&bits, &v, sizeof(bits));
    return (bits & 0x7F800000u) != 0x7F800000u;
}

bool finiteArray(const float* p, size_t count) {
    for (size_t i = 0; i < count; ++i)
        if (!finite(p[i])) return false;
    return true;
}

bool span(size_t size, uint32_t offset, size_t bytes, size_t minimum) {
    return offset >= minimum && offset <= size && bytes <= size - offset;
}

const char* fixedName(const char (&name)[24]) {
    return static_cast<const char*>(std::memchr(name, 0, sizeof(name))) ? name : nullptr;
}

bool quatNormalize(float q[4]) {
    float n = 0;
    for (int i = 0; i < 4; ++i) {
        if (!finite(q[i])) return false;
        n += q[i] * q[i];
    }
    if (!(n > 1e-12f) || !finite(n)) return false;
    const float inv = 1.0f / std::sqrt(n);
    for (int i = 0; i < 4; ++i) q[i] *= inv;
    return true;
}

void slerp(const float a[4], const float b[4], float t, float out[4]) {
    float end[4] = {b[0], b[1], b[2], b[3]};
    float dot = a[0] * end[0] + a[1] * end[1] + a[2] * end[2] + a[3] * end[3];
    if (dot < 0.0f) {
        dot = -dot;
        for (float& v : end) v = -v;
    }
    float wa = 1.0f - t, wb = t;
    if (dot < 0.9995f) {
        const float theta = std::acos(std::fmax(-1.0f, std::fmin(1.0f, dot)));
        const float inv_sin = 1.0f / std::sin(theta);
        wa = std::sin((1.0f - t) * theta) * inv_sin;
        wb = std::sin(t * theta) * inv_sin;
    }
    for (int i = 0; i < 4; ++i) out[i] = a[i] * wa + end[i] * wb;
    quatNormalize(out);
}

float lerp(float a, float b, float t) { return a + (b - a) * t; }

using PackedChannel = remo_pose_bits::Channel;

PackedChannel describeChannel(const uint8_t* samples, size_t stride, uint32_t count,
                              size_t component_offset) {
    uint32_t minimum = UINT32_MAX, maximum = 0;
    for (uint32_t s = 0; s < count; ++s) {
        const uint32_t value = remo_pose_bits::word(samples + size_t(s) * stride + component_offset);
        minimum = std::min(minimum, value);
        maximum = std::max(maximum, value);
    }
    return {minimum, 0, remo_pose_bits::width(maximum - minimum)};
}

void readPackedPose(const uint8_t* data, uint32_t table, uint32_t bone, uint32_t sample,
                    dsf::CutsceneActorPoseSample* pose) {
    uint32_t values[10];
    for (uint32_t c = 0; c < 10; ++c) {
        PackedChannel channel;
        std::memcpy(&channel, data + table + (size_t(bone) * 10 + c) * sizeof(channel), sizeof(channel));
        values[c] = remo_pose_bits::read(data, channel, sample);
    }
    std::memcpy(pose, values, sizeof(*pose));
}

Mat34 transform(const dsf::CutsceneActorPoseSample& p, float alpha,
                const dsf::CutsceneActorPoseSample& n) {
    float q0[4], q1[4], q[4], pos[3];
    std::memcpy(q0, p.rotation, sizeof(q0));
    std::memcpy(q1, n.rotation, sizeof(q1));
    slerp(q0, q1, alpha, q);
    for (int i = 0; i < 3; ++i) pos[i] = lerp(p.position[i], n.position[i], alpha);
    Mat34 m = mat34FromTq(pos, q);
    for (int c = 0; c < 3; ++c) {
        const float scale = lerp(p.scale[c], n.scale[c], alpha);
        for (int r = 0; r < 3; ++r) m.m[r][c] *= scale;
    }
    return m;
}

}  // namespace

bool RemoActorPlayback::load(const char* path, uint32_t cut_id, uint32_t entity_id, const CharacterData* model) {
    shutdown();
    if (!path) return false;
    FILE* f = std::fopen(path, "rb");
    if (!f) return false;
    if (std::fseek(f, 0, SEEK_END) != 0) { std::fclose(f); return false; }
    const long size = std::ftell(f);
    if (size <= 0 || static_cast<size_t>(size) > kMaxFileBytes || std::fseek(f, 0, SEEK_SET) != 0) {
        std::fclose(f); return false;
    }
    bytes_.reset(static_cast<uint8_t*>(allocate_(static_cast<size_t>(size))));
    if (!bytes_) {
        allocation_failed_ = true;
        std::fclose(f);
        return false;
    }
    size_ = static_cast<size_t>(size);
    const bool read_ok = std::fread(bytes_.get(), 1, size_, f) == size_;
    std::fclose(f);
    if (read_ok && parse(cut_id, entity_id, model)) return true;
    shutdown();
    return false;
}

bool RemoActorPlayback::loadData(const uint8_t* data, size_t size, uint32_t cut_id, uint32_t entity_id,
                                 const CharacterData* model) {
    shutdown();
    if (!data || size == 0 || size > kMaxFileBytes) return false;
    bytes_.reset(static_cast<uint8_t*>(allocate_(size)));
    if (!bytes_) { allocation_failed_ = true; return false; }
    size_ = size;
    std::memcpy(bytes_.get(), data, size);
    if (parse(cut_id, entity_id, model)) return true;
    shutdown();
    return false;
}

bool RemoActorPlayback::select(uint32_t cut_id, uint32_t entity_id, const CharacterData* model) {
    if (!bytes_) return false;
    return bindTrack(cut_id, entity_id, model);
}

bool RemoActorPlayback::compactLossless() {
    if (packed_) return true;
    if (!bytes_ || !track_) return false;
    size_t required = 0;
    for (uint32_t i = 0; i < track_count_; ++i) {
        const auto& t = tracks_[i];
        required += size_t(t.bone_count) * sizeof(dsf::CutsceneActorBone) +
                    size_t(t.sample_count) * sizeof(dsf::CutsceneActorRootSample) +
                    size_t(t.bone_count) * 10 * sizeof(PackedChannel);
        const size_t stride = sizeof(dsf::CutsceneActorRootSample) +
                              size_t(t.bone_count) * sizeof(dsf::CutsceneActorPoseSample);
        for (uint32_t b = 0; b < t.bone_count; ++b) {
            for (uint32_t c = 0; c < 10; ++c) {
                const auto channel = describeChannel(bytes_.get() + t.sample_offset, stride, t.sample_count,
                    sizeof(dsf::CutsceneActorRootSample) + size_t(b) * sizeof(dsf::CutsceneActorPoseSample) + c * 4);
                required += ((size_t(channel.bits) * t.sample_count + 31) / 32) * 4;
            }
        }
        // Parsed DCA limits bound every term above on a 32-bit target. Stop once
        // packing cannot save memory, including its per-channel metadata.
        if (required >= size_) return false;
    }
    std::unique_ptr<uint8_t, Release> packed(static_cast<uint8_t*>(allocate_(required)), bytes_.get_deleter());
    if (!packed) return false;
    std::memset(packed.get(), 0, required);
    dsf::CutsceneActorTrack tracks[kMaxActors];
    uint32_t channels[kMaxActors]{};
    std::memcpy(tracks, tracks_, sizeof(tracks));
    size_t cursor = 0;
    for (uint32_t i = 0; i < track_count_; ++i) {
        const auto& source = tracks_[i];
        auto& dest = tracks[i];
        const size_t bones_size = size_t(source.bone_count) * sizeof(dsf::CutsceneActorBone);
        dest.bone_offset = uint32_t(cursor);
        std::memcpy(packed.get() + cursor, bytes_.get() + source.bone_offset, bones_size);
        cursor += bones_size;
        dest.sample_offset = uint32_t(cursor);
        const size_t stride = sizeof(dsf::CutsceneActorRootSample) +
                              size_t(source.bone_count) * sizeof(dsf::CutsceneActorPoseSample);
        for (uint32_t s = 0; s < source.sample_count; ++s) {
            std::memcpy(packed.get() + cursor, bytes_.get() + source.sample_offset + size_t(s) * stride,
                        sizeof(dsf::CutsceneActorRootSample));
            cursor += sizeof(dsf::CutsceneActorRootSample);
        }
        channels[i] = uint32_t(cursor);
        cursor += size_t(source.bone_count) * 10 * sizeof(PackedChannel);
        for (uint32_t b = 0; b < source.bone_count; ++b) {
            for (uint32_t c = 0; c < 10; ++c) {
                const size_t component = sizeof(dsf::CutsceneActorRootSample) +
                                         size_t(b) * sizeof(dsf::CutsceneActorPoseSample) + c * 4;
                auto channel = describeChannel(bytes_.get() + source.sample_offset, stride, source.sample_count, component);
                channel.data_offset = uint32_t(cursor);
                for (uint32_t s = 0; channel.bits && s < source.sample_count; ++s) {
                    const uint32_t value = remo_pose_bits::word(bytes_.get() + source.sample_offset + size_t(s) * stride + component);
                    remo_pose_bits::write(packed.get(), channel, s, value);
                }
                std::memcpy(packed.get() + channels[i] + (size_t(b) * 10 + c) * sizeof(channel), &channel, sizeof(channel));
                cursor += ((size_t(channel.bits) * source.sample_count + 31) / 32) * 4;
            }
        }
    }
    if (cursor != required) return false;
    const size_t selected = size_t(track_ - tracks_);
    bytes_ = std::move(packed);
    size_ = required;
    std::memcpy(tracks_, tracks, sizeof(tracks_));
    std::memcpy(packed_channels_, channels, sizeof(packed_channels_));
    track_ = &tracks_[selected];
    packed_ = true;
    return true;
}

void RemoActorPlayback::shutdown() {
    bytes_.reset();
    size_ = 0;
    allocation_failed_ = false;
    packed_ = false;
    std::memset(packed_channels_, 0, sizeof(packed_channels_));
    track_count_ = 0;
    track_ = nullptr;
    model_ = nullptr;
    std::memset(tracks_, 0, sizeof(tracks_));
    std::memset(bone_map_, 0xFF, sizeof(bone_map_));
}

bool RemoActorPlayback::parse(uint32_t cut_id, uint32_t entity_id, const CharacterData* model) {
    track_ = nullptr;
    model_ = nullptr;
    track_count_ = 0;
    if (size_ < sizeof(dsf::CutsceneActorHeader) || size_ > kMaxFileBytes || !model ||
        !model->bones || !model->bone_count || model->bone_count > kMaxBones) return false;
    dsf::CutsceneActorHeader h{};
    std::memcpy(&h, bytes_.get(), sizeof(h));
    if (h.magic != dsf::kCutsceneActorMagic || (h.version != dsf::kCutsceneActorVersion && h.version != 2) ||
        h.header_size != sizeof(h) || h.file_size != size_ || h.flags || h.reserved ||
        h.actor_count == 0 || h.actor_count > kMaxActors ||
        h.table_offset != sizeof(h) + h.actor_count * sizeof(dsf::CutsceneActorTrack) ||
        h.table_offset > size_ || crc32(bytes_.get() + sizeof(h), size_ - sizeof(h)) != h.payload_crc32)
        return false;
    track_count_ = h.actor_count;
    std::array<std::pair<size_t, size_t>, kMaxActors * 2> ranges{};
    size_t range_count = 0;
    uint64_t previous_key = 0;
    for (uint32_t i = 0; i < h.actor_count; ++i) {
        dsf::CutsceneActorTrack t{};
        std::memcpy(&t, bytes_.get() + sizeof(h) + size_t(i) * sizeof(t), sizeof(t));
        const uint64_t key = (uint64_t(t.cut_id) << 32) | t.entity_id;
        const bool active_player = t.entity_id == 0 && fixedName(t.root_name) && fixedName(t.model_name) &&
                                   !std::strcmp(t.root_name, "c0000_0000") && !std::strcmp(t.model_name, "c0000");
        const bool root_only_object = h.version == 2 && fixedName(t.root_name) && fixedName(t.model_name) &&
            t.model_name[0]=='o' && !std::strncmp(t.root_name,t.model_name,std::strlen(t.model_name)) &&
            (t.root_name[std::strlen(t.model_name)]=='_' || !std::strcmp(t.root_name,t.model_name));
        if ((i && key <= previous_key) || t.cut_id < 1 || t.cut_id > 9998 || (t.entity_id == 0 && !active_player) ||
            t.start_tick > t.end_tick || !finite(t.start_time) || !finite(t.end_time) ||
            t.start_time < 0.0f || t.end_time < t.start_time || t.sample_count == 0 || t.sample_count > 4096 ||
            (t.bone_count == 0 && !root_only_object) || t.bone_count > kMaxBones || !fixedName(t.root_name) || !fixedName(t.model_name) ||
            std::fabs(t.start_time) > 1e-5f ||
            std::fabs((t.end_time - t.start_time) - float(t.end_tick - t.start_tick) / kTickRate) > 0.002f)
            return false;
        previous_key = key;
        const size_t sample_stride = sizeof(dsf::CutsceneActorRootSample) +
                                     size_t(t.bone_count) * sizeof(dsf::CutsceneActorPoseSample);
        if (t.sample_count > (SIZE_MAX / sample_stride)) return false;
        const size_t sample_bytes = size_t(t.sample_count) * sample_stride;
        const size_t bone_bytes = size_t(t.bone_count) * sizeof(dsf::CutsceneActorBone);
        if (!span(size_, t.sample_offset, sample_bytes, h.table_offset) ||
            !span(size_, t.bone_offset, bone_bytes, h.table_offset)) return false;
        ranges[range_count++] = {t.sample_offset, size_t(t.sample_offset) + sample_bytes};
        // Version-2 rigid roots have no bone block. An empty interval at the
        // sample offset occupies no bytes and must not be reported as overlap.
        if (bone_bytes) ranges[range_count++] = {t.bone_offset, size_t(t.bone_offset) + bone_bytes};
        char names[kMaxBones][24]{};
        for (uint32_t b = 0; b < t.bone_count; ++b) {
            dsf::CutsceneActorBone bone{};
            std::memcpy(&bone, bytes_.get() + t.bone_offset + size_t(b) * sizeof(bone), sizeof(bone));
            const char* name = fixedName(bone.name);
            const char* parent = fixedName(bone.parent_name);
            if (!name || !parent || !name[0]) return false;
            for (uint32_t prev = 0; prev < b; ++prev)
                if (!std::strcmp(names[prev], name)) return false;
            if (parent[0] && std::strcmp(parent, t.root_name) && b == 0) return false;
            if (parent[0] && std::strcmp(parent, t.root_name)) {
                bool found_parent = false;
                for (uint32_t prev = 0; prev < b; ++prev)
                    if (!std::strcmp(names[prev], parent)) found_parent = true;
                if (!found_parent) return false;
            }
            std::snprintf(names[b], sizeof(names[b]), "%s", name);
        }
        float previous_time = -1.0f;
        float first_time = -1.0f;
        for (uint32_t sample = 0; sample < t.sample_count; ++sample) {
            const size_t off = t.sample_offset + size_t(sample) * sample_stride;
            dsf::CutsceneActorRootSample root{};
            std::memcpy(&root, bytes_.get() + off, sizeof(root));
            if (!finite(root.time) || root.time < previous_time || !finiteArray(root.position, 3) ||
                !finiteArray(root.rotation, 4)) return false;
            float qn = 0;
            for (float q : root.rotation) qn += q * q;
            if (std::fabs(qn - 1.0f) > 0.02f) return false;
            previous_time = root.time;
            if (sample == 0) first_time = root.time;
            for (uint32_t b = 0; b < t.bone_count; ++b) {
                dsf::CutsceneActorPoseSample pose{};
                const size_t poff = off + sizeof(root) + size_t(b) * sizeof(pose);
                std::memcpy(&pose, bytes_.get() + poff, sizeof(pose));
                if (!finiteArray(pose.position, 3) || !finiteArray(pose.rotation, 4) || !finiteArray(pose.scale, 3))
                    return false;
                qn = 0;
                for (float q : pose.rotation) qn += q * q;
                if (std::fabs(qn - 1.0f) > 0.02f) return false;
            }
        }
        if (std::fabs(first_time - t.start_time) > 0.002f ||
            std::fabs(previous_time - t.end_time) > 0.002f) return false;
        tracks_[i] = t;
    }
    std::sort(ranges.begin(), ranges.begin() + range_count,
              [](const auto& a, const auto& b) { return a.first < b.first; });
    for (size_t i = 1; i < range_count; ++i)
        if (ranges[i - 1].second > ranges[i].first) return false;

    return bindTrack(cut_id, entity_id, model);
}

bool RemoActorPlayback::bindTrack(uint32_t cut_id, uint32_t entity_id, const CharacterData* model) {
    track_ = nullptr;
    model_ = nullptr;
    if (!model || !model->bones || !model->bone_count || model->bone_count > kMaxBones) return false;
    for (uint32_t i = 0; i < track_count_; ++i) {
        const auto& t = tracks_[i];
        if (t.cut_id != cut_id || t.entity_id != entity_id) continue;
        if (!model->info || std::strcmp(t.model_name, model->info->model)) return false;
        for (uint32_t b = 0; b < t.bone_count; ++b) {
            dsf::CutsceneActorBone source{};
            std::memcpy(&source, bytes_.get() + t.bone_offset + size_t(b) * sizeof(source), sizeof(source));
            int match = -1;
            for (uint32_t m = 0; m < model->bone_count; ++m)
                if (!std::strncmp(model->bones[m].name, source.name, sizeof(model->bones[m].name))) {
                    match = static_cast<int>(m);
                    break;
                }
            if (match < 0) return false;  // no silently dropped skeletal transforms
            bone_map_[b] = static_cast<int16_t>(match);
        }
        track_ = &tracks_[i];
    }
    model_ = track_ ? model : nullptr;
    return track_ != nullptr;
}

uint32_t RemoActorPlayback::cutId() const { return track_ ? track_->cut_id : 0; }
uint32_t RemoActorPlayback::entityId() const { return track_ ? track_->entity_id : 0; }
uint32_t RemoActorPlayback::boneCount() const { return track_ ? track_->bone_count : 0; }
uint32_t RemoActorPlayback::sampleCount() const { return track_ ? track_->sample_count : 0; }
float RemoActorPlayback::duration() const { return track_ ? track_->end_time : 0.0f; }
const char* RemoActorPlayback::rootName() const { return track_ ? track_->root_name : ""; }

bool RemoActorPlayback::sample(float time, CharTransform* root, Mat34* skin, uint32_t skin_count) const {
    if (!track_ || !model_ || !root || !skin || skin_count != model_->bone_count || !finite(time)) return false;
    const uint32_t nb = track_->bone_count;
    const size_t stride = sizeof(dsf::CutsceneActorRootSample) +
                          (packed_ ? 0 : size_t(nb) * sizeof(dsf::CutsceneActorPoseSample));
    const uint8_t* base = bytes_.get() + track_->sample_offset;
    uint32_t hi = 0;
    if (time <= 0.0f) hi = 0;
    else if (time >= track_->end_time) hi = track_->sample_count - 1;
    else {
        uint32_t lo = 0, top = track_->sample_count - 1;
        while (lo + 1 < top) {
            const uint32_t mid = lo + (top - lo) / 2;
            dsf::CutsceneActorRootSample s{};
            std::memcpy(&s, base + size_t(mid) * stride, sizeof(s));
            if (s.time < time) lo = mid; else top = mid;
        }
        hi = top;
    }
    const uint32_t lo = hi == 0 ? 0 : hi - 1;
    dsf::CutsceneActorRootSample r0{}, r1{};
    std::memcpy(&r0, base + size_t(lo) * stride, sizeof(r0));
    std::memcpy(&r1, base + size_t(hi) * stride, sizeof(r1));
    const float alpha = hi == lo || r1.time <= r0.time ? 0.0f :
        std::fmax(0.0f, std::fmin(1.0f, (time - r0.time) / (r1.time - r0.time)));
    root->position = Vec3(lerp(r0.position[0], r1.position[0], alpha), lerp(r0.position[1], r1.position[1], alpha),
                          lerp(r0.position[2], r1.position[2], alpha));
    slerp(r0.rotation, r1.rotation, alpha, root->rotation);
    root->scale = 1.0f;
    // Source root-only objects keep their existing MSB/default animation pose. No
    // zero/identity skeleton is fabricated; the caller leaves the AnimationSystem skin active.
    if(!nb)return true;

    for (uint32_t b = 0; b < model_->bone_count; ++b) {
        Mat34 identity{};
        identity.m[0][0] = identity.m[1][1] = identity.m[2][2] = 1.0f;
        skin[b] = identity;
    }
    const size_t off0 = size_t(lo) * stride + sizeof(r0);
    const size_t off1 = size_t(hi) * stride + sizeof(r1);
    const uint32_t channel_table = packed_channels_[size_t(track_ - tracks_)];
    for (uint32_t b = 0; b < nb; ++b) {
        dsf::CutsceneActorPoseSample p0{}, p1{};
        if (packed_) {
            readPackedPose(bytes_.get(), channel_table, b, lo, &p0);
            readPackedPose(bytes_.get(), channel_table, b, hi, &p1);
        } else {
            std::memcpy(&p0, base + off0 + size_t(b) * sizeof(p0), sizeof(p0));
            std::memcpy(&p1, base + off1 + size_t(b) * sizeof(p1), sizeof(p1));
        }
        const Mat34 model_pose = transform(p0, alpha, p1);
        const int dst = bone_map_[b];
        if (dst < 0 || uint32_t(dst) >= model_->bone_count) return false;
        Mat34 inv_bind{};
        std::memcpy(inv_bind.m, model_->bones[dst].inv_bind, sizeof(inv_bind.m));
        skin[dst] = mul34(model_pose, inv_bind);
    }
    return true;
}

}  // namespace ds::gameplay
