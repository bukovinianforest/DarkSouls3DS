#pragma once
#include "runtime/map_module.h"
namespace ds::runtime {
// Northern Undead Asylum: Oscar's talk actor and revisit state, the first and
// return visit actor phases, and the first departure to Firelink Shrine.
class AsylumModule final : public MapModule {
public:
    const char* name() const override { return "Northern Undead Asylum"; }
    void prepareVisuals(GameRuntime& rt,RuntimeFrame& frame) override;
    void beforeActorsLoad(GameRuntime& rt) override;
    void actorsLoaded(GameRuntime& rt) override;
    void afterFrame(GameRuntime& rt) override;
};
} // namespace ds::runtime
