#pragma once
#include "gameplay/testing/seam_residency_input.h"
#include "gameplay/testing/death_humanity_input.h"
#include "player_session.h"
#include "finite_audio.h"
#include "gameplay/testing/burg_combat_test.h"
#include "gameplay/testing/crow_return_input.h"
#include "gameplay/progression/progression_state.h"
#include "gameplay/progression/save_location.h"
#include "gameplay/progression/save_worker_3ds.h"
namespace ds::app { class GameApp; }
namespace ds::runtime {
using namespace ds::gameplay;
class GameRuntime;
class PersistentSession {
public:
    bool prepare(ds::app::GameApp& app);
    // The data has no such map: every way to it is closed.
    bool absent(uint32_t map) const { return (absent_maps_&world_maps::bit(map))!=0; }
    // The map a place is at this time of the story: the Asylum of the second visit, once the crow has carried the player
    // away from the first (flag 11810000, the condition of its event 11810350) and the data holds it.
    uint32_t mapNow(uint32_t place) const {
        return place==world_maps::Asylum && progression.flag(11810000) && !absent(world_maps::AsylumReturn)?world_maps::AsylumReturn:place;
    }
    const char* mapName(uint32_t place) const { return world_maps::name(mapNow(place)); }
    const char* initialMap(const char* configured) const;
    bool storyEnded() const { return story_ended_; }
private:
#ifdef DS_RUNTIME_INPUT_HOST
    friend class RuntimeInputHarness;
#endif
    friend class GameRuntime;
    // Map modules (runtime/maps) are runtime implementation with the same access as GameRuntime.
    friend class AsylumModule;
    friend class BurgSeamModule;
    friend class TalkModule;
    friend class BurgModule;
    friend class FirelinkModule;
    friend class ScriptedModule;
    friend class ScriptedMap;
    // Input-only acceptance state survives natural map-session replacement.
    BurgCombatTest burg_finalization_input_;
    DeathHumanityInput death_humanity_input_;
    CrowReturnInput crow_return_input_;
    bool crow_fixture_placed_=false;
    bool prepared_ = false, worker_started_ = false, checkpoint_ready_ = false;
    // A failed first departure is retried on Continue, not every rollback frame.
    bool crow_departure_attempted_ = false;
    // Live transfer intent only: ordinary reloads never replay an arrival scene.
    uint32_t crow_return_arrival_ = 0;
    uint32_t story_arrival_ = 0;            // a scene of the map the player is sent to, shown on arrival
    bool story_ended_ = false;              // one of the two endings was played: the game goes back to its title
    uint32_t homeward_arrival_ = 0;
    bool warp_arrival_ = false; // that arrival is a warp between bonfires: the respawn point stays
    ProgressionState map_transfer_before_{}; // shared bounded rollback snapshot; never a second progression owner
    uint32_t absent_maps_=0;      // maps the data does not hold (map_paths.h absentMaps)
    uint32_t blocked_seam_map_=0;
    uint32_t refused_zone_map_=0; // the map that already asked for its other side (GameRuntime::updateZoneSide)
    char checkpoint_map_[16] = "m18_01_00_00";
    PlayerSession player_;
    FiniteAudio finite_audio;
    ProgressionState progression{};
    bool taurus_fixture_placed=false; // initial isolated acceptance spawn only; never persisted
    bool merchant_fixture_placed=false;
    bool optional_fixture_placed=false;
    bool critical_input_sent=false; // one diagnostic R1 per application, never saved
    gameplay::SeamResidencyInput seam_residency_input; // development HID only, not saved
    AsylumSaveData save_data{};
    char progression_save_path[256] = {};
    bool progression_save_enabled{};
    SaveMigration save_migration{};
    bool progression_save_loaded{};
    ProgressionSaveWorker save_worker{};
    uint32_t progression_save_attempted_revision{};
    uint32_t progression_save_written_revision{};
    uint32_t save_failures_seen{};
    uint64_t save_retry_after{};
};
}
