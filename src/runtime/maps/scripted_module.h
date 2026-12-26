#pragma once
#include "talk_module.h"
namespace ds::runtime {
// A map without a hand-written module: its original event script, loaded as data (scripted_map.h), opens its doors,
// runs its ambushes and switches its fog walls; its characters speak by the original's talk scripts.
class ScriptedModule final : public TalkModule {
public:
    const char* name() const override { return "event script"; }
    void beforeActorsLoad(GameRuntime& rt) override { loadScript(rt); }
    void actorsLoaded(GameRuntime& rt) override { placeScript(rt); }
    void activated(GameRuntime& rt) override { settleScript(rt); }
    void actorsReset(GameRuntime& rt) override { restScript(rt); }
    void playerRespawned(GameRuntime& rt) override { reloadScript(rt); }
    int32_t firstMusic(GameRuntime&) override;
    void shutdown(GameRuntime& rt) override { dropScript(rt); }
    bool uiAction(GameRuntime&,const ds::ui::UIAction&) override;
    void interaction(GameRuntime&,RuntimeFrame&) override;
    void beforeNpcUpdate(GameRuntime&,RuntimeFrame&) override;
    void afterBossUpdate(GameRuntime&,RuntimeFrame&) override;
    void beforePlayerSteps(GameRuntime&,RuntimeFrame&,float dt) override;
    bool ladderOpen(GameRuntime&,const Vec3& foot,bool registered) override;
    void prepareVisuals(GameRuntime&,RuntimeFrame&) override;
    void afterGameplayFrame(GameRuntime&,const Vec3& previous_position) override;
    CharHandle objectNamed(GameRuntime&,const char* part) override;
};
} // namespace ds::runtime
