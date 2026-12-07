#pragma once

#include <cstdint>

#include "../../engine/camera/camera.h"

namespace ds::gameplay {

enum class CutsceneState : uint8_t { Idle, Playing, Handoff, Complete };
enum class CutsceneEventType : uint8_t { Animation, ObjectVisibility };

struct CutsceneCameraKey {
    float time = 0;
    Vec3 position;
    float yaw = 0, pitch = 0, fov = 1.0f;  // runtime coordinates, radians
};

struct CutsceneEvent {
    float time = 0;
    CutsceneEventType type = CutsceneEventType::Animation;
    uint32_t entity_id = 0;
    uint32_t value = 0;                   // clip ID for Animation; 0/1 for ObjectVisibility
};

struct CutsceneDefinition {
    uint32_t track_id = 0;
    float duration = 0;
    float handoff_duration = 0.35f;
    const CutsceneCameraKey* camera_keys = nullptr;
    uint32_t camera_key_count = 0;
    const CutsceneEvent* events = nullptr;
    uint32_t event_count = 0;
    uint32_t start_flag = 0;              // 0 means none
    uint32_t completion_flag = 0;         // checked before start, set after finish/skip
};

struct CutsceneHooks {
    void* user = nullptr;
    bool (*get_flag)(void*, uint32_t) = nullptr;
    void (*set_flag)(void*, uint32_t, bool) = nullptr;
    void (*set_control_locked)(void*, bool) = nullptr;
    void (*event)(void*, const CutsceneEvent&) = nullptr;
    void (*safe_reset)(void*, uint32_t track_id) = nullptr;
};

struct CutsceneCameraPose {
    Vec3 position;
    float yaw = 0, pitch = 0, fov = 1.0f;
};

struct CutsceneFrame {
    CutsceneState state = CutsceneState::Idle;
    float elapsed = 0;
    bool control_locked = false;
    bool camera_override = false;
    CutsceneCameraPose camera;
};

// Reusable, data-driven timeline. Actor IDs and event payloads are supplied only by a verified caller;
// the controller does not interpret EMEVD or invent entity bindings for the source camera tracks.
class CutsceneController {
public:
    bool start(const CutsceneDefinition& definition, const CutsceneHooks& hooks);
    CutsceneFrame update(float dt, const CutsceneCameraPose& follow_camera);
    void skip();
    void reset();
    bool applyCamera(CameraSystem& cameras, CameraHandle handle) const;
    CutsceneState state() const { return state_; }
    bool controlLocked() const { return state_ == CutsceneState::Playing; }
    float elapsed() const { return elapsed_; }
    // Read-only sampling of already validated keys, also used by streaming lookahead.
    static CutsceneCameraPose sampleCamera(const CutsceneCameraKey* keys, uint32_t count, float time);

private:
    static bool valid(const CutsceneDefinition& definition);
    CutsceneCameraPose sample(float time) const;
    void finish(bool skipped);
    void lockControl(bool locked);
    void writeFlag(uint32_t flag, bool value);

    CutsceneDefinition definition_{};
    CutsceneHooks hooks_{};
    CutsceneState state_ = CutsceneState::Idle;
    float elapsed_ = 0, handoff_elapsed_ = 0;
    uint32_t next_event_ = 0;
    bool last_control_locked_ = false;
    CutsceneCameraPose handoff_from_{};
    CutsceneFrame frame_{};
};

}  // namespace ds::gameplay
