#include <cmath>
#include <cstdint>
#include <cstdio>

#include "gameplay/cutscene/cutscene_controller.h"

using namespace ds;
using namespace ds::gameplay;

namespace {
struct HooksState {
    bool flags[128]{};
    bool locked = false;
    int animation_events = 0, visibility_events = 0, resets = 0;
};
bool getFlag(void* p, uint32_t id) { return id < 128 && static_cast<HooksState*>(p)->flags[id]; }
void setFlag(void* p, uint32_t id, bool value) {
    if (id < 128) static_cast<HooksState*>(p)->flags[id] = value;
}
void setLocked(void* p, bool value) { static_cast<HooksState*>(p)->locked = value; }
void event(void* p, const CutsceneEvent& e) {
    HooksState& s = *static_cast<HooksState*>(p);
    if (e.type == CutsceneEventType::Animation) ++s.animation_events;
    else ++s.visibility_events;
}
void safeReset(void* p, uint32_t) { ++static_cast<HooksState*>(p)->resets; }
}

void runCutsceneTests(int* checks, int* failures) {
#define CCHECK(c) do { ++*checks; if (!(c)) { ++*failures; fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #c); } } while (0)
    const CutsceneCameraKey keys[] = {
        {0.0f, Vec3(0, 0, 0), 3.0f, 0.0f, 1.0f},
        {2.0f, Vec3(2, 0, 0), -3.0f, 0.2f, 1.2f},
    };
    const CutsceneEvent events[] = {
        {0.5f, CutsceneEventType::Animation, 10, 701},
        {1.0f, CutsceneEventType::ObjectVisibility, 20, 0},
    };
    CutsceneDefinition def{10, 2.0f, 0.35f, keys, 2, events, 2, 81, 82};
    HooksState state;
    CutsceneHooks hooks{&state, getFlag, setFlag, setLocked, event, safeReset};
    CutsceneController controller;
    CCHECK(controller.start(def, hooks));
    CCHECK(state.locked && state.flags[81] && !state.flags[82]);
    CCHECK(!controller.start(def, hooks));

    CameraSystem cameras;
    CCHECK(cameras.init(1));
    CameraHandle camera = cameras.create();
    CutsceneFrame frame = controller.update(0.75f, CutsceneCameraPose{});
    CCHECK(frame.state == CutsceneState::Playing && frame.control_locked && frame.camera_override);
    CCHECK(state.animation_events == 1 && state.visibility_events == 0);
    CCHECK(controller.applyCamera(cameras, camera) && cameras.active() == camera);
    Vec3 eye;
    CCHECK(cameras.position(camera, &eye) && std::fabs(eye.x - 0.75f) < 1e-5f);

    frame = controller.update(1.25f, CutsceneCameraPose{});
    CCHECK(frame.state == CutsceneState::Handoff && !frame.control_locked && state.flags[82]);
    CCHECK(!state.locked && state.visibility_events == 1 && state.animation_events == 1);
    CutsceneCameraPose follow{Vec3(10, 0, 0), 0.0f, 0.0f, 0.8f};
    frame = controller.update(0.175f, follow);
    CCHECK(frame.camera_override && std::fabs(frame.camera.position.x - 6.0f) < 1e-4f);
    CCHECK(controller.applyCamera(cameras, camera));
    frame = controller.update(0.175f, follow);
    CCHECK(frame.state == CutsceneState::Complete && !frame.camera_override);
    CCHECK(controller.applyCamera(cameras, camera) && !cameras.active());
    CCHECK(!controller.start(def, hooks));  // completion flag prevents re-entry
    cameras.shutdown();

    HooksState skipped;
    CutsceneHooks skip_hooks{&skipped, getFlag, setFlag, setLocked, event, safeReset};
    CutsceneDefinition skip_def{20, 2.0f, 0.25f, keys, 2, events, 2, 83, 84};
    CutsceneController skip_controller;
    CCHECK(skip_controller.start(skip_def, skip_hooks));
    skip_controller.skip();
    CCHECK(skip_controller.state() == CutsceneState::Handoff && !skipped.locked);
    CCHECK(skipped.flags[84] && skipped.resets == 1 && skipped.animation_events == 0);
    frame = skip_controller.update(0.25f, follow);
    CCHECK(frame.state == CutsceneState::Complete && !frame.camera_override);

    HooksState reset;
    CutsceneHooks reset_hooks{&reset, getFlag, setFlag, setLocked, event, safeReset};
    CutsceneController reset_controller;
    CCHECK(reset_controller.start(def, reset_hooks));
    reset_controller.reset();
    CCHECK(reset_controller.state() == CutsceneState::Idle && !reset.locked && reset.resets == 1);
    CCHECK(!reset.flags[82]);

    CutsceneDefinition bad = def;
    bad.camera_keys = nullptr;
    CutsceneController invalid;
    CCHECK(!invalid.start(bad, hooks));
#undef CCHECK
}
