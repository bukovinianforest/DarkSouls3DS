#include "cutscene_camera_diagnostic.h"

#include <algorithm>
#include <cmath>
#include <climits>
#include <cstdio>
#include <cstring>
#include <utility>

#include "../../engine/assets/dsm_format.h"
#include "../../engine/core/crc32.h"

namespace ds::gameplay {
namespace {
constexpr uint32_t kMaxTracks = 16;
constexpr uint32_t kMaxKeysPerTrack = 100000;
constexpr float kPi = 3.14159265358979323846f;
constexpr float kTickRate = 30.0f;

struct Matrix3 { float m[3][3]; };

bool finite(float v) {
    uint32_t bits;
    std::memcpy(&bits, &v, sizeof(bits));
    return (bits & 0x7F800000u) != 0x7F800000u;
}
bool finite3(const float v[3]) { return finite(v[0]) && finite(v[1]) && finite(v[2]); }

bool span(size_t file_size, uint32_t offset, uint32_t count, size_t stride, size_t minimum) {
    if (count == 0) return offset == 0;
    if (offset < minimum || offset > file_size) return false;
    return size_t(count) <= (file_size - offset) / stride;
}

Matrix3 multiply(const Matrix3& a, const Matrix3& b) {
    Matrix3 r{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            for (int k = 0; k < 3; ++k) r.m[i][j] += a.m[i][k] * b.m[k][j];
    return r;
}

Matrix3 axisX(float angle) {
    const float c = std::cos(angle), s = std::sin(angle);
    return {{{1,0,0},{0,c,-s},{0,s,c}}};
}
Matrix3 axisY(float angle) {
    const float c = std::cos(angle), s = std::sin(angle);
    return {{{c,0,s},{0,1,0},{-s,0,c}}};
}
Matrix3 axisZ(float angle) {
    const float c = std::cos(angle), s = std::sin(angle);
    return {{{c,-s,0},{s,c,0},{0,0,1}}};
}

Matrix3 transpose(const Matrix3& a) {
    Matrix3 r{};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) r.m[i][j] = a.m[j][i];
    return r;
}

// Conjugate a rotation by the Z reflection: B * R * B, B=diag(1,1,-1).
Matrix3 mirrorZ(const Matrix3& a) {
    Matrix3 r = a;
    for (int i = 0; i < 3; ++i) {
        r.m[2][i] = -r.m[2][i];
        r.m[i][2] = -r.m[i][2];
    }
    return r;
}

bool orthonormal(const Matrix3& m) {
    for (int c = 0; c < 3; ++c) {
        float n = 0;
        for (int r = 0; r < 3; ++r) n += m.m[r][c] * m.m[r][c];
        if (!finite(n) || std::fabs(n - 1.0f) > 2e-3f) return false;
    }
    return true;
}

}  // namespace

bool CutsceneCameraDiagnostic::load(const char* path, CameraPositionHypothesis position_hypothesis,
                                    CameraOrientationHypothesis orientation_hypothesis, const Vec3& origin, float turn) {
    if (!path) return false;
    FILE* f = std::fopen(path, "rb");
    if (!f) return false;
    if (std::fseek(f, 0, SEEK_END) != 0) { std::fclose(f); return false; }
    const long n = std::ftell(f);
    if (n < 0 || std::fseek(f, 0, SEEK_SET) != 0) { std::fclose(f); return false; }
    std::vector<uint8_t> bytes(static_cast<size_t>(n));
    const bool ok = bytes.empty() || std::fread(bytes.data(), 1, bytes.size(), f) == bytes.size();
    std::fclose(f);
    return ok && loadData(bytes.data(), bytes.size(), position_hypothesis, orientation_hypothesis, origin, turn);
}

bool CutsceneCameraDiagnostic::loadData(const uint8_t* data, size_t size,
                                        CameraPositionHypothesis position_hypothesis,
                                        CameraOrientationHypothesis orientation_hypothesis, const Vec3& origin, float turn) {
    controller_.reset();
    origin_ = origin;
    turn_ = turn;
    definition_ = {};
    frame_ = {};
    sequence_active_ = false;
    sequence_elapsed_ = sequence_duration_ = 0;
    current_track_ = 0;
    tracks_.clear();
    active_keys_.clear();
    active_rotations_.clear();
    if (!data || size < sizeof(dsf::CutsceneCameraHeader) || size > UINT32_MAX) return false;
    dsf::CutsceneCameraHeader h{};
    std::memcpy(&h, data, sizeof(h));
    if (h.magic != dsf::kCutsceneCameraMagic || h.version != dsf::kCutsceneCameraVersion ||
        h.header_size != sizeof(h) || h.file_size != size || h.reserved != 0 ||
        h.track_count == 0 || h.track_count > kMaxTracks ||
        h.track_count > (size - sizeof(h)) / sizeof(dsf::CutsceneCameraTrack) ||
        crc32(data + sizeof(h), size - sizeof(h)) != h.payload_crc32) return false;

    const size_t table_end = sizeof(h) + size_t(h.track_count) * sizeof(dsf::CutsceneCameraTrack);
    std::vector<Track> decoded;
    std::vector<std::pair<size_t, size_t>> ranges;
    decoded.reserve(h.track_count);
    ranges.reserve(size_t(h.track_count) * 2);
    uint32_t previous_id = 0;
    for (uint32_t i = 0; i < h.track_count; ++i) {
        dsf::CutsceneCameraTrack t{};
        std::memcpy(&t, data + sizeof(h) + size_t(i) * sizeof(t), sizeof(t));
        if (t.track_id > 9998 || (i && t.track_id <= previous_id) || t.flags != 0 ||
            t.clip_start > t.clip_end || t.transform_count == 0 || t.transform_count > kMaxKeysPerTrack ||
            t.fov_count == 0 || t.fov_count > kMaxKeysPerTrack ||
            !span(size, t.transform_offset, t.transform_count, sizeof(dsf::CutsceneCameraTransform), table_end) ||
            !span(size, t.fov_offset, t.fov_count, sizeof(dsf::CutsceneCameraFov), table_end)) return false;
        previous_id = t.track_id;
        const size_t transform_end = size_t(t.transform_offset) + size_t(t.transform_count) * sizeof(dsf::CutsceneCameraTransform);
        const size_t fov_end = size_t(t.fov_offset) + size_t(t.fov_count) * sizeof(dsf::CutsceneCameraFov);
        ranges.emplace_back(t.transform_offset, transform_end);
        ranges.emplace_back(t.fov_offset, fov_end);

        Track out;
        out.id = t.track_id;
        out.clip_start = t.clip_start;
        out.clip_end = t.clip_end;
        out.source_transforms.reserve(t.transform_count);
        out.source_fov.reserve(t.fov_count);
        int32_t last_time = INT32_MIN;
        for (uint32_t k = 0; k < t.transform_count; ++k) {
            dsf::CutsceneCameraTransform rec{};
            std::memcpy(&rec, data + t.transform_offset + size_t(k) * sizeof(rec), sizeof(rec));
            if (rec.time < last_time || !finite3(rec.position) || !finite3(rec.position_diff_prev) ||
                !finite3(rec.rotation) || !finite3(rec.rotation_diff_prev) || !finite3(rec.scale) ||
                std::fabs(rec.scale[0]) < 1e-7f || std::fabs(rec.scale[1]) < 1e-7f ||
                std::fabs(rec.scale[2]) < 1e-7f) return false;
            last_time = rec.time;
            Track::SourceTransform source{};
            source.time = rec.time;
            std::memcpy(source.position, rec.position, sizeof(source.position));
            std::memcpy(source.rotation, rec.rotation, sizeof(source.rotation));
            out.source_transforms.push_back(source);
        }
        last_time = INT32_MIN;
        for (uint32_t k = 0; k < t.fov_count; ++k) {
            dsf::CutsceneCameraFov rec{};
            std::memcpy(&rec, data + t.fov_offset + size_t(k) * sizeof(rec), sizeof(rec));
            if (rec.time < last_time || !finite(rec.fov) || !finite(rec.tangent_in) || !finite(rec.tangent_out) ||
                !(rec.fov > 0.01f && rec.fov < kPi - 0.01f)) return false;
            last_time = rec.time;
            out.source_fov.push_back({rec.time, rec.fov});
        }
        decoded.push_back(std::move(out));
    }
    std::sort(ranges.begin(), ranges.end());
    for (size_t i = 1; i < ranges.size(); ++i)
        if (ranges[i - 1].second > ranges[i].first) return false;
    if (ranges.empty() || ranges.back().second != size) return false;

    tracks_ = std::move(decoded);
    position_hypothesis_ = position_hypothesis;
    orientation_hypothesis_ = orientation_hypothesis;
    current_track_ = 0;
    return prepareTracks() && rebuildTrack(0);
}

bool CutsceneCameraDiagnostic::decodePosition(const float source[3], CameraPositionHypothesis hypothesis, Vec3* out) {
    if (!out || !finite3(source)) return false;
    switch (hypothesis) {
        case CameraPositionHypothesis::RemoToRuntimeY200ZMirror: *out = Vec3(source[0], source[1] + 200.0f, -source[2]); break;
        case CameraPositionHypothesis::RawRemo: *out = Vec3(source[0], source[1], source[2]); break;
        case CameraPositionHypothesis::Y200NoZMirror: *out = Vec3(source[0], source[1] + 200.0f, source[2]); break;
        case CameraPositionHypothesis::ZMirrorNoYOffset: *out = Vec3(source[0], source[1], -source[2]); break;
        default: return false;
    }
    return finite(out->x) && finite(out->y) && finite(out->z);
}

bool CutsceneCameraDiagnostic::decodeOrientation(const float source[3], CameraPositionHypothesis position_hypothesis,
                                                 CameraOrientationHypothesis hypothesis, float* yaw, float* pitch) {
    if (!yaw || !pitch || !finite3(source)) return false;
    if (hypothesis == CameraOrientationHypothesis::XzyWorldAndLocalMirror) {
        const float p[3] = {0, 0, 0};
        remo::CameraTransform transform;
        if (!remo::convertCameraTransform(p, source, 0.0f, &transform)) return false;
        const float x = transform.rotation[0], y = transform.rotation[1];
        const float z = transform.rotation[2], w = transform.rotation[3];
        const float fx = -2.0f * (x * z + w * y);
        const float fy = -2.0f * (y * z - w * x);
        const float fz = -(1.0f - 2.0f * (x * x + y * y));
        *yaw = std::atan2(-fx, -fz);
        *pitch = std::asin(std::fmax(-1.0f, std::fmin(1.0f, fy)));
        return finite(*yaw) && finite(*pitch);
    }
    // Soulstruct's EulerRad documents XZY order. These modes expose alternate conventions for
    // visual comparison; the original game's camera interpretation is not assumed by the viewer.
    const Matrix3 rx = axisX(source[0]), ry = axisY(source[1]), rz = axisZ(source[2]);
    Matrix3 r = hypothesis == CameraOrientationHypothesis::XyzWorldAndLocalMirror
                    ? multiply(rz, multiply(ry, rx))
                    : multiply(ry, multiply(rz, rx));
    if (hypothesis == CameraOrientationHypothesis::XzyInverseWorldAndLocalMirror) r = transpose(r);
    const bool mirror_world_z = position_hypothesis == CameraPositionHypothesis::RemoToRuntimeY200ZMirror ||
                                position_hypothesis == CameraPositionHypothesis::ZMirrorNoYOffset;
    if (mirror_world_z) r = mirrorZ(r);

    // SIBCAM's near -90-degree X key suggests the camera's optical axis may be local +Y.
    // Keep this as a selectable diagnostic hypothesis; the default local -Z convention is
    // deliberately not silently replaced until checked against the game geometry.
    float fx = -r.m[0][2], fy = -r.m[1][2], fz = -r.m[2][2];
    if (hypothesis == CameraOrientationHypothesis::XzyWithForwardFlip) { fx = -fx; fy = -fy; fz = -fz; }
    if (hypothesis == CameraOrientationHypothesis::XzyCameraLocalPositiveY) {
        fx = r.m[0][1]; fy = r.m[1][1]; fz = r.m[2][1];
    }
    const float n = std::sqrt(fx * fx + fy * fy + fz * fz);
    if (!(n > 1e-6f) || !finite(n)) return false;
    fx /= n; fy /= n; fz /= n;
    *yaw = std::atan2(-fx, -fz);
    *pitch = std::asin(std::fmax(-1.0f, std::fmin(1.0f, fy)));
    return finite(*yaw) && finite(*pitch) && orthonormal(r);
}

bool CutsceneCameraDiagnostic::prepareTrack(uint32_t index) {
    if (index >= tracks_.size()) return false;
    Track& t = tracks_[index];
    t.keys.clear();
    t.rotations.clear();
    t.keys.reserve(t.source_transforms.size());
    t.rotations.reserve(t.source_transforms.size());
    for (const Track::SourceTransform& source : t.source_transforms) {
        if (source.time < t.clip_start || source.time > t.clip_end) continue;
        Vec3 position;
        float yaw, pitch;
        if (!decodePosition(source.position, position_hypothesis_, &position) ||
            !decodeOrientation(source.rotation, position_hypothesis_, orientation_hypothesis_, &yaw, &pitch)) return false;

        if (turn_ != 0) {
            const float c = std::cos(turn_), s = std::sin(turn_);
            position = Vec3(position.x * c + position.z * s, position.y, position.z * c - position.x * s);
            yaw += turn_;
        }
        position += origin_;
        std::array<float, 4> rotation{};
        if (orientation_hypothesis_ == CameraOrientationHypothesis::XzyWorldAndLocalMirror) {
            remo::CameraTransform transform;
            if (!remo::convertCameraTransform(source.position, source.rotation,
                    (position_hypothesis_ == CameraPositionHypothesis::RemoToRuntimeY200ZMirror ||
                     position_hypothesis_ == CameraPositionHypothesis::Y200NoZMirror) ? 200.0f : 0.0f,
                    &transform)) return false;
            for (int q = 0; q < 4; ++q) rotation[q] = transform.rotation[q];
            if (turn_ != 0) {
                const float c = std::cos(turn_ * 0.5f), s = std::sin(turn_ * 0.5f);
                const std::array<float, 4> r = rotation;
                rotation = {{c * r[0] + s * r[2], c * r[1] + s * r[3], c * r[2] - s * r[0], c * r[3] - s * r[1]}};
            }
        } else {
            // Alternate viewer hypotheses are retained for comparison; the source-backed path above
            // is the only one used as the default interpretation.
            const float cy = std::cos(yaw * 0.5f), sy = std::sin(yaw * 0.5f);
            const float cp = std::cos(pitch * 0.5f), sp = std::sin(pitch * 0.5f);
            rotation = {{-sy * sp, cy * sp, sy * cp, cy * cp}};
        }

        float fov = t.source_fov.front().fov;
        for (size_t i = 1; i < t.source_fov.size(); ++i) {
            const Track::SourceFov& a = t.source_fov[i - 1];
            const Track::SourceFov& b = t.source_fov[i];
            if (source.time > b.time) continue;
            const float span = float(b.time - a.time);
            const float u = span > 0 ? float(source.time - a.time) / span : 1.0f;
            fov = a.fov + (b.fov - a.fov) * u;
            break;
        }
        if (source.time >= t.source_fov.back().time) fov = t.source_fov.back().fov;
        if (!finite(fov) || !(fov > 0.01f && fov < kPi - 0.01f)) return false;
        const float time = float(int64_t(source.time) - t.clip_start) / kTickRate;
        if (!finite(time) || time < 0) return false;
        t.keys.push_back({time, position, yaw, pitch, fov});
        t.rotations.push_back(rotation);
    }
    if (t.keys.size() < 2) return false;
    // SIBCAM can omit an unchanged camera tail while HKX/TAE continue to clip_end.
    // The source active interval, not the final moving camera key, owns cut duration.
    const float end=float(t.clip_end-t.clip_start)/kTickRate;
    if(t.keys.back().time<end) {
        auto held=t.keys.back();held.time=end;t.keys.push_back(held);t.rotations.push_back(t.rotations.back());
    }
    return true;
}

bool CutsceneCameraDiagnostic::prepareTracks() {
    size_t maximum = 0;
    for (uint32_t i = 0; i < tracks_.size(); ++i) {
        if (!prepareTrack(i)) return false;
        maximum = std::max(maximum, tracks_[i].keys.size());
    }
    active_keys_.reserve(maximum);
    active_rotations_.reserve(maximum);
    return true;
}

bool CutsceneCameraDiagnostic::rebuildTrack(uint32_t index) {
    if (index >= tracks_.size() || tracks_[index].keys.size() < 2) return false;
    const auto& t = tracks_[index];
    // Capacity reserved for every cut at load: transitions perform no allocations.
    active_keys_.assign(t.keys.begin(), t.keys.end());
    active_rotations_.assign(t.rotations.begin(), t.rotations.end());
    definition_ = CutsceneDefinition{t.id + 1, active_keys_.back().time, 0.0f, active_keys_.data(),
                                     static_cast<uint32_t>(active_keys_.size()), nullptr, 0, 0, 0};
    current_track_ = index;
    return restart();
}

bool CutsceneCameraDiagnostic::startTrack(uint32_t index) {
    sequence_active_ = false;
    sequence_elapsed_ = 0.0f;
    sequence_duration_ = 0.0f;
    return rebuildTrack(index);
}

bool CutsceneCameraDiagnostic::startSequence() {
    if (tracks_.empty()) return false;
    sequence_duration_ = 0.0f;
    for (const Track& track : tracks_) {
        if (track.clip_end <= track.clip_start) return false;
        sequence_duration_ += float(track.clip_end - track.clip_start) / kTickRate;
    }
    if (!finite(sequence_duration_) || sequence_duration_ <= 0.0f || !rebuildTrack(0)) return false;
    sequence_elapsed_ = 0.0f;
    sequence_active_ = true;
    return true;
}

bool CutsceneCameraDiagnostic::skipSequence() {
    if (!sequence_active_ || tracks_.empty()) return false;
    const uint32_t last = static_cast<uint32_t>(tracks_.size() - 1u);
    if (current_track_ != last && !rebuildTrack(last)) return false;
    frame_ = controller_.update(duration(), CutsceneCameraPose{});
    sequence_elapsed_ = sequence_duration_;
    sequence_active_ = false;
    return true;
}

bool CutsceneCameraDiagnostic::nextTrack(int direction) {
    if (tracks_.empty() || direction == 0) return false;
    const int n = static_cast<int>(tracks_.size());
    const int next = (static_cast<int>(current_track_) + (direction > 0 ? 1 : -1) + n) % n;
    return startTrack(static_cast<uint32_t>(next));
}

bool CutsceneCameraDiagnostic::restart() {
    if (definition_.camera_key_count < 2) return false;
    controller_.reset();
    CutsceneHooks hooks{};  // no event hooks or flags: this is camera-only diagnostic playback.
    if (!controller_.start(definition_, hooks)) return false;
    frame_ = controller_.update(0.0f, CutsceneCameraPose{});
    if (sequence_active_) {
        sequence_elapsed_ = 0.0f;
        for (uint32_t i = 0; i < current_track_; ++i)
            sequence_elapsed_ += float(tracks_[i].clip_end - tracks_[i].clip_start) / kTickRate;
    }
    return true;
}

bool CutsceneCameraDiagnostic::setPositionHypothesis(CameraPositionHypothesis hypothesis) {
    if (hypothesis == position_hypothesis_) return true;
    position_hypothesis_ = hypothesis;
    return prepareTracks() && rebuildTrack(current_track_);
}

bool CutsceneCameraDiagnostic::setOrientationHypothesis(CameraOrientationHypothesis hypothesis) {
    if (hypothesis == orientation_hypothesis_) return true;
    orientation_hypothesis_ = hypothesis;
    return prepareTracks() && rebuildTrack(current_track_);
}

bool CutsceneCameraDiagnostic::update(float dt, bool paused, CameraSystem& cameras, CameraHandle camera) {
    if (!cameras.valid(camera)) return false;
    float remaining = paused || !finite(dt) || dt < 0.0f ? 0.0f : dt;
    if (sequence_active_) {
        // Source RemoBND defines continuous cuts in ascending cut number. Each SIBCAM active
        // interval is measured in 30 Hz ticks and matches its paired HKX duration.
        for (uint32_t transitions = 0; transitions < tracks_.size(); ++transitions) {
            const float left = duration() - frame_.elapsed;
            if (left > remaining + 1e-5f || (left <= 0.0f && remaining <= 0.0f)) {
                frame_ = controller_.update(remaining, CutsceneCameraPose{});
                remaining = 0.0f;
                break;
            }
            frame_ = controller_.update(left, CutsceneCameraPose{});
            remaining = std::fmax(0.0f, remaining - left);
            if (current_track_ + 1u >= tracks_.size()) {
                sequence_elapsed_ = sequence_duration_;
                sequence_active_ = false;
                break;
            }
            if (!rebuildTrack(current_track_ + 1u)) return false;
        }
        if (sequence_active_) {
            sequence_elapsed_ = 0.0f;
            for (uint32_t i = 0; i < current_track_; ++i)
                sequence_elapsed_ += float(tracks_[i].clip_end - tracks_[i].clip_start) / kTickRate;
            sequence_elapsed_ += frame_.elapsed;
        }
    } else {
        frame_ = controller_.update(remaining, CutsceneCameraPose{});
    }
    float rotation[4];
    if (!sampleRotation(active_keys_, active_rotations_, frame_.elapsed, rotation)) return false;
    return cameras.setPosition(camera, frame_.camera.position) &&
           cameras.setRotation(camera, rotation) &&
           cameras.setFov(camera, frame_.camera.fov) && cameras.setActive(camera);
}

bool CutsceneCameraDiagnostic::sampleRotation(const std::vector<CutsceneCameraKey>& keys,
        const std::vector<std::array<float, 4>>& rotations, float time, float out[4]) {
    if (rotations.size() != keys.size() || keys.empty()) return false;
    size_t hi = 1;
    while (hi < keys.size() && time > keys[hi].time) ++hi;
    if (hi >= keys.size()) hi = keys.size() - 1;
    const size_t lo = hi == 0 ? 0 : hi - 1;
    const float span = keys[hi].time - keys[lo].time;
    const float t = span > 0 ? std::fmax(0.0f, std::fmin(1.0f,
        (time - keys[lo].time) / span)) : 1.0f;
    return remo::slerp(rotations[lo].data(), rotations[hi].data(), t, out);
}

bool CutsceneCameraDiagnostic::sampleAhead(float seconds, CutsceneCameraPose* pose, float rotation[4]) const {
    if (!pose || !rotation || !finite(seconds) || seconds < 0 || current_track_ >= tracks_.size()) return false;
    uint32_t index = current_track_;
    float time = frame_.elapsed + seconds;
    if (!finite(time)) return false;
    while (sequence_active_ && index + 1 < tracks_.size()) {
        if (tracks_[index].keys.empty()) return false;
        if (time < tracks_[index].keys.back().time) break;
        time -= tracks_[index].keys.back().time;
        ++index;
    }
    const auto& track = tracks_[index];
    if (track.keys.empty()) return false;
    time = std::min(time, track.keys.back().time);
    *pose = CutsceneController::sampleCamera(track.keys.data(), uint32_t(track.keys.size()), time);
    return sampleRotation(track.keys, track.rotations, time, rotation);
}

bool CutsceneCameraDiagnostic::sampleTrack(uint32_t index, float time, CutsceneCameraPose* pose) const {
    if (!pose || index >= tracks_.size() || tracks_[index].keys.empty() || !finite(time)) return false;
    const auto& keys = tracks_[index].keys;
    *pose = CutsceneController::sampleCamera(keys.data(), uint32_t(keys.size()),
                                             std::max(0.0f, std::min(time, keys.back().time)));
    return true;
}

float CutsceneCameraDiagnostic::trackDuration(uint32_t index) const {
    return index < tracks_.size() && !tracks_[index].keys.empty() ? tracks_[index].keys.back().time : 0.0f;
}

uint32_t CutsceneCameraDiagnostic::trackId() const {
    return current_track_ < tracks_.size() ? tracks_[current_track_].id : 0;
}

float CutsceneCameraDiagnostic::duration() const {
    return active_keys_.empty() ? 0.0f : active_keys_.back().time;
}

}  // namespace ds::gameplay
