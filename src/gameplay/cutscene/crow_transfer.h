#pragma once
#include "cutscene_camera_diagnostic.h"
#include "cutscene_sound_playback.h"
#include "remo_actor_playback.h"
#include "story_scene.h"

namespace ds {struct SceneData;struct DrawList;}
namespace ds::gameplay {
// Source crow scenes, the Parish bell scene 100100 (player and bell o1303, no cues of its own), and any scene of a
// converted map from data alone (story_scene.h).
// This adapter owns no world/progression state.
// One map at a time. Its two/three cuts are losslessly packed before playback, avoiding
// filesystem operations and pose allocation on a visible cut boundary.
class CrowTransfer {
public:
    static constexpr size_t kMaxResidentBytes=8u*1024u*1024u;
    static constexpr unsigned kMaxCuts=StoryScene::kMaxCuts,kPoseCuts=3;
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
                 {Pose(a,r),Pose(a,r),Pose(a,r),Pose(a,r)}}, story_(a,r) {}
    ~CrowTransfer() { clearPoses(); }
    bool start(const char* map_dir, bool arrival, const CharacterData* player,
               const CharacterData* crow, const CharacterData* crestfallen, CameraSystem& cameras);
    bool startScene(const char* map_dir, uint32_t scene, const CharacterData* player,
                    const CharacterData* crow, const CharacterData* crestfallen,
                    CameraSystem& cameras, const CharacterData* nest=nullptr);
    // Cutscene 100100 (EMEVD 11010700): pose 0 the player, pose 1 the bell o1303 (cinematic object).
    bool startBell(const char* map_dir, const CharacterData* player, const CharacterData* bell,
                   CameraSystem& cameras);
    // A scene of the map from its own files: loadStory(), then the models it names to story().bind(), then startStory().
    bool loadStory(const char* map_dir,uint32_t scene,CameraSystem& cameras);
    bool startStory(CameraSystem& cameras);
    bool update(float dt, CameraSystem& cameras, AudioSystem* audio);
    void skip();
    void shutdown(CameraSystem& cameras);
    // A source REMO object replaces only its own static map instance while
    // its pose is visible; the immutable world geometry stays resident.
    void filterWorldDraws(const SceneData& scene,DrawList* list) const;
    // The source collision display groups a scene's cut draws (generated tables), or null.
    static const uint32_t* sourceGroups(uint32_t scene,uint32_t cut);
    const uint32_t* displayGroups() const;       // of the cut that is shown
    StoryScene& story() { return story_; }
    const StoryScene& story() const { return story_; }
    bool telling() const { return story_.loaded(); }
    State state() const { return state_; }
    bool active() const { return state_==State::Playing; }
    bool arrival() const { return arrival_; }
    uint32_t scene() const { return scene_; }
    uint32_t cut() const { return camera_.trackId(); }
    float time() const { return camera_.time(); }
    float duration() const { return camera_.sequenceDuration(); }
    CameraHandle camera() const { return handle_; }
    const Pose& pose(unsigned i) const { return poses_[cut_index_<kPoseCuts?cut_index_:0][i]; }
    // Each cut's view of its actors, from the source camera and poses at scene start: the farthest
    // distance from the camera to an animated root of the cut, that root's position there, and the
    // widest vertical field of view (radians). The runtime moves the gameplay fog wall behind that
    // distance for the cut (owner 2026-12-09: wide cinematic shots, cutscenes only).
    struct Shot { float reach=0; float fov=0; Vec3 subject{}; };
    unsigned cutIndex() const { return cut_index_; }
    unsigned cutCount() const { return cut_count_; }
    uint32_t cutId(unsigned index) const { return index<cut_count_ ? cuts_[index] : 0; }
    const Shot& shot(unsigned index) const { return shots_[index<kMaxCuts ? index : 0]; }
    size_t residentBytes() const;
    const char* error() const { return error_; }
private:
    bool begin(CameraSystem& cameras);
    bool loadPoses();
    bool sample();
    bool measureShots();
    void clearPoses();
    bool fail(const char* error);
    CutsceneCameraDiagnostic camera_{};
    CutsceneSoundPlayback sounds_{};
    Pose poses_[kPoseCuts][4];
    StoryScene story_;
    const CharacterData* models_[4]{};
    CameraHandle handle_{};
    char directory_[192]{};
    uint32_t cut_index_=0;
    uint32_t scene_=180125;
    uint32_t cuts_[kMaxCuts]{};
    unsigned cut_count_=0;
    uint8_t poses_in_cut_[kPoseCuts]{0xF,0xF,0xF}; // pose slots a cut animates (bell scene; crow scenes: all)
    Shot shots_[kMaxCuts]{};
    bool arrival_=false;
    State state_=State::Idle;
    const char* error_="none";
};
}
