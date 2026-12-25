#pragma once
#include "burg_module.h"
namespace ds::runtime {
// Firelink Shrine: the shrine treasures, map-entry events, the crow arrival, the Burg seam and the Parish lift. Its
// people run by the game's own scripts (TalkModule); a map converted before they were has the three NPCs and the merchant
// written here.
class FirelinkModule final : public BurgSeamModule {
public:
    const char* name() const override { return "Firelink Shrine"; }
    bool prepareCollision(GameRuntime& rt) override;
    void beforeActorsLoad(GameRuntime& rt) override { loadScript(rt); }
    void actorsLoaded(GameRuntime& rt) override;
    void activated(GameRuntime& rt) override { settleScript(rt); }
    void shutdown(GameRuntime& rt) override { dropScript(rt); }
    void worldObjectsRestored(GameRuntime& rt) override;
    void actorsReset(GameRuntime& rt) override { restoreLift(rt, true); restScript(rt); }
    void playerRespawned(GameRuntime& rt) override { restoreLift(rt, true); reloadScript(rt); }
    void beforePlayerSteps(GameRuntime& rt, RuntimeFrame& frame, float dt) override;
    void afterBossUpdate(GameRuntime& rt, RuntimeFrame& frame) override;
    bool enterMap(GameRuntime& rt, gameplay::ProgressionState& next) override;
    bool uiAction(GameRuntime& rt, const ds::ui::UIAction& action) override;
    void interaction(GameRuntime& rt, RuntimeFrame& frame) override;
private:
    void initializeNpcs(GameRuntime& rt);
    void talk(GameRuntime& rt, RuntimeFrame& frame);          // the NPCs written here
    void collectTreasure(GameRuntime& rt, RuntimeFrame& frame);
    bool publishDialogue(GameRuntime& rt);
    bool dialogueAction(GameRuntime& rt, const ds::ui::UIAction& action);
    void initializeMerchant(GameRuntime& rt);
    // The lift o1460 (firelink_lift.cpp); its state is MapSession::firelink_lift.
    void restoreLift(GameRuntime& rt, bool log);  // log: once per load (prepareCollision) or rest
    void flushLiftSounds(GameRuntime& rt);
};
} // namespace ds::runtime
