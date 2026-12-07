#pragma once
#include "cutscene_camera_diagnostic.h"
#include "cutscene_sound_playback.h"
#include "remo_actor_playback.h"

namespace ds {struct SceneData;struct DrawList;}
namespace ds::gameplay {
// Source crow scenes. This adapter owns no world/progression state.
// One map at a time. Its two/three cuts are losslessly packed before playback, avoiding
// filesystem operations and pose allocation on a visible cut boundary.
class CrowTransfer {
public:
    static constexpr size_t kMaxResidentBytes=8u*1024u*1024u;
    enum class State { Idle, Playing, Finished, Failed };
    struct Pose {
        explicit Pose(RemoActorPlayback::Allocate a, RemoActorPlayback::Release r): playback(a,r) {}
        RemoActorPlayback playback;
        const CharacterData* model=nullptr;
        Mat34* skin=nullptr;
        CharTransform root{};
        bool visible=false;
    };
    explicit CrowTransfer(RemoActorPlayback::Allocate a=std::malloc, RemoActorPlayback::Release r=std::free)
        : poses_{{Pose(a,r),Pose(a,r),Pose(a,r),Pose(a,r)}, {Pose(a,r),Pose(a,r),Pose(a,r),Pose(a,r)},
                 {Pose(a,r),Pose(a,r),Pose(a,r),Pose(a,r)}} {}
    ~CrowTransfer() { clearPoses(); }
    bool start(const char* map_dir, bool arrival, const CharacterData* player,
               const CharacterData* crow, const CharacterData* crestfallen, CameraSystem& cameras);
    bool startScene(const char* map_dir, uint32_t scene, const CharacterData* player,
                    const CharacterData* crow, const CharacterData* crestfallen,
                    CameraSystem& cameras, const CharacterData* nest=nullptr);
    bool update(float dt, CameraSystem& cameras, AudioSystem* audio);
    void skip();
    void shutdown(CameraSystem& cameras);
    // A source REMO object replaces only its own static map instance while
    // its pose is visible; the immutable world geometry stays resident.
    void filterWorldDraws(const SceneData& scene,DrawList* list) const;
    State state() const { return state_; }
    bool active() const { return state_==State::Playing; }
    bool arrival() const { return arrival_; }
    uint32_t scene() const { return scene_; }
    uint32_t cut() const { return camera_.trackId(); }
    float time() const { return camera_.time(); }
    float duration() const { return camera_.sequenceDuration(); }
    CameraHandle camera() const { return handle_; }
    const Pose& pose(unsigned i) const { return poses_[cut_index_][i]; }
    size_t residentBytes() const;
    const char* error() const { return error_; }
private:
    bool loadCut(uint32_t cut, unsigned index);
    bool sample();
    void clearPoses();
    bool fail(const char* error);
    CutsceneCameraDiagnostic camera_{};
    CutsceneSoundPlayback sounds_{};
    Pose poses_[3][4];
    const CharacterData* models_[4]{};
    CameraHandle handle_{};
    char directory_[192]{};
    uint32_t cut_index_=0;
    uint32_t scene_=180125;
    uint32_t cuts_[3]{};
    unsigned cut_count_=0;
    bool arrival_=false;
    State state_=State::Idle;
    const char* error_="none";
};
}
