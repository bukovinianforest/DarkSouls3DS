#pragma once
#include "runtime/burg_transition.h"
#include "talk_module.h"
#include "gameplay/progression/solaire_state.h"
#include "gameplay/progression/parish_passage_ambush.h"
namespace ds::runtime {
// Firelink Shrine and the Undead Burg share one continuous source floor edge.
// Crossing it requests the adjacent map with the live player position.
class BurgSeamModule : public TalkModule {
public:
    bool prepareCamera(GameRuntime& rt) override;
    void afterGameplayFrame(GameRuntime& rt, const Vec3& previous) override;
    void uiInput(GameRuntime& rt, RuntimeFrame& frame) override;
    bool atOpenSide(GameRuntime& rt) override;
protected:
    void publishMerchant(GameRuntime& rt);
    bool merchantAction(GameRuntime& rt, const ds::ui::UIAction& action);
    bool merchantInteraction(GameRuntime& rt, RuntimeFrame& frame);
    bool merchantInRange(GameRuntime& rt, bool opening);
private:
    BurgDepartureAnchor departure_anchor_;
};

// Undead Burg: the population AI activation gate (EMEVD 11015113), the alley
// ambush event (EMEVD 11010111), the Parish passage ambush (EMEVD 11015112) and the Taurus Demon.
class BurgModule final : public BurgSeamModule {
public:
    const char* name() const override { return "Undead Burg"; }
    bool prepareCollision(GameRuntime& rt) override;
    void prepareVisuals(GameRuntime& rt,RuntimeFrame& frame) override;
    void beforeActorsLoad(GameRuntime& rt) override;
    void actorsLoaded(GameRuntime& rt) override;
    void activated(GameRuntime& rt) override { settleScript(rt); }
    void worldObjectsRestored(GameRuntime& rt) override { poseLiftCopy(rt, true); }
    // The lift copy sleeps by distance (actor_residency_tables kUnits): each wake poses it from its flags.
    void residencyObjectsPlaced(GameRuntime& rt) override { poseLiftCopy(rt, true); }
    void actorsReset(GameRuntime& rt) override;
    void playerRespawned(GameRuntime& rt) override;
    void beforeNpcUpdate(GameRuntime& rt, RuntimeFrame& frame) override;
    void afterBossUpdate(GameRuntime& rt, RuntimeFrame& frame) override;
    void afterFrame(GameRuntime& rt) override;
    void cinematicFrame(GameRuntime& rt, float dt) override;
    void shutdown(GameRuntime& rt) override;
    bool uiAction(GameRuntime& rt,const ds::ui::UIAction& action) override;
    void interaction(GameRuntime& rt,RuntimeFrame& frame) override;
private:
    void restoreEncounters(GameRuntime& rt);
    // The Firelink lift drawn in the Parish doorway, posed from its flags (firelink_lift.cpp).
    void poseLiftCopy(GameRuntime& rt, bool log);
    bool prepareParishGate(GameRuntime& rt);
    void resetParishGate(GameRuntime& rt);
    void updateParishGate(GameRuntime& rt, float dt);
    void useParishLever(GameRuntime& rt, RuntimeFrame& frame);
    bool toggleParishGate(GameRuntime& rt, bool guard);
    bool prepareSideGate(GameRuntime& rt);
    void resetSideGate(GameRuntime& rt);
    void updateSideGate(GameRuntime& rt, float dt);
    void useSideLever(GameRuntime& rt, RuntimeFrame& frame);
    bool synchronizeFogBarriers(GameRuntime& rt);
    void initializeSolaire(GameRuntime& rt);
    void updateSolaire(GameRuntime& rt);
    bool publishSolaire(GameRuntime& rt);
    gameplay::SolaireDialogue solaire_dialogue_;
    int solaire_actor_=-1;
    bool solaire_ready_=false,solaire_hint_=false;
    bool solaire_corpse_=false;
    uint8_t solaire_pose_samples_=0;
    uint8_t solaire_combat_samples_=0;
    uint32_t solaire_last_clip_=UINT32_MAX;
    void initializeAlley(GameRuntime& rt);
    void updateAlley(GameRuntime& rt, float dt);
    void initializePassageAmbush(GameRuntime& rt);
    void updatePassageAmbush(GameRuntime& rt);
    gameplay::ParishPassageAmbush passage_ambush_;
    int passage_ambush_actor_=-1;
    bool passage_ambush_ready_=false;
    void initializeBurgFire(GameRuntime& rt);
    void updateBurgFire(GameRuntime& rt, float dt);
    void stopBurgFire(GameRuntime& rt);
    void initializeHellkite(GameRuntime& rt);
    void updateHellkiteBefore(GameRuntime& rt,float dt);
    void updateHellkiteAfter(GameRuntime& rt,float dt);
    void stopHellkite(GameRuntime& rt);
    void initializeTaurus(GameRuntime& rt);
    void resetTaurus(GameRuntime& rt);
    void updateTaurusBefore(GameRuntime& rt, float dt);
    void updateTaurusAfter(GameRuntime& rt);
    void flushTaurusTrace(GameRuntime& rt);
    // Bell Gargoyles (bell_gargoyles.cpp).
    bool prepareGargoyleFog(GameRuntime& rt);
    bool synchronizeGargoyleFog(GameRuntime& rt);
    void initializeGargoyles(GameRuntime& rt);
    void resetGargoyles(GameRuntime& rt);
    void updateGargoylesBefore(GameRuntime& rt, float dt);
    void updateGargoylesAfter(GameRuntime& rt, float dt);
    void stopGargoyleBreath(GameRuntime& rt);
    // Tail cut (EMEVD 11015397): c5352 residency under the roof claim, the cut, the 53520000 award.
    void updateGargoyleTail(GameRuntime& rt);
    void settleGargoyleTailLot(GameRuntime& rt);
    void cutGargoyleTail(GameRuntime& rt);
    // Death lots (EMEVD 11010750) and lot 9020 5 s after flag 3 (common event 970 slot 3).
    void rollGargoyleDeathLot(GameRuntime& rt, unsigned i);
    void settleGargoyleDeathLot(GameRuntime& rt, unsigned i);
    void settleGargoyleLots(GameRuntime& rt, float dt);
    void noticeGargoyleItem(GameRuntime& rt, uint32_t key, uint32_t count);
    // First Bell of Awakening (parish_bell.cpp).
    void useBellLever(GameRuntime& rt, RuntimeFrame& frame);
    void updateBell(GameRuntime& rt, float dt);
    void startBellCutscene(GameRuntime& rt);
};
} // namespace ds::runtime
