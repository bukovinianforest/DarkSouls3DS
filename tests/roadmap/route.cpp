// HOST-only ordinary HID replay. Start at SceneInfo, no player or event overrides.
// The process boundary exercises auto-load. Title rendering and cinematics are out of scope.
// Two processes on one isolated save slot: new profile -> take the cell key -> open the cell door ->
// walk back (autosaves) -> exit; second process -> Continue (prepareAsylumSave) -> check the key and
// the open door survived and no prompt is needed -> walk the same route. Ported from the 2026-11-22
// probe; frames at 30 Hz only.
#include "runtime/game_runtime.h"
#include "gameplay/progression/save_location.h"
#include <cmath>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <sys/wait.h>
#include <unistd.h>

namespace host_graphics { size_t liveBytes(); }
namespace ds::runtime {
using namespace ds::gameplay;

class RuntimeInputHarness {
public:
    static int run(const char* assets, const char* slot, bool resume, unsigned rate) {
        app::GameApp application;
        auto& cfg = application.config();
        if (std::strlen(assets) >= sizeof(cfg.data_root) || std::strlen(slot) >= sizeof(cfg.save_dir)) return 2;
        std::strcpy(cfg.data_root, assets);
        std::strcpy(cfg.save_dir, slot);
        std::strcpy(cfg.map, "m18_01_00_00");
        cfg.async = cfg.sound = cfg.ui = cfg.title_screen = false;

        PersistentSession session;
        if (!session.prepare(application) || !session.progression_save_enabled ||
            session.progression_save_loaded != resume || cfg.has_start) return 3;
        auto owner = std::make_unique<GameRuntime>(application, session);
        auto& runtime = *owner;
        auto& map = runtime.map_;
        const auto& p = session.progression;
        if (!map.lifecycle_.begin()) return 4;
        std::strcpy(map.map_id_, cfg.map);
        // Match the Asylum constructor in prepareSession and the door-state
        // application in initializeLighting. Do not mark the opening as seen.
        map.asylum_events.onMapLoad(session.progression, true);
        if (!runtime.loadScene()) return 5;
        runtime.initializeActors();
        if (!runtime.initializePlayer()) return 6;
        runtime.applyAsylumEffects();
        const auto start = runtime.player.position();
        std::printf("save=%s migration=%s loaded=%d\n", session.progression_save_path,
                    saveMigrationName(session.save_migration), int(session.progression_save_loaded));
        std::printf("resume=%d start=%.3f %.3f %.3f key=%u opened=%d enemies=%u\n", resume,
                    start.x, start.y, start.z, p.quantity(kDungeonCellKey),
                    p.flag(kStartingDoorActionFlag), unsigned(map.actors.enemy_ai_count));
        if (!map.actors.enemy_ai_count || p.quantity(kDungeonCellKey) != unsigned(resume) ||
            p.flag(kStartingDoorActionFlag) != resume) return 7;

        unsigned previous = 0, steps = 0, presses = 0;
        bool crossed = false, returned = false;
        runtime.frame_start = svcGetSystemTick();
        for (unsigned i = 0; i < 15 * rate; ++i) {
            runtime.frame = i;
            const Vec3 feet = runtime.player.position();
            const bool key = p.has(kDungeonCellKey);
            const bool opened = p.flag(kStartingDoorActionFlag);
            // Door 1811103 is at (-14.499, 185.239, 42.467) in runtime coordinates.
            const Vec3 target = crossed ? start : Vec3(-14.499f, 0, 40.9f);
            Vec3 delta = (key ? target : map.starting_treasure_pos) - feet;
            delta.y = 0;
            const bool interact = !key ? length(delta) < .86f : !opened && map.actors.door_hint >= 0;
            const Vec3 direction = interact || i < 10 || length(delta) < .01f ? Vec3() : normalize(delta);
            const Vec3 forward = forwardFromAngles(runtime.follow.orbitYaw(), 0);
            const Vec3 right = cross(forward, Vec3(0, 1, 0));
            // World button layout since f5dbafd (runtime_input.cpp worldButtons): the physical B
            // button interacts, physical A rolls/runs. The HID host takes physical bits.
            const unsigned keys = interact && !previous && i >= 10 ? KEY_B : 0;
            if (keys) ++presses;
            runtime_hid_host::circle = {s16(std::lround(150 * dot(direction, right))),
                                        s16(std::lround(150 * dot(direction, forward)))};
            runtime_hid_host::held = keys;
            runtime_hid_host::down = keys & ~previous;
            runtime_hid_host::up = previous & ~keys;
            previous = keys;
            runtime_hid_host::advance(1. / rate);
            GameRuntime::Frame frame;
            if (!runtime.pollInput(frame) || !runtime.updatePlayer(frame)) return 8;
            runtime.prepareView(frame);
            runtime.updateCombat(frame);
            runtime.saveProgression(false);
            steps += frame.simulation_steps;
            const auto after = runtime.player.position();
            if (!(i % 30) || keys)
                std::printf("frame=%u B=%u feet=%.3f %.3f %.3f hint=%d key=%u door=%d\n",
                            i, unsigned(keys != 0), after.x, after.y, after.z, map.actors.door_hint,
                            p.quantity(kDungeonCellKey), p.flag(kStartingDoorActionFlag));
            if (!crossed && after.z < 41.5f && p.flag(kStartingDoorActionFlag)) {
                std::printf("crossed frame=%u z=%.3f\n", i, after.z);
                crossed = true;
            }
            if (crossed && length(after - start) < .6f && runtime.player.grounded()) {
                returned = true;
                break;
            }
        }
        runtime.shutdown();
        std::printf("rate=%u resume=%d crossed=%d returned=%d presses=%u steps=%u saves_failed=%u live=%zu\n",
                    rate, resume, crossed, returned, presses, steps, session.save_worker.failures(),
                    host_graphics::liveBytes());
        return crossed && returned && steps && presses == (resume ? 0u : 2u) &&
               p.quantity(kDungeonCellKey) == 1 && p.flag(kStartingTreasureFlag) &&
               p.flag(kStartingDoorActionFlag) && !session.save_worker.failures() &&
               !host_graphics::liveBytes() ? 0 : 9;
    }
};
}  // namespace ds::runtime

static int replay(const char* assets, const char* output, unsigned rate) {
    char slot[160];
    const int n = std::snprintf(slot, sizeof(slot), "%s/route-XXXXXX", output);
    if (n < 0 || size_t(n) >= sizeof(slot) || !mkdtemp(slot)) return 2;
    std::printf("slot=%s\n", slot);
    for (unsigned pass = 0; pass < 2; ++pass) {
        std::fflush(stdout);
        const auto child = fork();
        if (!child) std::exit(ds::runtime::RuntimeInputHarness::run(assets, slot, pass != 0, rate));
        int status;
        if (child < 0) return 10;
        pid_t result;
        do { result = waitpid(child, &status, 0); } while (result < 0 && errno == EINTR);
        if (result != child || !WIFEXITED(status)) return 10;
        if (WEXITSTATUS(status)) return WEXITSTATUS(status);
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc != 3) return 2;
    setvbuf(stdout, nullptr, _IOLBF, 0);
    return replay(argv[1], argv[2], 30u);
}
