#include <cmath>
#include <cstdio>
#include "gameplay/progression/progression_state.h"
#include "gameplay/character/character_controller.h"

using namespace ds;
using namespace ds::gameplay;

void runProgressionTests(int* checks, int* failures) {
#define CHECK(c) do { ++*checks; if (!(c)) { ++*failures; std::fprintf(stderr, "%s:%d CHECK: %s\n", __FILE__, __LINE__, #c); } } while (0)
    ProgressionState s;
    CHECK(s.quantity(kDungeonCellKey) == 0 && !s.flag(kStartingTreasureFlag));
    CHECK(!canOpenDoor(kStartingDoorEntity, s));
    CHECK(!canOpenDoor(1811100, s) && !canOpenDoor(1811104, s));
    CHECK(canOpenDoor(999999, ProgressionState())); // unknown doors keep their pre-existing behavior
    CHECK(s.collectStartingKey(true) == ProgressionState::TreasureResult::Disabled);
    CHECK(s.collectStartingKey(false) == ProgressionState::TreasureResult::Collected);
    CHECK(s.quantity(kDungeonCellKey) == 1 && s.flag(kStartingTreasureFlag));
    CHECK(s.collectStartingKey(false) == ProgressionState::TreasureResult::AlreadyCollected);
    CHECK(s.quantity(kDungeonCellKey) == 1);
    CHECK(canOpenDoor(kStartingDoorEntity, s));
    CHECK(canOpenDoor(1811111, s) && !canOpenDoor(1811115, s));
    CHECK(s.setFlag(61810105) && !canOpenDoor(1811111, s));
    CHECK(s.setFlag(61810105, false) && s.setFlag(11810112) && !canOpenDoor(1811111, s));
    CHECK(s.setFlag(11810112, false) && s.setFlag(16) && !canOpenDoor(1811111, s));
    CHECK(s.setFlag(16, false) && s.setFlag(11810312) && !canOpenDoor(1811111, s));
    CHECK(s.setFlag(11810312, false) && canOpenDoor(1811111, s));
    CHECK(s.setFlag(11810315) && !canOpenDoor(1811115, s)); // no ObjAct: events 11810311/11810312/11810001 animate it
    CHECK(s.setFlag(11810312) && s.setFlag(11810315, false));
    CHECK(!canOpenDoor(1811115, s) && !canOpenDoor(1811111, s)); // the escape disables the front gate
    CHECK(s.add(2016, 1) && canOpenDoor(1811104, s));
    CHECK(s.setFlag(kStartingDoorActionFlag) && s.flag(kStartingDoorActionFlag));

    const auto saved = s.snapshot();
    ProgressionState restored;
    CHECK(restored.restore(saved) && restored.has(kDungeonCellKey) && restored.flag(kStartingDoorActionFlag));
    auto bad = saved; bad.version++;
    CHECK(!restored.restore(bad));
    s.newGame();
    CHECK(!s.has(kDungeonCellKey) && !s.flag(kStartingTreasureFlag) && !s.flag(kStartingDoorActionFlag));

    const Vec3 spawn = msbPointToRuntime(-15.45f, 184.70f, -46.80f);
    CHECK(std::fabs(spawn.x + 15.45f) < 1e-5f && std::fabs(spawn.y - 184.70f) < 1e-5f &&
          std::fabs(spawn.z - 46.80f) < 1e-5f);
    CHECK(std::fabs(msbYawToRuntime(-125.0f) - 2.18166156f) < 1e-5f);

    AsylumEncounterBoundary encounter;
    CHECK(encounter.update(msbPointToRuntime(3.1f, 197.0f, -34.0f)) == 0);
    CHECK(encounter.update(msbPointToRuntime(3.1f, 197.0f, -23.0f)) == kAsylumGroundEncounterRegion);
    CHECK(encounter.entered() && encounter.enteredRegion() == kAsylumGroundEncounterRegion);
    CHECK(encounter.update(msbPointToRuntime(3.2f, 206.8f, -28.5f)) == kAsylumGroundEncounterRegion);
    AsylumEncounterBoundary balcony;
    CHECK(balcony.update(msbPointToRuntime(3.2f, 206.8f, -28.5f)) == 0); // battle notice/music only
    CHECK(balcony.update(Vec3(NAN, 0, 0)) == 0);

    // Death and player reset leave the independent progression store untouched.
    CHECK(s.collectStartingKey(false) == ProgressionState::TreasureResult::Collected);
    CharacterController player;
    player.setStart(spawn, msbYawToRuntime(-125.0f), nullptr);
    CHECK(player.damage(1000.0f));
    player.setStart(spawn, msbYawToRuntime(-125.0f), nullptr); // same path used by main.cpp respawn
    CHECK(s.has(kDungeonCellKey) && s.flag(kStartingTreasureFlag));
    CHECK(s.collectStartingKey(false) == ProgressionState::TreasureResult::AlreadyCollected);
    CHECK(asylumCharacterEnabledForVisit(1810101, false));
    CHECK(!asylumCharacterEnabledForVisit(1810101, true));
    CHECK(!asylumCharacterEnabledForVisit(1810201, false));
    CHECK(asylumCharacterEnabledForVisit(1810201, true));

    ProgressionState fires;
    fires.newGame();
    CHECK(fires.awardLot(1082) == ProgressionState::LotResult::Awarded);
    CHECK(fires.quantity(201) == 5 && fires.estusCapacity() == 5);
    CHECK(fires.consume(201, 2) && fires.quantity(201) == 3);
    BonfireController bonfire;
    CHECK(bonfire.interact(1811960, fires) == BonfireController::Result::Rested);
    CHECK(fires.flag(11810992) && fires.quantity(201) == 5);
    CHECK(bonfire.interact(1811960, fires) == BonfireController::Result::AlreadyRested);
    CHECK(bonfire.interact(1811961, fires) == BonfireController::Result::Rested);
    CHECK(fires.flag(11810984) && BonfireController::spawnFor(1811961) == 1812961);
    CHECK(bonfire.interact(1811999, fires) == BonfireController::Result::InvalidBonfire);
    auto fire_save = fires.snapshot();
    ProgressionState fire_restore;
    CHECK(fire_restore.restore(fire_save) && fire_restore.estusCapacity() == 5 && fire_restore.quantity(201) == 5);
    fire_save.estus_capacity = 21;
    CHECK(!fire_restore.restore(fire_save));
#undef CHECK
}
