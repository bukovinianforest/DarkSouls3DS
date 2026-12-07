#include "cutscene_controller.h"

#include <cmath>

namespace ds::gameplay {

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;

bool finite(float v) { return std::isfinite(v); }
bool finite(const Vec3& v) { return finite(v.x) && finite(v.y) && finite(v.z); }
float mix(float a, float b, float t) { return a + (b - a) * t; }
float mixAngle(float a, float b, float t) { return a + std::remainder(b - a, kTwoPi) * t; }
Vec3 mix(const Vec3& a, const Vec3& b, float t) {
    return Vec3(mix(a.x, b.x, t), mix(a.y, b.y, t), mix(a.z, b.z, t));
}
}  // namespace

bool CutsceneController::valid(const CutsceneDefinition& d) {
    if (!d.track_id || !finite(d.duration) || d.duration <= 0 || !finite(d.handoff_duration) ||
        d.handoff_duration < 0 || !d.camera_keys || d.camera_key_count == 0 ||
        (d.event_count && !d.events)) return false;
    float previous = -1;
    for (uint32_t i = 0; i < d.camera_key_count; ++i) {
        const CutsceneCameraKey& k = d.camera_keys[i];
        if (!finite(k.time) || k.time < 0 || k.time > d.duration || k.time < previous ||
            !finite(k.position) || !finite(k.yaw) || !finite(k.pitch) || !finite(k.fov) ||
            k.fov <= 0 || k.fov >= kPi) return false;
        previous = k.time;
    }
    previous = -1;
    for (uint32_t i = 0; i < d.event_count; ++i) {
        const CutsceneEvent& e = d.events[i];
        if (!finite(e.time) || e.time < 0 || e.time > d.duration || e.time < previous || !e.entity_id ||
            (e.type != CutsceneEventType::Animation && e.type != CutsceneEventType::ObjectVisibility) ||
            (e.type == CutsceneEventType::ObjectVisibility && e.value > 1)) return false;
        previous = e.time;
    }
    return true;
}

bool CutsceneController::start(const CutsceneDefinition& d, const CutsceneHooks& h) {
    if (state_ == CutsceneState::Playing || state_ == CutsceneState::Handoff || !valid(d)) return false;
    if (d.completion_flag && h.get_flag && h.get_flag(h.user, d.completion_flag)) return false;
    definition_ = d;
    hooks_ = h;
    state_ = CutsceneState::Playing;
    elapsed_ = handoff_elapsed_ = 0;
    next_event_ = 0;
    lockControl(true);
    writeFlag(definition_.start_flag, true);
    frame_ = CutsceneFrame{};
    frame_.state = state_;
    frame_.control_locked = true;
    frame_.camera_override = true;
    frame_.camera = sample(0);
    return true;
}

CutsceneCameraPose CutsceneController::sample(float time) const {
    return sampleCamera(definition_.camera_keys, definition_.camera_key_count, time);
}

CutsceneCameraPose CutsceneController::sampleCamera(const CutsceneCameraKey* keys, uint32_t count, float time) {
    if (!keys || !count || !finite(time)) return {};
    if (time <= keys[0].time) return {keys[0].position, keys[0].yaw, keys[0].pitch, keys[0].fov};
    for (uint32_t i = 1; i < count; ++i) {
        if (time > keys[i].time) continue;
        const CutsceneCameraKey& a = keys[i - 1];
        const CutsceneCameraKey& b = keys[i];
        const float span = b.time - a.time;
        const float t = span > 0 ? (time - a.time) / span : 1.0f;
        return {mix(a.position, b.position, t), mixAngle(a.yaw, b.yaw, t), mix(a.pitch, b.pitch, t),
                mix(a.fov, b.fov, t)};
    }
    const CutsceneCameraKey& k = keys[count - 1];
    return {k.position, k.yaw, k.pitch, k.fov};
}

CutsceneFrame CutsceneController::update(float dt, const CutsceneCameraPose& follow) {
    if (!finite(dt) || dt < 0) dt = 0;
    if (state_ == CutsceneState::Playing) {
        elapsed_ = std::fmin(definition_.duration, elapsed_ + dt);
        while (next_event_ < definition_.event_count && definition_.events[next_event_].time <= elapsed_) {
            if (hooks_.event) hooks_.event(hooks_.user, definition_.events[next_event_]);
            ++next_event_;
        }
        frame_.camera = sample(elapsed_);
        if (elapsed_ >= definition_.duration) finish(false);
    } else if (state_ == CutsceneState::Handoff) {
        handoff_elapsed_ = std::fmin(definition_.handoff_duration, handoff_elapsed_ + dt);
        const float t = definition_.handoff_duration > 0
            ? handoff_elapsed_ / definition_.handoff_duration : 1.0f;
        frame_.camera.position = mix(handoff_from_.position, follow.position, t);
        frame_.camera.yaw = mixAngle(handoff_from_.yaw, follow.yaw, t);
        frame_.camera.pitch = mix(handoff_from_.pitch, follow.pitch, t);
        frame_.camera.fov = mix(handoff_from_.fov, follow.fov, t);
        if (t >= 1.0f) {
            state_ = CutsceneState::Complete;
            frame_.camera_override = false;
        }
    }
    frame_.state = state_;
    frame_.elapsed = elapsed_;
    frame_.control_locked = state_ == CutsceneState::Playing;
    return frame_;
}

void CutsceneController::finish(bool skipped) {
    if (skipped && hooks_.safe_reset) hooks_.safe_reset(hooks_.user, definition_.track_id);
    handoff_from_ = sample(definition_.duration);
    handoff_elapsed_ = 0;
    state_ = definition_.handoff_duration > 0 ? CutsceneState::Handoff : CutsceneState::Complete;
    frame_.camera = handoff_from_;
    frame_.camera_override = state_ == CutsceneState::Handoff;
    lockControl(false);
    writeFlag(definition_.completion_flag, true);
    frame_.state = state_;
    frame_.elapsed = elapsed_;
    frame_.control_locked = false;
}

void CutsceneController::skip() {
    if (state_ != CutsceneState::Playing) return;
    elapsed_ = definition_.duration;
    finish(true);
}

void CutsceneController::reset() {
    if (state_ == CutsceneState::Playing || state_ == CutsceneState::Handoff) {
        if (hooks_.safe_reset) hooks_.safe_reset(hooks_.user, definition_.track_id);
    }
    lockControl(false);
    state_ = CutsceneState::Idle;
    elapsed_ = handoff_elapsed_ = 0;
    next_event_ = 0;
    frame_ = CutsceneFrame{};
}

bool CutsceneController::applyCamera(CameraSystem& cameras, CameraHandle handle) const {
    if (!handle || !cameras.valid(handle)) return false;
    if (!frame_.camera_override) {
        if (cameras.active() == handle) cameras.setActive(CameraHandle{});
        return true;
    }
    return cameras.setPosition(handle, frame_.camera.position) &&
           cameras.setYawPitch(handle, frame_.camera.yaw, frame_.camera.pitch) &&
           cameras.setFov(handle, frame_.camera.fov) && cameras.setActive(handle);
}

void CutsceneController::lockControl(bool locked) {
    if (last_control_locked_ == locked) return;
    last_control_locked_ = locked;
    if (hooks_.set_control_locked) hooks_.set_control_locked(hooks_.user, locked);
}

void CutsceneController::writeFlag(uint32_t flag, bool value) {
    if (flag && hooks_.set_flag) hooks_.set_flag(hooks_.user, flag, value);
}

}  // namespace ds::gameplay
