#pragma once
#include "burg_module.h"
namespace ds::runtime {
// Firelink Shrine: the shrine NPCs and their dialogue, the merchant, the
// shrine treasures, map-entry events, the crow arrival and the Burg seam.
class FirelinkModule final : public BurgSeamModule {
public:
    const char* name() const override { return "Firelink Shrine"; }
    void actorsLoaded(GameRuntime& rt) override { initializeNpcs(rt); }
    void worldObjectsRestored(GameRuntime& rt) override;
    bool enterMap(GameRuntime& rt, gameplay::ProgressionState& next) override;
    bool uiAction(GameRuntime& rt, const ds::ui::UIAction& action) override;
    void interaction(GameRuntime& rt, RuntimeFrame& frame) override;
private:
    void initializeNpcs(GameRuntime& rt);
    bool publishDialogue(GameRuntime& rt);
    bool dialogueAction(GameRuntime& rt, const ds::ui::UIAction& action);
    void initializeMerchant(GameRuntime& rt);
};
} // namespace ds::runtime
