#pragma once
#include "burg_module.h"
namespace ds::runtime {
// Firelink Shrine: the shrine NPCs and their dialogue, the merchant, the
// shrine treasures, map-entry events, the crow arrival, the Burg seam and the Parish lift.
class FirelinkModule final : public BurgSeamModule {
public:
    const char* name() const override { return "Firelink Shrine"; }
    bool prepareCollision(GameRuntime& rt) override;
    void actorsLoaded(GameRuntime& rt) override { initializeNpcs(rt); restoreLift(rt, false); }
    void worldObjectsRestored(GameRuntime& rt) override;
    void actorsReset(GameRuntime& rt) override { restoreLift(rt, true); }
    void beforePlayerSteps(GameRuntime& rt, RuntimeFrame& frame, float dt) override;
    void afterBossUpdate(GameRuntime& rt, RuntimeFrame& frame) override;
    bool enterMap(GameRuntime& rt, gameplay::ProgressionState& next) override;
    bool uiAction(GameRuntime& rt, const ds::ui::UIAction& action) override;
    void interaction(GameRuntime& rt, RuntimeFrame& frame) override;
private:
    void initializeNpcs(GameRuntime& rt);
    bool publishDialogue(GameRuntime& rt);
    bool dialogueAction(GameRuntime& rt, const ds::ui::UIAction& action);
    void initializeMerchant(GameRuntime& rt);
    // The lift o1460 (firelink_lift.cpp); its state is MapSession::firelink_lift.
    void restoreLift(GameRuntime& rt, bool log);  // log: once per load (prepareCollision) or rest
    void flushLiftSounds(GameRuntime& rt);
};
} // namespace ds::runtime
