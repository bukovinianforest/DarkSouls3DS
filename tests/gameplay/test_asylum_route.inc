// Host end-to-end Undead Asylum route through the runtime state machines: ProgressionState,
// AsylumEventCoordinator, AsylumDemonController, OscarController, BonfireController, canOpenDoor and
// the save codec. The player is placed at source region points (feet on the converted floor heights
// measured for docs/reports/complete-undead-asylum-gameplay.md); movement, collision and combat
// timing are covered elsewhere. Included by test_gameplay.cpp (uses its CHECK counters).

#include "gameplay/progression/asylum_events.h"

namespace {

// Floor heights at the region points (CollisionQuery::raycastAll on the converted m18_01_00_00).
const Vec3 kCellFloor(-13.6f, 184.74f, 45.24f);
const Vec3 kCourtyardBonfire(3.1f, 195.91f, -7.44f);
const Vec3 kArenaFloor(3.1f, 197.62f, 23.0f);      // inside 1812996 and 1812990
const Vec3 kArenaGateSide(3.1f, 197.62f, 8.0f);    // inside 1812990 only
const Vec3 kEastBonfire(33.34f, 193.15f, 26.47f);
const Vec3 kOscarDeathFloor(-9.4f, 201.0f, -9.17f); // inside 1812121
const Vec3 kFogFloor(3.2f, 210.11f, 34.8f);         // inside 1812998
const Vec3 kBalconyFloor(3.2f, 209.6f, 28.5f);      // inside 1812350
const Vec3 kExitFloor(3.5f, 212.68f, 96.0f);        // inside 1812000 (base-anchored only)
const Vec3 kElsewhere(-40.0f, 190.0f, 0.0f);

struct RouteSim {
    ProgressionState state;
    AsylumEventCoordinator events;
    AsylumDemonController boss;
    OscarController oscar;
    bool door_open[8] = {};  // 1811100..1811106, 1811110
    bool gate_open = false, side_open = false;
    uint32_t respawn = 1812900;
    uint32_t saves = 0, entrances = 0, ai_enables = 0, escapes = 0, defeats = 0, completions = 0;
    uint32_t lot_awards[4] = {}; // 2660 Awarded, 9000 Awarded, 2660 other, 9000 other
    uint32_t boss_moves = 0, fog_animations = 0, dialogs = 0, last_dialog = 0;
    uint32_t bad_effects = 0;

