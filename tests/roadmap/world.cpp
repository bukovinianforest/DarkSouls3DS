// HOST transaction test. Synthetic placement and direct event calls, production
// progression and codec. No graphics, input simulation or save file writes.
#include "gameplay/progression/asylum_events.h"
#include "gameplay/progression/chest_lifecycle.h"
#include "gameplay/progression/world_maps.h"
#include <cassert>
#include <cstdio>

#ifdef NDEBUG
#error This test requires assertions
#endif

namespace {
using namespace ds::gameplay;
constexpr uint32_t kFire = 1811960;
constexpr uint32_t kHollow = 1810101;

void checkPersistent(const ProgressionState& state) {
    assert(state.flag(kStartingTreasureFlag) && state.quantity(kDungeonCellKey) == 1);
    assert(state.flag(kStartingDoorActionFlag));
    assert(state.restedBonfire() == kFire && state.flag(BonfireController::flagFor(kFire)));
    assert(state.recoveryMap() == world_maps::Asylum && state.recovery().souls == 20);
    assert(state.recovery().humanity == 1 && state.souls() == 0);
}

void checkDoor(const AsylumEventCoordinator& events) {
    for (unsigned i = 0; i < events.effectCount(); ++i) {
        const auto& e = events.effect(i);
        if (e.kind == AsylumEffectKind::DoorState && e.a == kStartingDoorEntity) {
            assert(e.b == 1 && e.c == 1);
            return;
        }
    }
    assert(false && "missing door restoration effect");
}

void checkResetPolicy() {
    ProgressionState state;
    state.newGame();
    AsylumEventCoordinator events;
    events.onMapLoad(state, true);
    AsylumFrame victory;
    victory.boss_dead = true;
    events.update(victory, state);
    assert(state.flag(16) && state.flag(11810001));
    const auto reward = state.souls();
    assert(reward && state.defeatEnemy(kHollow) == 20);
    assert(state.enterMap(world_maps::Firelink));
    const auto* source = ChestLifecycle::source(world_maps::Firelink, 1021650);
    ChestLifecycle chest;
    assert(source && chest.begin(source, 0));
    for (unsigned i = 0; i < 60 && chest.active(); ++i) chest.tick(1.f / 60, true, state);
    assert(state.flag(source->opened_flag));
    assert(ChestLifecycle::collect(*source, state) == ProgressionState::LotResult::Awarded);
    assert(state.enemyDefeated(kHollow) && state.flag(16));

    AsylumSaveData save;
    save.progression = state.snapshot();
    uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];
    const auto n = AsylumSaveCodec::encode(save, bytes, sizeof(bytes));
    AsylumSaveData decoded;
    assert(n && AsylumSaveCodec::decode(bytes, n, &decoded));
    ProgressionState loaded;
    assert(loaded.restore(decoded.progression) && loaded.enemyDefeated(kHollow));
    assert(BonfireController().interact(1021960, loaded) == BonfireController::Result::Rested);
    loaded.resetEnemyDefeats();
    assert(!loaded.enemyDefeated(kHollow) && loaded.flag(16));
    assert(loaded.loseSouls({}) && loaded.recovery().souls == reward + 20);
    loaded.resetEnemyDefeats();
    assert(loaded.flag(source->opened_flag));
    assert(ChestLifecycle::collect(*source, loaded) == ProgressionState::LotResult::AlreadyAwarded);
    assert(loaded.enterMap(world_maps::Asylum));
    assert(loaded.flag(source->opened_flag));
    events.onMapLoad(loaded, true);
    events.update(victory, loaded);
    assert(loaded.flag(16) && loaded.flag(11810001) && loaded.souls() == 0);
}
}  // namespace

int main() {
    checkResetPolicy();
    ProgressionState state;
    state.newGame();
    AsylumEventCoordinator events;
    events.onMapLoad(state, true);
    assert(!state.has(kDungeonCellKey) && !canOpenDoor(kStartingDoorEntity, state));
    assert(!state.hasRecovery() && !state.restedBonfire() && !state.enemyDefeated(kHollow));
    assert(state.collectStartingKey(false) == ProgressionState::TreasureResult::Collected);
    assert(canOpenDoor(kStartingDoorEntity, state));
    events.onObjectActivated(kStartingDoorEntity, state);
    BonfireController fire;
    assert(fire.interact(kFire, state) == BonfireController::Result::Rested);
    assert(state.add(500, 1) && state.consumeResourceItem(500).humanity == 1);
    assert(state.defeatEnemy(kHollow) == 20 && state.enemyDefeated(kHollow));

    assert(state.loseSouls({3.1f, 195.91f, -7.44f}));
    state.resetEnemyDefeats();
    events.onMapLoad(state, false);
    checkDoor(events);
    checkPersistent(state);
    assert(!state.enemyDefeated(kHollow) && !state.humanity());
    assert(fire.interact(kFire, state) == BonfireController::Result::AlreadyRested);
    state.resetEnemyDefeats();
    events.onRest();
    checkPersistent(state);

    assert(state.enterMap(world_maps::Firelink));
    assert(!state.recoveryOnCurrentMap() && state.recoverSouls() == 0);
    checkPersistent(state);
    AsylumSaveData save;
    save.progression = state.snapshot();
    save.checkpoint_valid = true;
    save.checkpoint_entity = BonfireController::spawnFor(kFire);
    save.checkpoint_position = {3.1f, 196.41f, -7.44f};
    uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];
    const auto n = AsylumSaveCodec::encode(save, bytes, sizeof(bytes));
    AsylumSaveData decoded;
    assert(n && AsylumSaveCodec::decode(bytes, n, &decoded));
    ProgressionState loaded;
    assert(loaded.restore(decoded.progression));
    assert(decoded.checkpoint_valid && decoded.checkpoint_entity == 1812960);
    assert(loaded.currentMap() == world_maps::Firelink);
    checkPersistent(loaded);
    assert(loaded.enterMap(world_maps::Asylum));
    AsylumEventCoordinator resumed;
    resumed.onMapLoad(loaded, true);
    checkDoor(resumed);
    assert(loaded.collectStartingKey(false) == ProgressionState::TreasureResult::AlreadyCollected);
    assert(loaded.recoverSouls() == 20 && loaded.humanity() == 1);
    assert(!loaded.hasRecovery() && loaded.recoverSouls() == 0 && loaded.souls() == 20);
    assert(loaded.loseSouls({}) && loaded.loseSouls({}) && !loaded.hasRecovery());
    loaded.newGame();
    assert(!loaded.flag(kStartingDoorActionFlag) && !loaded.has(kDungeonCellKey));
    assert(!loaded.restedBonfire() && !loaded.hasRecovery());
    std::puts("World progression: key, door, bonfire, death, rest, crossing, codec, return, recovery, replacement PASS");
}
