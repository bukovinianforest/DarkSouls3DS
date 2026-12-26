#pragma once

#include <cstddef>
#include <cstdint>
#include <array>
#include <vector>

#include "cutscene_controller.h"
#include "remo_camera_transform.h"

namespace ds::gameplay {

enum class CameraPositionHypothesis : uint8_t {
    RemoToRuntimeY200ZMirror = 0,
    RawRemo = 1,
    Y200NoZMirror = 2,
    ZMirrorNoYOffset = 3,
};

enum class CameraOrientationHypothesis : uint8_t {
    XzyWorldAndLocalMirror = 0,
    XzyWithForwardFlip = 1,
    XyzWorldAndLocalMirror = 2,
    XzyInverseWorldAndLocalMirror = 3,
    XzyCameraLocalPositiveY = 4,
};

// Isolated camera-only DCC viewer. It consumes source-local SIBCAM ticks, never TAE payloads,
// never touches event flags, and uses CutsceneController only for per-track interpolation.
class CutsceneCameraDiagnostic {
public:
    // `origin` and `turn` (runtime coordinates, radians about y): where the file's positions count from and how its axes lie.
    bool load(const char* path, CameraPositionHypothesis position_hypothesis,
              CameraOrientationHypothesis orientation_hypothesis, const Vec3& origin = {}, float turn = 0);
    bool loadData(const uint8_t* data, size_t size, CameraPositionHypothesis position_hypothesis,
                  CameraOrientationHypothesis orientation_hypothesis, const Vec3& origin = {}, float turn = 0);
    bool startTrack(uint32_t index);
    bool startSequence();
    // Ends an ordered sequence at the final source track so the normal handoff can run.
    bool skipSequence();
    bool nextTrack(int direction);
    bool restart();
    bool setPositionHypothesis(CameraPositionHypothesis hypothesis);
    bool setOrientationHypothesis(CameraOrientationHypothesis hypothesis);
    bool update(float dt, bool paused, CameraSystem& cameras, CameraHandle camera);
    // No allocations or timeline/event mutations. Used only to request future geometry.
    bool sampleAhead(float seconds, CutsceneCameraPose* pose, float rotation[4]) const;
    // A prepared track's camera at `time` (clamped to the track), and the track's length. No allocations.
    bool sampleTrack(uint32_t index, float time, CutsceneCameraPose* pose) const;
    float trackDuration(uint32_t index) const;

    uint32_t trackCount() const { return static_cast<uint32_t>(tracks_.size()); }
    uint32_t trackId() const;
    uint32_t trackIndex() const { return current_track_; }
    float time() const { return frame_.elapsed; }
    float duration() const;
    float sequenceTime() const { return sequence_elapsed_; }
    float sequenceDuration() const { return sequence_duration_; }
    bool sequenceActive() const { return sequence_active_; }
    Vec3 position() const { return frame_.camera.position; }
    float yaw() const { return frame_.camera.yaw; }
    float pitch() const { return frame_.camera.pitch; }
    float fov() const { return frame_.camera.fov; }
    CameraPositionHypothesis positionHypothesis() const { return position_hypothesis_; }
    CameraOrientationHypothesis orientationHypothesis() const { return orientation_hypothesis_; }

private:
    struct Track {
        struct SourceTransform { int32_t time; float position[3]; float rotation[3]; };
        struct SourceFov { int32_t time; float fov; };
        uint32_t id = 0;
        int32_t clip_start = 0, clip_end = 0;
        std::vector<SourceTransform> source_transforms;
        std::vector<SourceFov> source_fov;
        std::vector<CutsceneCameraKey> keys;
        std::vector<std::array<float, 4>> rotations;
    };

    bool rebuildTrack(uint32_t index);
    bool prepareTrack(uint32_t index);
    bool prepareTracks();
    static bool sampleRotation(const std::vector<CutsceneCameraKey>& keys,
                               const std::vector<std::array<float, 4>>& rotations, float time, float out[4]);
    static bool decodePosition(const float source[3], CameraPositionHypothesis hypothesis, Vec3* out);
    static bool decodeOrientation(const float source[3], CameraPositionHypothesis position_hypothesis,
                                  CameraOrientationHypothesis hypothesis, float* yaw, float* pitch);

    std::vector<Track> tracks_;
    std::vector<CutsceneCameraKey> active_keys_;
    std::vector<std::array<float, 4>> active_rotations_;
    CutsceneDefinition definition_{};
    CutsceneController controller_;
    CutsceneFrame frame_{};
    uint32_t current_track_ = 0;
    float sequence_elapsed_ = 0.0f;
    float sequence_duration_ = 0.0f;
    bool sequence_active_ = false;
    Vec3 origin_;
    float turn_ = 0;
    CameraPositionHypothesis position_hypothesis_ = CameraPositionHypothesis::RemoToRuntimeY200ZMirror;
    CameraOrientationHypothesis orientation_hypothesis_ = CameraOrientationHypothesis::XzyWorldAndLocalMirror;
};

}  // namespace ds::gameplay