    static int doorSlot(uint32_t object) {
        if (object >= 1811100 && object <= 1811106) return int(object - 1811100);
        return object == 1811110 ? 7 : -1;
    }
    bool doorOpen(uint32_t object) const {
        if (object == 1811111) return gate_open;
        if (object == 1811115) return side_open;
        const int i = doorSlot(object);
        return i >= 0 && door_open[i];
    }
    void drain() {
        for (uint8_t i = 0; i < events.effectCount(); ++i) {
            const AsylumEffect& e = events.effect(i);
            switch (e.kind) {
                case AsylumEffectKind::DoorState:
                    if (e.a == 1811111) gate_open = e.b != 0;
                    else if (e.a == 1811115) side_open = e.b != 0;
                    else if (doorSlot(e.a) >= 0) door_open[doorSlot(e.a)] = e.b != 0;
                    else { ++bad_effects; fprintf(stderr, "route: door %u\n", unsigned(e.a)); }
                    break;
                case AsylumEffectKind::BossEntrance:
                    ++entrances;
                    if (!boss.beginEntrance()) { ++bad_effects; fprintf(stderr, "route: entrance refused in state %s\n", asylumDemonStateName(boss.state())); }
                    else {
                        AsylumDemonInput in; in.dt = 1.0f / 30; in.clip_id = 9060; in.clip_finished = true;
                        boss.update(in); // the drop clip ends: Idle
                    }
                    break;
                case AsylumEffectKind::BossAiEnabled: ++ai_enables; break;
                case AsylumEffectKind::BossMove: ++boss_moves; if (e.a != 1812301) ++bad_effects; break;
                case AsylumEffectKind::PlayerAnimation: fog_animations += e.a == 7410; break;
                case AsylumEffectKind::RespawnPoint: respawn = e.a; break;
                case AsylumEffectKind::Save: ++saves; break;
                case AsylumEffectKind::LotAwarded: {
                    const bool awarded = ProgressionState::LotResult(e.b) == ProgressionState::LotResult::Awarded;
                    if (e.a == 2660) ++lot_awards[awarded ? 0 : 2];
                    else if (e.a == 9000) ++lot_awards[awarded ? 1 : 3];
                    else { ++bad_effects; fprintf(stderr, "route: lot %u\n", unsigned(e.a)); }
                    break;
                }
                case AsylumEffectKind::Escaped: ++escapes; break;
                case AsylumEffectKind::BossDefeated: ++defeats; break;
                case AsylumEffectKind::LevelComplete: ++completions; break;
                case AsylumEffectKind::Dialog: ++dialogs; last_dialog = e.a; break;
                case AsylumEffectKind::BattleStart:
                case AsylumEffectKind::PlayerFace: break;
            }
        }
        events.clearEffects();
    }
    // Boss placement as the application does it after a load or a death.
    void placeBoss() {
        boss.reset(state.flag(16));
        if (state.flag(16)) return;
        boss.enterEncounter(); // Standby at 1812305
        if (state.flag(11810314)) boss.resetAfterPlayerDeath(); // after the escape: on the nest
    }
    void newSession(const ProgressionState* restored = nullptr) {
        if (restored) state = *restored; else { state.newGame(); state.setFlag(1060); }
        events = AsylumEventCoordinator();
        for (bool& d : door_open) d = false;
        gate_open = side_open = false;
        events.onMapLoad(state, true);
        drain();
        placeBoss();
    }
    void die() {
        events.onMapLoad(state, false);
        drain();
        placeBoss();
    }
    void rest(uint32_t bonfire) {
        BonfireController().interact(bonfire, state);
        respawn = BonfireController::spawnFor(bonfire);
        events.onRest();
        // As the application: standby while the entrance is pending, otherwise back on the nest.
        if (state.flag(16)) return;
        if (!state.flag(11810314)) { boss.reset(false); boss.enterEncounter(); }
        else boss.resetAfterPlayerDeath();
    }
    void step(Vec3 feet, float seconds = 1.0f / 30, bool escape_collision = false, bool alive = true) {
        const int frames = seconds <= 1.0f / 30 ? 1 : int(seconds * 30.0f + 0.5f);
        for (int i = 0; i < frames; ++i) {
            AsylumFrame f;
            f.dt = 1.0f / 30;
            f.player_feet = feet;
            f.player_alive = alive;
            f.on_escape_collision = escape_collision;
            f.boss_hp_zero = boss.state() == AsylumDemonState::Dying || boss.state() == AsylumDemonState::Defeated;
            f.boss_dead = boss.state() == AsylumDemonState::Defeated;
            events.update(f, state);
            drain();
        }
    }
    bool openDoor(uint32_t object) {
        if (!asylumDoorPlayerOperable(object) || doorOpen(object) || !canOpenDoor(object, state)) return false;
        events.onObjectActivated(object, state);
        if (object == 1811111) gate_open = true;
        else if (doorSlot(object) >= 0) door_open[doorSlot(object)] = true;
        drain();
        return true;
    }
    // Damage to zero and the death clip: HealthRatio <= 0 on one frame, CharacterDead later.
    void killBoss(Vec3 feet) {
        AsylumDemonInput in;
        in.dt = 1.0f / 30;
        in.player_feet = feet;
        in.boss_feet = feet + Vec3(0, 0, 3);
        boss.takeDamage(AsylumDemonController::kMaxHp);
        step(feet);                  // HealthRatio <= 0 (routing 11810300)
        in.clip_id = 2200;
        in.clip_finished = true;
        boss.update(in);             // Dying -> Defeated
        step(feet);                  // CharacterDead -> 11810001
    }
    bool takeOscarGifts() {
        if (oscar.interact(state).action != OscarAction::Dialogue) return false;
        for (int i = 0; i < 6; ++i) oscar.advance(state, 6);
        if (!oscar.awaitingChoice() || oscar.choose(state, 0).action != OscarAction::Accepted) return false;
        OscarResult r{};
        for (int i = 0; i < 9; ++i) r = oscar.advance(state, 9);
        if (r.action != OscarAction::EstusGift) return false;
        if (oscar.advance(state, 1).action != OscarAction::KeyGift) return false;
        for (int i = 0; i < 3; ++i) oscar.advance(state, 3);
        return !oscar.dialogueActive();
    }
};

void asylum_regions() {
    // Base anchoring: the exit region 1812000 (y 210, height 5) holds the floor at 212.68; a centred
    // box ([207.5, 212.5]) would not.
    CHECK(insideAsylumRegion(1812000, kExitFloor));
    CHECK(!insideAsylumRegion(1812000, kExitFloor + Vec3(0, 2.4f, 0)));
    CHECK(!insideAsylumRegion(1812000, Vec3(3.5f, 209.9f, 96.0f)));
    CHECK(insideAsylumRegion(1812996, kArenaFloor) && insideAsylumRegion(1812990, kArenaFloor));
    CHECK(!insideAsylumRegion(1812996, kArenaGateSide) && insideAsylumRegion(1812990, kArenaGateSide));
    CHECK(insideAsylumRegion(1812350, kBalconyFloor) && !insideAsylumRegion(1812990, kBalconyFloor));
    CHECK(insideAsylumRegion(1812998, kFogFloor) && insideAsylumRegion(1812121, kOscarDeathFloor));
    CHECK(insideAsylumRegion(1812400, Vec3(3.13f, 197.36f, 22.11f)));          // sphere
    CHECK(!insideAsylumRegion(1812400, Vec3(3.13f, 197.36f, 22.11f + 2.6f)));
    CHECK(!insideAsylumRegion(1812996, Vec3(NAN, 197.62f, 23.0f)) && !insideAsylumRegion(42, kArenaFloor));
    Vec3 anchor;
    float yaw = 1.0f;
    CHECK(asylumRegionAnchor(1812600, &anchor, &yaw) && std::fabs(yaw + 1.5707963f) < 1e-5f &&
          std::fabs(anchor.x - 6.37f) < 1e-5f);
    CHECK(asylumRegionAnchor(1812601, &anchor, &yaw) && std::fabs(yaw - 1.5707963f) < 1e-5f);
    CHECK(!canOpenDoor(1811115, ProgressionState()) && !asylumDoorPlayerOperable(1811115));
}

void asylum_route_normal() {
    RouteSim r;
    r.newSession();
    CHECK(r.state.flag(50000081) && r.state.flag(50001661) && r.state.flag(11810301)); // 11810300 routing
    CHECK(r.boss.state() == AsylumDemonState::Standby && !r.gate_open && !r.side_open);
    // Cell: key, door.
    CHECK(!r.openDoor(1811103));
    CHECK(r.state.collectStartingKey(false) == ProgressionState::TreasureResult::Collected);
    CHECK(r.openDoor(1811103) && r.state.flag(11810103));
    r.step(kCellFloor, 1.0f);
    CHECK(r.entrances == 0 && r.ai_enables == 0);
    // Death before the first encounter: nothing to redo, the cell door is still open.
    r.die();
    CHECK(r.doorOpen(1811103) && r.boss.state() == AsylumDemonState::Standby);
    r.rest(1811960);
    CHECK(r.state.flag(11810992) && r.respawn == 1812960);
    // Front gate, then the arena floor: entrance, gate shut behind, side door open.
    CHECK(r.openDoor(1811111) && r.state.flag(11810112) && r.gate_open);
    r.step(kArenaGateSide);
    CHECK(r.entrances == 0 && r.ai_enables == 0); // 1812990 alone starts nothing before 11810310
    r.step(kArenaFloor);
    CHECK(r.entrances == 1 && r.ai_enables == 1 && r.state.flag(11810310) && r.state.flag(11810314));
    CHECK(r.state.flag(11810315) && !r.state.flag(11810112) && !r.gate_open && r.side_open);
    CHECK(r.boss.state() == AsylumDemonState::Idle && r.events.bossEngages(kArenaFloor));
    CHECK(r.events.bossHudVisible());
    r.step(kArenaFloor, 2.0f);
    CHECK(r.entrances == 1 && r.ai_enables == 1); // no re-trigger while standing in the region
    // Death during the first encounter: the encounter replays from standby.
    r.die();
    CHECK(!r.state.flag(11810310) && !r.state.flag(11810314) && !r.state.flag(11810315));
    CHECK(!r.side_open && !r.gate_open && r.boss.state() == AsylumDemonState::Standby);
    CHECK(r.respawn == 1812960 && !r.events.bossHudVisible());
    CHECK(r.openDoor(1811111));
    r.step(kArenaFloor);
    CHECK(r.entrances == 2 && r.side_open && !r.gate_open);
    // Escape through the side door.
    r.step(kEastBonfire, 1.0f / 30, true);
    CHECK(r.escapes == 1 && r.state.flag(11810312) && !r.state.flag(11810315));
    CHECK(r.respawn == 1812961 && r.saves == 1 && !r.side_open && !canOpenDoor(1811111, r.state));
    r.step(kEastBonfire, 1.0f / 30, true);
    CHECK(r.escapes == 1 && r.saves == 1);
    CHECK(!r.events.bossHudVisible());
    // Death after the escape: the encounter does not replay, the boss waits on its nest.
    r.die();
    CHECK(r.state.flag(11810312) && r.state.flag(11810310) && r.state.flag(11810314));
    CHECK(r.boss.state() == AsylumDemonState::Idle && !r.side_open && !r.gate_open);
    CHECK(r.respawn == 1812961);
    r.rest(1811961);
    CHECK(r.state.flag(11810984) && r.respawn == 1812961);
    // Light wall 11810090 (set by the application's ActionButton), Oscar's gifts, his death.
    CHECK(r.state.setFlag(11810090));
    CHECK(r.takeOscarGifts());
    CHECK(r.state.quantity(2012) == 1 && r.state.quantity(2011) == 0 && r.state.quantity(201) == 5);
    CHECK(r.state.estusCapacity() == 5);
    CHECK(r.oscar.updateScriptedDeath(r.state, insideAsylumRegion(1812121, kOscarDeathFloor)));
    CHECK(r.oscar.lootCorpse(r.state).reward == ProgressionState::LotResult::AlreadyAwarded);
    // Death after Oscar's rewards: nothing is awarded twice, Oscar stays dead.
    r.die();
    CHECK(r.state.quantity(2012) == 1 && r.state.quantity(201) == 5 && r.state.flag(1073));
    CHECK(r.oscar.lootCorpse(r.state).reward == ProgressionState::LotResult::AlreadyAwarded);
    // Estus: use, empty refusal, bonfire refill.
    for (int i = 0; i < 5; ++i) CHECK(r.state.consume(201, 1));
    CHECK(!r.state.consume(201, 1) && r.state.quantity(201) == 0 && r.state.estusCapacity() == 5);
    r.rest(1811961);
    CHECK(r.state.quantity(201) == 5);
    // East key door upstairs.
    CHECK(r.openDoor(1811106) && r.state.flag(11810106));
    // Boss fog: prompt only in 1812998 facing the fog, then the source effects.
    CHECK(!r.events.fogPromptAvailable(kBalconyFloor, Vec3(0, 0, -1), r.state));
    CHECK(!r.events.fogPromptAvailable(kFogFloor, Vec3(0, 0, 1), r.state));
    CHECK(r.events.fogPromptAvailable(kFogFloor, Vec3(0, 0, -1), r.state));
    CHECK(r.events.traverseFog(r.state));
    r.drain();
    CHECK(r.boss_moves == 1 && r.fog_animations == 1 && r.events.fogUsed());
    r.step(kBalconyFloor);
    CHECK(r.events.bossAiEnabled() && r.events.bossHudVisible());
    CHECK(r.entrances == 2 && !r.side_open);
    // Death during the boss fight: HP back to full, no reward, the fog usable again.
    r.boss.takeDamage(300.0f);
    r.die();
    CHECK(r.boss.hp() == AsylumDemonController::kMaxHp && !r.state.flag(16) && !r.events.fogUsed());
    CHECK(r.lot_awards[0] == 0 && !r.events.bossAiEnabled());
    CHECK(r.events.traverseFog(r.state));
    r.drain();
    r.step(kBalconyFloor);
    r.step(kArenaFloor);
    CHECK(r.entrances == 2 && !r.side_open); // after the escape the first encounter never replays
    // Kill: no early routing (11810090 is on), the key from lot 2660, humanity five seconds later.
    r.killBoss(kArenaFloor);
    CHECK(r.state.flag(16) && r.state.flag(11810001) && r.defeats == 1 && !r.state.flag(11810300));
    CHECK(r.lot_awards[0] == 1 && r.state.quantity(2011) == 1 && r.state.quantity(ItemKind::Weapon, 852000) == 0);
    CHECK(r.gate_open && r.side_open && !r.events.bossHudVisible());
    CHECK(r.events.humanityPending() && r.state.quantity(500) == 0);
    r.step(kArenaFloor, 4.8f);
    CHECK(r.state.quantity(500) == 0);
    r.step(kArenaFloor, 0.4f);
    CHECK(r.lot_awards[1] == 1 && r.state.quantity(500) == 1 && !r.events.humanityPending());
    r.step(kArenaFloor, 10.0f);
    CHECK(r.defeats == 1 && r.lot_awards[0] == 1 && r.lot_awards[1] == 1);
    CHECK(!r.events.fogPromptAvailable(kFogFloor, Vec3(0, 0, -1), r.state));
    // Death after the key: still one key, one humanity, the gates stay open.
    r.die();
    r.step(kArenaFloor, 6.0f);
    CHECK(r.state.quantity(2011) == 1 && r.state.quantity(500) == 1 && r.defeats == 1);
    CHECK(r.gate_open && r.side_open && r.boss.state() == AsylumDemonState::Defeated);
    // Save and reload mid-route.
    uint8_t bytes[AsylumSaveCodec::kMaxEncodedBytes];
    AsylumSaveData save{};
    save.progression = r.state.snapshot();
    const uint32_t size = AsylumSaveCodec::encode(save, bytes, sizeof(bytes));
    AsylumSaveData loaded{};
    CHECK(size && AsylumSaveCodec::decode(bytes, size, &loaded));
    ProgressionState restored;
    CHECK(restored.restore(loaded.progression));
    r.newSession(&restored);
    CHECK(r.gate_open && r.side_open && r.doorOpen(1811103) && r.doorOpen(1811106) && !r.doorOpen(1811110));
    CHECK(r.boss.state() == AsylumDemonState::Defeated && r.state.quantity(2011) == 1);
    // Exit door, then region 1812000.
    CHECK(r.openDoor(1811110) && r.state.flag(11810110) && r.last_dialog == 10010870);
    r.step(Vec3(3.5f, 209.9f, 96.0f));
    CHECK(r.completions == 0);
    r.step(kExitFloor);
    CHECK(r.completions == 1 && r.state.flag(kAsylumCompletionFlag) && r.saves == 2);
    r.step(kExitFloor, 2.0f);
    CHECK(r.completions == 1);
    // Invariants after completion: no duplicate rewards, return-visit characters, doors on reload.
    CHECK(r.state.quantity(2011) == 1 && r.state.quantity(2012) == 1 && r.state.quantity(2010) == 1);
    CHECK(r.state.quantity(500) == 1 && r.state.quantity(ItemKind::Weapon, 852000) == 0);
    CHECK(r.state.estusCapacity() == 5 && r.bad_effects == 0 && r.events.droppedEffects() == 0);
    CHECK(!asylumCharacterEnabledForVisit(1810101, true) && asylumCharacterEnabledForVisit(1810201, true));
    save.progression = r.state.snapshot();
    const uint32_t size2 = AsylumSaveCodec::encode(save, bytes, sizeof(bytes));
    CHECK(size2 && AsylumSaveCodec::decode(bytes, size2, &loaded) && restored.restore(loaded.progression));
    r.newSession(&restored);
    CHECK(r.doorOpen(1811110) && r.gate_open && r.completions == 1 && r.state.flag(kAsylumCompletionFlag));
}

void asylum_route_early_kill() {
    RouteSim r;
    r.newSession();
    CHECK(r.state.collectStartingKey(false) == ProgressionState::TreasureResult::Collected);
    CHECK(r.openDoor(1811103) && r.openDoor(1811111));
    r.step(kArenaFloor);
    CHECK(r.entrances == 1 && r.side_open && !r.gate_open);
    // Killed in the first encounter, before the light wall: 11810300 moves the key to Oscar.
    r.killBoss(kArenaFloor);
    // 50001661 is on again: the award of row 2661 sets its getItemFlagId.
    CHECK(r.state.flag(11810300) && r.state.flag(50001660) && !r.state.flag(50000081) && r.state.flag(50001661));
    CHECK(r.state.flag(16) && r.lot_awards[0] == 1);
    CHECK(r.state.quantity(2011) == 0 && r.state.quantity(ItemKind::Weapon, 852000) == 1);
    CHECK(r.gate_open && r.side_open && !canOpenDoor(1811110, r.state));
    r.step(kArenaFloor, 6.0f);
    CHECK(r.state.quantity(500) == 1);
    // The escape event needs 16 off: it never fires after the kill.
    r.step(kEastBonfire, 1.0f / 30, true);
    CHECK(r.escapes == 0 && !r.state.flag(11810312));
    // Reload: the routing does not come back (11810301), the hammer is not awarded twice.
    r.die();
    CHECK(!r.state.flag(50000081) && r.state.quantity(ItemKind::Weapon, 852000) == 1 && r.gate_open && r.side_open);
    // Oscar's chain now carries Big Pilgrim's Key (lot 1081).
    CHECK(r.state.setFlag(11810090));
    CHECK(r.takeOscarGifts());
    CHECK(r.state.quantity(2011) == 1 && r.state.quantity(2012) == 1 && r.state.quantity(201) == 5);
    CHECK(r.openDoor(1811110));
    r.step(kExitFloor);
    CHECK(r.completions == 1 && r.state.flag(kAsylumCompletionFlag));
    CHECK(r.lot_awards[0] == 1 && r.lot_awards[1] == 1 && r.bad_effects == 0);
}

void asylum_route_boundaries() {
    // A death within five seconds of the kill loses the humanity (common 970 returns once 16 is on).
    RouteSim r;
    r.newSession();
    CHECK(r.state.collectStartingKey(false) == ProgressionState::TreasureResult::Collected);
    CHECK(r.openDoor(1811103) && r.openDoor(1811111));
    r.step(kArenaFloor);
    CHECK(r.state.setFlag(11810090)); // not an early kill
    r.killBoss(kArenaFloor);
    CHECK(r.state.quantity(2011) == 1 && !r.state.flag(11810300));
    r.step(kArenaFloor, 2.0f);
    r.die();
    r.step(kArenaFloor, 8.0f);
    CHECK(r.state.quantity(500) == 0 && r.lot_awards[1] == 0 && r.state.quantity(2011) == 1);
    // A dead player does not trigger regions; non-finite positions are ignored.
    RouteSim d;
    d.newSession();
    d.step(kArenaFloor, 1.0f / 30, false, false);
    CHECK(d.entrances == 0 && d.ai_enables == 0);
    d.step(Vec3(NAN, NAN, NAN));
    CHECK(d.entrances == 0 && d.completions == 0);
    // The exit region alone completes the map, as the source event does; the door is the only path.
    RouteSim e;
    e.newSession();
    e.step(kExitFloor);
    CHECK(e.completions == 1 && e.state.flag(kAsylumCompletionFlag));
    // Lot chains: all-or-nothing on capacity, unknown lots, shared-flag rows.
    ProgressionState full;
    full.newGame();
    for (uint32_t i = 0; i < ProgressionState::kMaxGoods; ++i) CHECK(full.add(100000 + i, 1));
    const auto before = full.snapshot();
    CHECK(full.awardLot(1080) == ProgressionState::LotResult::Capacity);
    const auto after = full.snapshot();
    CHECK(after.goods_count == before.goods_count && !full.flag(50000080));
    CHECK(full.awardLot(424242) == ProgressionState::LotResult::UnknownLot);
    ProgressionState bow;
    bow.newGame();
    CHECK(bow.awardLot(1810220) == ProgressionState::LotResult::Awarded);
    CHECK(bow.quantity(ItemKind::Weapon, 1200000) == 1 && bow.quantity(ItemKind::Weapon, 2000000) == 30);
    CHECK(bow.awardLot(1810220) == ProgressionState::LotResult::AlreadyAwarded);
    CHECK(inventoryKey(ItemKind::Goods, 2011) == 2011 && inventoryKey(ItemKind::Weapon, 852000) != 852000);
}

}  // namespace

static void asylum_route_end_to_end() {
    asylum_regions();
    asylum_route_normal();
    asylum_route_early_kill();
    asylum_route_boundaries();
}
