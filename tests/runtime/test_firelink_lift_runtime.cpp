// Firelink lift o1460 on the production map, actor, collision and frame paths (HOST fixture).
// Needs the lift overlay bundle (out/lift-20261210/bundle/DarkSouls3DS): m10_02 objs/o1460 with
// collision parts o1460_0000_PA/PB/GA/GB, and the m10_01 posed copy. The player placements and the
// synthetic progression are fixtures; nothing here is console or original-game runtime evidence.
#include "runtime/game_runtime.h"
#include "runtime/actor_integration.h"
#include "gameplay/progression/firelink_lift.h"
#include "gameplay/progression/actor_residency_tables.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <unistd.h>
#include <vector>
using namespace ds;
using namespace ds::gameplay;
namespace fs = ds::gameplay::firelink_lift_source;
namespace fl = ds::gameplay::firelink_lift;
#define REQUIRE(x) do { if (!(x)) { std::fprintf(stderr, "%s:%d REQUIRE %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)
namespace ds::runtime {
class RuntimeInputHarness {
    struct Boot {
        ds::app::GameApp app;
        PersistentSession persistent;
        std::unique_ptr<GameRuntime> r;
    };
    static std::unique_ptr<Boot> boot(const char* root, const char* map, bool activated, bool a_bottom,
                                      const Vec3* start = nullptr) {
        auto b = std::make_unique<Boot>();
        b->r = std::make_unique<GameRuntime>(b->app, b->persistent);
        auto& r = *b->r; auto& m = r.map_; auto& c = b->app.config(); auto& p = b->persistent.progression;
        REQUIRE(std::strlen(root) < sizeof(c.data_root));
        std::strcpy(c.data_root, root); std::strcpy(c.map, map);
        c.async = c.sound = c.ui = c.title_screen = c.anim_lod = false; c.game = true; c.original_ai = true;
        if (start) { c.has_start = true; c.start[0] = start->x; c.start[1] = start->y; c.start[2] = start->z; c.start[3] = 0; }
        p.newGame(7);
        REQUIRE(p.enterMap(world_maps::id(map)));
        if (activated) REQUIRE(p.setFlag(fs::kFlagActivated));
        if (a_bottom) REQUIRE(p.setFlag(fs::kFlagABottom));
        REQUIRE(m.lifecycle_.begin()); std::strcpy(m.map_id_, c.map);
        REQUIRE(r.loadScene()); r.initializeActors(); REQUIRE(r.initializePlayer());
        return b;
    }
    // One production frame: input, player (the lift hook runs inside), view, combat (afterBossUpdate).
    static void frame(GameRuntime& r, float dt) {
        runtime_hid_host::down = runtime_hid_host::held = runtime_hid_host::up = 0; runtime_hid_host::circle = {};
        runtime_hid_host::advance(dt); ++r.frame; GameRuntime::Frame f;
        REQUIRE(r.pollInput(f)); REQUIRE(r.updatePlayer(f)); r.prepareView(f); r.updateCombat(f);
    }
    static void place(GameRuntime& r, Vec3 feet) {
        r.player.setStart(feet, 0, &r.gameplayCollision());
        for (unsigned i = 0; i < 120; ++i) r.player.update({}, 0, 1.f / 60, &r.gameplayCollision());
        REQUIRE(r.player.grounded());
        (void)r.player.takeLandedHeight();
    }
    static void press(GameRuntime& r, uint32_t key) {
        runtime_hid_host::down = runtime_hid_host::held = key; runtime_hid_host::up = 0; runtime_hid_host::circle = {};
        runtime_hid_host::advance(1.f / 30); ++r.frame; GameRuntime::Frame f;
        REQUIRE(r.pollInput(f)); REQUIRE(r.updatePlayer(f)); r.prepareView(f); r.updateCombat(f);
    }
    // Floor height of platform `i` 1 m off its centre (the bare floor, not the plate).
    static float platformTop(GameRuntime& r, int i) {
        auto& m = r.map_; auto& L = m.firelink_lift;
        const Vec3 from(fs::kPlatformX + 1.f, 30.f, fs::kPlatformZ[i]);  // below the shaft ceiling (33.9)
        CollisionHit hit;
        REQUIRE(m.col_query.raycast(from, {0, -1, 0}, 100.f, {}, &hit));
        if (int(hit.surface.part) != L.platform_part[i])
            std::fprintf(stderr, "platform %d ray hit %s at y %.4f\n", i, m.coll.parts[hit.surface.part].name, hit.point.y);
        REQUIRE(int(hit.surface.part) == L.platform_part[i]);
        return hit.point.y;
    }
    static const CharacterData& liftData(Actors& a) {
        REQUIRE(a.world.valid(a.lift));
        const auto* d = a.world.modelData(a.world.model(a.lift)); REQUIRE(d); return *d;
    }
    static void requirePose(Actors& a, uint32_t clip_id) {  // the end pose of clip_id at speed 0
        const auto ah = a.world.animation(a.lift); const int model = a.anim.modelOf(ah);
        const int clip = a.anim.findClip(model, clip_id); AnimClipInfo info;
        REQUIRE(clip >= 0 && a.anim.clipInfo(model, clip, &info));
        REQUIRE(a.anim.clip(ah) == clip && std::fabs(a.anim.time(ah) - info.duration) < 1e-4f && a.anim.speed(ah) == 0);
    }
    static void requireReference(Actors& a) { REQUIRE(a.anim.clip(a.world.animation(a.lift)) < 0); }
    struct Heard { uint32_t id; Vec3 pos; };
    // Every TAE 129 event of `clip_id`, once, at its dummy (static model points; MSB rotation 0).
    static std::vector<Heard> expectedCues(Actors& a, uint32_t clip_id, bool* zero) {
        const CharacterData& d = liftData(a);
        const int clip = a.anim.findClip(a.anim.modelOf(a.world.animation(a.lift)), clip_id);
        REQUIRE(clip >= 0);
        CharTransform t; REQUIRE(a.world.getTransform(a.lift, &t));
        REQUIRE(std::fabs(t.rotation[3]) > .99999f);  // model axes are world axes
        std::vector<Heard> expected; *zero = false;
        const auto& anim = d.anims[clip];
        for (uint32_t k = 0; k < anim.event_count; ++k) {
            const auto& e = d.events[anim.first_event + k]; TaeSoundCue cue;
            if (e.type != 129 || !decodeTaeSound(e.type, e.params, e.param_size < 16 ? e.param_size : 16, &cue)) continue;
            int di = -1;
            for (uint32_t i = 0; i < d.dummy_count; ++i) if (d.dummies[i].ref_id == cue.dummy) di = int(i);
            REQUIRE(di >= 0);
            expected.push_back({cue.id, t.position + vec3(d.dummies[di].pos)});
            *zero |= e.start == 0 && cue.id == 146000000u;
        }
        return expected;
    }
    static void collect(Actors& a, std::vector<Heard>* heard) {
        for (int i = 0; i < a.sound_count; ++i)
            if (a.sounds[i].emitter && !std::strcmp(a.sounds[i].emitter, "o1460_0000")) heard->push_back({a.sounds[i].id, a.sounds[i].pos});
    }
    // The same multiset: every expected cue heard exactly once, nothing else.
    static void requireSameCues(const std::vector<Heard>& heard, const std::vector<Heard>& expected) {
        REQUIRE(heard.size() == expected.size());
        std::vector<bool> used(heard.size(), false);
        for (const auto& e : expected) {
            bool found = false;
            for (size_t k = 0; k < heard.size() && !found; ++k)
                if (!used[k] && heard[k].id == e.id && length(heard[k].pos - e.pos) < 1e-3f) used[k] = found = true;
            if (!found) std::fprintf(stderr, "missing cue %lu at (%.3f %.3f %.3f)\n", (unsigned long)e.id, e.pos.x, e.pos.y, e.pos.z);
            REQUIRE(found);
        }
    }
    // The host logf (runtime_burg_platform.cpp) prints to stdout: capture it to count log lines.
    struct StdoutCapture {
        int saved = -1; std::FILE* file = nullptr;
        void start() { std::fflush(stdout); saved = dup(1); file = std::tmpfile(); REQUIRE(saved >= 0 && file); REQUIRE(dup2(fileno(file), 1) >= 0); }
        std::string stop() {
            std::fflush(stdout); REQUIRE(dup2(saved, 1) >= 0); close(saved);
            std::string text; char buf[4096]; std::rewind(file);
            for (size_t n; (n = std::fread(buf, 1, sizeof buf, file)) > 0;) text.append(buf, n);
            std::fclose(file); std::fwrite(text.data(), 1, text.size(), stdout);  // keep it in the test log
            return text;
        }
    };
    static unsigned count(const std::string& text, const char* needle) {
        unsigned n = 0;
        for (size_t at = text.find(needle); at != std::string::npos; at = text.find(needle, at + 1)) ++n;
        return n;
    }

public:
    // The doors of Firelink. The aqueduct's (o1308, EMEVD 11010101) opens from the aqueduct alone and stays open. The lift
    // room's (o1465, ObjAct 11020120) asks for a key nobody can find, 2015: event 50 of the map opens it on every entry,
    // and whoever has no Master Key walks through it to New Londo all the same.
    static int doors(const char* root) {
        struct Place { const char* door; Vec3 push, pull; uint32_t flag; };
        const Place aqueduct{"o1308", {-50.99f, -33.7f, 9.55f}, {-49.08f, -33.7f, 8.37f}, 11010101};
        const Place lift{"o1465_0000", {-49.68f, -74.f, -51.97f}, {-50.88f, -74.f, -51.55f}, 11020120};
        {
            auto b = boot(root, "m10_02_00_00", false, false); auto& r = *b->r; auto& a = r.map_.actors;
            int door = -1;
            for (uint32_t i = 0; i < a.doors.count(); ++i) if (!std::strcmp(a.world.name(a.doors.handle(int(i))), lift.door)) door = int(i);
            REQUIRE(door >= 0 && a.doors.collisionPart(door) >= 0 && !b->persistent.progression.has(2100));
            REQUIRE(a.doors.state(door) == DoorState::Open && b->persistent.progression.flag(lift.flag));
            REQUIRE(!r.map_.world.partEnabled(uint32_t(a.doors.collisionPart(door))));
            for (int side = 0; side < 2; ++side) {   // through it, both ways
                const Vec3 from = side ? lift.pull : lift.push, to = side ? lift.push : lift.pull, way = normalize(Vec3(to.x - from.x, 0, to.z - from.z));
                place(r, from + Vec3(0, .2f, 0));
                PlayerInput in; in.move_x = way.x; in.move_z = -way.z;
                for (int k = 0; k < 45; ++k) r.player.update(in, 0, 1.f / 30, &r.gameplayCollision());
                const Vec3 gone = r.player.position() - to;
                std::printf("doors lift room side %d: %.2f m beyond it\n", side, gone.x * way.x + gone.z * way.z);
                REQUIRE(gone.x * way.x + gone.z * way.z > .3f);
            }
            r.shutdown();
        }
        {
            const Place& w = aqueduct;
            auto b = boot(root, "m10_02_00_00", false, false); auto& r = *b->r; auto& a = r.map_.actors;
            auto& p = b->persistent.progression;
            int door = -1;
            for (uint32_t i = 0; i < a.doors.count(); ++i) if (!std::strcmp(a.world.name(a.doors.handle(int(i))), w.door)) door = int(i);
            REQUIRE(door >= 0 && a.doors.collisionPart(door) >= 0 && a.doors.state(door) == DoorState::Closed);
            const auto use = [&](const Vec3& from, bool push) {
                const auto& part = r.map_.coll.parts[a.doors.collisionPart(door)];
                const Vec3 way(.5f * (part.aabb_min[0] + part.aabb_max[0]) - from.x, 0, .5f * (part.aabb_min[2] + part.aabb_max[2]) - from.z);
                place(r, from + Vec3(0, .2f, 0));
                r.player.setStart(r.player.position(), std::atan2(-way.x, -way.z), &r.gameplayCollision());
                for (int k = 0; k < 30; ++k) { // with the motion packs the main loop streams: the pull clip comes near a door
                    r.player.heal(r.player.maxHealth()); frame(r, 1.f / 30); r.streamWeaponPacks(); r.commitWeaponPacks();
                }
                const Vec3 at = r.player.position();
                std::printf("doors %s from %.2f %.2f %.2f hint=%d push=%d\n", w.door, at.x, at.y, at.z, a.door_hint, a.doors.pushSide(door, at));
                REQUIRE(a.door_hint == door && a.doors.pushSide(door, at) == push);
                const auto panel = [&] { // how the model stands: every bone's axes
                    std::vector<float> m; Mat34 bone;
                    for (int k = 0; k < 16; ++k) if (a.world.boneWorldTransform(a.doors.handle(door), k, &bone)) for (int q = 0; q < 12; ++q) m.push_back(bone.m[q / 4][q % 4]); // a bone that carries nothing has no place
                    return m;
                };
                const auto shut = panel();
                press(r, KEY_B);
                const uint32_t clip = r.player.actionClipId();
                for (int k = 0; k < 150; ++k) { r.player.heal(r.player.maxHealth()); frame(r, 1.f / 30); }
                std::printf("doors %s clip=%lu state=%d flag=%d\n", w.door, (unsigned long)clip, int(a.doors.state(door)), p.flag(w.flag));
                const bool open = a.doors.state(door) == DoorState::Open;
                REQUIRE(open == p.flag(w.flag) && (!open || clip == (push ? 7110u : 7112u)));
                const auto now = panel(); float swung = 0; std::printf("doors %s bones %zu %zu instance=%d visible=%d\n", w.door, shut.size() / 12, now.size() / 12, a.world.valid(a.doors.handle(door)), a.world.visible(a.doors.handle(door))); REQUIRE((!open || !shut.empty()) && now.size() == shut.size());
                for (size_t k = 0; k < now.size(); ++k) swung = std::max(swung, std::fabs(now[k] - shut[k]));
                std::printf("doors %s panel swung %.2f\n", w.door, swung); REQUIRE(open == (swung > .5f)); // it is seen open too
                return open;
            };
            REQUIRE(!use(w.pull, false)); REQUIRE(use(w.push, true));
            r.shutdown();
        }
        std::puts("FIRELINK doors PASS"); return 0;
    }
    static void restoreUnactivated(const char* root) {
        auto b = boot(root, "m10_02_00_00", false, false); auto& r = *b->r; auto& m = r.map_; auto& L = m.firelink_lift;
        REQUIRE(L.present && m.actors.world.valid(m.actors.lift) && L.object == m.actors.lift);
        for (unsigned i = 0; i < m.actors.doors.count(); ++i)
            REQUIRE(m.actors.doors.handle(int(i)) != m.actors.lift);  // never a DoorSystem door
        requireReference(m.actors);
        REQUIRE(L.machine.phase() == fl::Phase::Unarmed);
        const float top = platformTop(r, 0);
        std::printf("restore_unactivated: PA top %.4f PB top %.4f GA %u GB %u\n", top, platformTop(r, 1),
                    unsigned(m.world.partEnabled(L.gate_part[0])), unsigned(m.world.partEnabled(L.gate_part[1])));
        REQUIRE(std::fabs(top - 28.22f) <= .02f);
        REQUIRE(m.world.partEnabled(L.gate_part[1]) && !m.world.partEnabled(L.gate_part[0]));
        r.shutdown();
    }

    static void firstRide(const char* root) {
        auto b = boot(root, "m10_02_00_00", false, false); auto& r = *b->r; auto& m = r.map_; auto& a = m.actors;
        auto& L = m.firelink_lift; auto& p = b->persistent.progression;
        REQUIRE(L.present);
        place(r, Vec3(-7.23f, 28.27f, -109.30f));
        const Vec3 start = r.player.position(); const float hp = r.player.health();
        const float plate = start.y - platformTop(r, 0);  // the plate stands above the bare floor
        std::printf("first_ride: feet on plate A (%.4f %.4f %.4f)\n", start.x, start.y, start.z);
        // Expected cues: every TAE 129 event of clip 0, once, at its dummy (static model points).
        bool zero = false;
        const std::vector<Heard> expected = expectedCues(a, fs::kClipFirstDown, &zero);
        REQUIRE(zero && !expected.empty());
        std::vector<Heard> heard;
        float lowest_ground = 1e9f;
        for (unsigned i = 0; i < 660; ++i) {  // 22 s at 30 FPS
            frame(r, 1.f / 30); collect(a, &heard);
            if (i == 0) REQUIRE(p.flag(fs::kFlagActivated) && p.flag(fs::kFlagABottom) && L.running && L.clip == fs::kClipFirstDown);
            REQUIRE(r.player.grounded());
            lowest_ground = std::fmin(lowest_ground, r.player.position().y);
            if (i == 150) {  // pause_stops_clock: 5 s of paused frames move nothing
                const float time = L.time, off = L.offset[0], y = r.player.position().y;
                const float anim_time = a.anim.time(a.world.animation(a.lift));
                r.paused = true;
                for (unsigned k = 0; k < 150; ++k) { frame(r, 1.f / 30); collect(a, &heard); }
                r.paused = false;
                REQUIRE(L.time == time && L.offset[0] == off && m.world.verticalOffset(uint32_t(L.platform_part[0])) == off);
                REQUIRE(a.anim.time(a.world.animation(a.lift)) == anim_time && r.player.position().y == y);
                std::printf("pause_stops_clock: time %.4f unchanged over 150 paused frames\n", time);
            }
        }
        const Vec3 end = r.player.position();
        std::printf("first_ride: end feet (%.4f %.4f %.4f) grounded=%u HP %.3f -> %.3f time %.4f/%.4f running=%u GA=%u GB=%u heard=%zu expected=%zu\n",
                    end.x, end.y, end.z, unsigned(r.player.grounded()), hp, r.player.health(), L.time, L.duration,
                    unsigned(L.running), unsigned(m.world.partEnabled(L.gate_part[0])), unsigned(m.world.partEnabled(L.gate_part[1])),
                    heard.size(), expected.size());
        REQUIRE(p.flag(fs::kFlagActivated) && p.flag(fs::kFlagABottom));
        // The platform A floor ends at -44.535 (bone _00 at its lowest key). The rider stands on plate A,
        // whose collision rides rigidly in part PA 0.050 m above the floor (the drawn plate bone _04 dips
        // 0.0745 m during the ride, the collision does not), so the feet end one plate height higher.
        std::printf("first_ride: floor end -44.535, plate height %.4f, feet %.4f\n", plate, end.y);
        REQUIRE(std::fabs(end.y - (-44.535f + plate)) <= .02f && r.player.grounded());
        REQUIRE(std::fabs(end.y - (start.y + fs::kLowestOffset)) <= .02f);  // carried by the whole travel
        REQUIRE(std::fabs(end.x - start.x) < .01f && std::fabs(end.z - start.z) < .01f);
        REQUIRE(r.player.health() == hp);  // no fall damage (landed heights: interrupted_ride)
        REQUIRE(m.world.partEnabled(L.gate_part[0]) && !m.world.partEnabled(L.gate_part[1]));
        REQUIRE(L.machine.phase() == fl::Phase::WaitLeave);
        // Exactly the clip's cues, each once.
        requireSameCues(heard, expected);
        r.shutdown();
    }

    // flag_pool_full: the flag write is refused, the lift waits (no clip, no carry, flags unchanged) with
    // one log line, and the request repeats until a slot frees up; the ride then runs in step.
    static void flagPoolFull(const char* root) {
        auto b = boot(root, "m10_02_00_00", false, false); auto& r = *b->r; auto& m = r.map_; auto& a = m.actors;
        auto& L = m.firelink_lift; auto& p = b->persistent.progression;
        REQUIRE(L.present);
        uint32_t filler = 0;
        for (uint32_t id = 990000000u; id < 990001000u && p.setFlag(id); ++id) filler = id;
        REQUIRE(filler && !p.setFlag(fs::kFlagActivated));  // the pool is full
        place(r, Vec3(-7.23f, 28.27f, -109.30f));
        const Vec3 start = r.player.position();
        StdoutCapture capture; capture.start();
        for (unsigned i = 0; i < 30; ++i) {
            frame(r, 1.f / 30);
            REQUIRE(!L.running && L.offset[0] == 0 && L.offset[1] == 0 && r.player.position().y == start.y);
        }
        const std::string text = capture.stop();
        const unsigned refused = count(text, "flag write 11020300/11020302 refused");
        std::printf("flag_pool_full: 30 refused frames, %u log line(s), lift still, flags %u/%u\n", refused,
                    unsigned(p.flag(fs::kFlagActivated)), unsigned(p.flag(fs::kFlagABottom)));
        REQUIRE(refused == 1);
        REQUIRE(!p.flag(fs::kFlagActivated) && !p.flag(fs::kFlagABottom));
        requireReference(a);
        REQUIRE(m.world.partEnabled(L.gate_part[1]) && !m.world.partEnabled(L.gate_part[0]));
        // The request writes both flags or neither: one free slot still refuses it (no half-written state).
        REQUIRE(p.setFlag(filler, false));
        for (unsigned i = 0; i < 5; ++i) frame(r, 1.f / 30);
        REQUIRE(!L.running && !p.flag(fs::kFlagActivated) && !p.flag(fs::kFlagABottom) && !p.flag(filler));
        REQUIRE(p.setFlag(filler - 1, false));  // the second slot frees up: the next frame writes and rides
        frame(r, 1.f / 30);
        REQUIRE(p.flag(fs::kFlagActivated) && p.flag(fs::kFlagABottom) && L.running && L.clip == fs::kClipFirstDown);
        for (unsigned i = 0; i < 300; ++i) frame(r, 1.f / 30);  // 10 s: the platform is well under way
        REQUIRE(L.offset[0] < -1.f && std::fabs((r.player.position().y - start.y) - L.offset[0]) < .02f);
        std::printf("flag_pool_full: slot freed -> ride clip 0, t %.3f, offset A %.4f, feet moved %.4f\n", L.time,
                    L.offset[0], r.player.position().y - start.y);
        r.shutdown();
    }

    static void interruptedRide(const char* root) {
        auto b = boot(root, "m10_02_00_00", false, false); auto& r = *b->r; auto& m = r.map_; auto& a = m.actors;
        auto& L = m.firelink_lift; auto& p = b->persistent.progression; auto& mod = r.map_module_.get();
        place(r, Vec3(-7.23f, 28.27f, -109.30f));
        // The hook as runtime_player_input calls it, then the player's fixed steps: the landed heights are visible.
        float landed = 0;
        for (unsigned i = 0; i < 300; ++i) {  // 10 s at 30 FPS
            GameRuntime::Frame f{}; mod.beforePlayerSteps(r, f, 2 * FixedStep::kStep);
            for (int s = 0; s < 2; ++s) {
                r.player.update({}, 0, FixedStep::kStep, &r.gameplayCollision());
                landed = std::fmax(landed, r.player.takeLandedHeight());
                REQUIRE(r.player.grounded());
            }
            mod.afterBossUpdate(r, f); a.sound_count = 0;
        }
        REQUIRE(L.running && std::fabs(L.time - 10.f) < .05f && p.flag(fs::kFlagABottom));
        const Vec3 before = r.player.position();
        std::printf("interrupted_ride: feet y %.4f at t %.3f, largest landed receipt %.6f\n", before.y, L.time, landed);
        REQUIRE(landed < 1e-3f);
        p.resetEnemyDefeats(); respawnActors(&a, &p); mod.actorsReset(r);  // as a rest or a respawn
        requirePose(a, fs::kPoseS1);
        REQUIRE(!L.running && L.machine.phase() == fl::Phase::Armed && L.machine.aBottom());
        REQUIRE(m.world.partEnabled(L.gate_part[0]) && !m.world.partEnabled(L.gate_part[1]));
        REQUIRE(std::fabs(L.offset[0] - fs::kLowestOffset) < .02f && std::fabs(L.offset[1] - fs::kHighestOffset) < .02f);
        REQUIRE(m.world.verticalOffset(uint32_t(L.platform_part[0])) == L.offset[0]);
        REQUIRE(r.player.position().y == before.y);  // the restore carries nobody
        const float offsets[2] = {L.offset[0], L.offset[1]};
        for (unsigned i = 0; i < 60; ++i) {  // the player is off both platforms now: no ride replays
            GameRuntime::Frame f{}; mod.beforePlayerSteps(r, f, 2 * FixedStep::kStep); mod.afterBossUpdate(r, f);
            REQUIRE(!L.running && L.offset[0] == offsets[0] && L.offset[1] == offsets[1] && a.sound_count == 0);
        }
        REQUIRE(r.player.position().y == before.y);
        std::printf("interrupted_ride: restore -> clip 12 pose, PA %.4f PB %.4f\n", L.offset[0], L.offset[1]);
        r.shutdown();
    }

    // restore_s0: 11020300 on, 11020302 off -> clip 11 end pose: A at the top, B at the bottom, gate B closed.
    static void restoreS0(const char* root) {
        auto b = boot(root, "m10_02_00_00", true, false); auto& r = *b->r; auto& m = r.map_; auto& a = m.actors;
        auto& L = m.firelink_lift;
        REQUIRE(L.present);
        requirePose(a, fs::kPoseS0);
        REQUIRE(!L.running && L.machine.phase() == fl::Phase::Armed && !L.machine.aBottom());
        REQUIRE(std::fabs(L.offset[0] - fs::kHighestOffset) < .02f && std::fabs(L.offset[1] - fs::kLowestOffset) < .02f);
        for (int i = 0; i < 2; ++i) REQUIRE(m.world.verticalOffset(uint32_t(L.platform_part[i])) == L.offset[i]);
        REQUIRE(m.world.partEnabled(L.gate_part[1]) && !m.world.partEnabled(L.gate_part[0]));
        const float top = platformTop(r, 0);
        REQUIRE(std::fabs(top - (28.2199f + L.offset[0])) <= .02f);
        for (unsigned i = 0; i < 30; ++i) {  // the player stands far away: nothing moves
            frame(r, 1.f / 30);
            REQUIRE(!L.running && std::fabs(L.offset[0] - fs::kHighestOffset) < .02f);
        }
        std::printf("restore_s0: clip 11 pose, PA %.4f PB %.4f, PA top %.4f, GA %u GB %u\n", L.offset[0], L.offset[1], top,
                    unsigned(m.world.partEnabled(L.gate_part[0])), unsigned(m.world.partEnabled(L.gate_part[1])));
        r.shutdown();
    }

    // Booted in the Burg lift doorway (a load or a reload there): the placement wakes the copy before the
    // first frame, posed from the flags.
    static void burgCopy(const char* root, bool activated, bool a_bottom) {
        auto b = boot(root, "m10_01_00_00", activated, a_bottom, &kDoorway); auto& r = *b->r; auto& a = r.map_.actors;
        REQUIRE(a.world.valid(a.lift));
        for (unsigned i = 0; i < a.doors.count(); ++i) REQUIRE(a.doors.handle(int(i)) != a.lift);
        const char* pose = !activated ? "reference pose" : a_bottom ? "clip 12 end pose" : "clip 11 end pose";
        if (!activated) requireReference(a); else requirePose(a, a_bottom ? fs::kPoseS1 : fs::kPoseS0);
        REQUIRE(!r.map_.firelink_lift.present);  // no collision, clock or sound in the Burg
        for (uint32_t i = 0; i < r.map_.coll.part_count; ++i) REQUIRE(std::strncmp(r.map_.coll.parts[i].name, "o1460", 5));
        std::printf("burg_copy_poses: flags %u/%u -> %s\n", unsigned(activated), unsigned(a_bottom), pose);
        r.shutdown();
    }

    // Burg side of the lift doorway (x > kSeamX), on its floor.
    static inline const Vec3 kDoorway{-1.5f, 28.5f, -108.0f};
    // The Burg copy is a residency object unit (actor_residency_tables.h, 55/70 m like c2570).
    static int liftUnit(const Actors& a) {
        for (int u = 0; u < a.residency.count; ++u)
            if (a.residency.units[u].source && !std::strcmp(a.residency.units[u].source->model, "o1460")) return u;
        return -1;
    }
    // The copy's world bounds over every pose, recomputed here from the model and its MSB placement:
    // the bind-pose AABB with the model origin (the platforms' lowest pose sits at the origin).
    static void liftBounds(const Actors& a, Vec3* lo, Vec3* hi) {
        const Model* model = nullptr;
        for (int i = 0; i < a.model_count; ++i) if (!std::strcmp(a.models[i].name, "o1460")) model = &a.models[i];
        REQUIRE(model && model->data.info && model->data.instance_count == 1);
        const auto& in = model->data.instances[0]; const auto& info = *model->data.info;
        REQUIRE(std::fabs(in.yaw) < 1e-5f);  // model axes are world axes
        *lo = vec3(in.pos) + Vec3(std::fmin(info.aabb_min[0], 0.f), std::fmin(info.aabb_min[1], 0.f), std::fmin(info.aabb_min[2], 0.f));
        *hi = vec3(in.pos) + Vec3(std::fmax(info.aabb_max[0], 0.f), std::fmax(info.aabb_max[1], 0.f), std::fmax(info.aabb_max[2], 0.f));
    }
    // A point `d` metres east of the copy's bounds at doorway height (inside the shaft's y extent).
    static Vec3 atDistance(const Actors& a, float d) {
        Vec3 lo, hi; liftBounds(a, &lo, &hi);
        REQUIRE(lo.y < 28.5f && hi.y > 28.5f);
        return Vec3(hi.x + d, 28.5f, .5f * (lo.z + hi.z));
    }
    // One 30 FPS gameplay update (two fixed steps) with the player held at `at`: the residency runs in
    // updateCombat, as in production; the player is not simulated (the points need not be floor).
    static void residencyFrame(GameRuntime& r, const Vec3& at) {
        r.player.setStart(at, 0, &r.gameplayCollision());
        GameRuntime::Frame f{}; f.dt = 1.f / 30; f.simulation_steps = 2; ++r.frame;
        r.prepareView(f); r.updateCombat(f);
    }
    // Placed actors waiting for an instance (asleep units' and groups' members).
    static int dormantActors(const Actors& a) {
        int n = 0;
        for (int i = 0; i < a.actor_count; ++i) n += a.actors[i].dormant && a.actors[i].visit_enabled;
        return n;
    }
    // Asleep: no instance, no keys, no GPU upload of its own (a drawn one waits for the next beginFrame).
    static void requireLiftAsleep(GameRuntime& r, int u) {
        auto& a = r.map_.actors; const auto& unit = a.residency.units[u]; const Model& m = a.models[unit.model];
        REQUIRE(!unit.resident && a.residency.waking != u && !a.world.valid(a.lift));
        REQUIRE(!m.gpu.data && m.gpu.gpu_bytes == 0 && !m.gpu.vdat && !m.data.clip_keys && !m.data.keys);
    }
    // Units wake one at a time, so those nearer than the lift (the church's channeler, the smith) come first.
    // Wakes the copy at `at` within `frames` updates; every update that leaves an instance leaves it
    // posed (`check`), so no frame draws the bind pose.
    template <class Check> static unsigned wakeAt(GameRuntime& r, int u, const Vec3& at, unsigned frames, Check check) {
        auto& a = r.map_.actors; unsigned n = 0;
        for (; n < frames && !a.residency.units[u].resident; ++n) {
            residencyFrame(r, at);
            if (a.world.valid(a.lift)) check();
        }
        REQUIRE(a.residency.units[u].resident && a.world.valid(a.lift));
        check();
        return n;
    }

    static void burgCopySleep(const char* root) {
        // S1 (both flags): booted at the map start, far from the lift room.
        auto b = boot(root, "m10_01_00_00", true, true); auto& r = *b->r; auto& a = r.map_.actors;
        auto& R = a.residency; auto& p = b->persistent.progression; auto& mod = r.map_module_.get();
        const int u = liftUnit(a);
        REQUIRE(u >= 0);
        const auto& unit = R.units[u]; const Model& m = a.models[unit.model];
        REQUIRE(unit.source->load_radius == 55.f && unit.source->release_radius == 70.f);
        Vec3 lo, hi; liftBounds(a, &lo, &hi);
        std::printf("burg_copy_sleep: bounds (%.3f %.3f %.3f)..(%.3f %.3f %.3f), boot start (%.2f %.2f %.2f)\n",
                    lo.x, lo.y, lo.z, hi.x, hi.y, hi.z, r.player.position().x, r.player.position().y, r.player.position().z);
        requireLiftAsleep(r, u);
        // The sleeping copy keeps its instance slot: the roster is placed as with the copy resident. The Bell
        // Gargoyle tail c5352 keeps one more slot while it can still be cut (Task 10 tail slot reserve,
        // memberSlotFree): its reserve, or its instance once loaded, is not the copy's.
        const auto tailSlot = [&a] { return unsigned(a.gargoyle_tail_reserve && a.gargoyle_tail_model < 0); };
        REQUIRE(a.world.count() + 1 + tailSlot() <= a.world.capacity());
        const int waiting = dormantActors(a);
        std::printf("burg_copy_sleep: world instances %lu/%lu, %d roster members waiting for a slot\n",
                    (unsigned long)a.world.count(), (unsigned long)a.world.capacity(), waiting);
        // Geometry budget: a fixture gameplay budget (preloadMap needs console memory figures).
        constexpr uint32_t kBudget = 8u << 20;
        r.gameplay_geometry_budget = kBudget; r.gameplay_linear_budget_ = kBudget; r.residency_claim_ = 0;
        r.map_.scfg.geometry_budget = kBudget;
        // Its linear bytes (keys and mesh): before the first wake the load's bound (HOST: no upload,
        // so no mesh figure yet), the exact figures from the first wake on.
        auto bytes = [&] { return unit.key_linear_bytes + unit.mesh_bytes; };
        // Near the lift room the player is also within 55 m of the gargoyle roof (region 1012990's centre): the
        // Bell Gargoyle sound bank's claim (its SDAT block and the c5352 term, Task 7/10) lowers the same budget.
        // The copy's own claim is residencyGeometryClaim; the budget is checked net of the gargoyle term.
        // So do the models of the arena bosses (Unit::arena): the gargoyles' roof is near the lift room too. And the
        // player's own packs of reactions, resident on every map.
        auto arena = [&] {
            uint32_t held = 0;
            for (int k = 0; k < a.residency.count; ++k) {
                const auto& other = a.residency.units[k];
                bool holds = other.source->arena && (other.resident || other.wanted || k == a.residency.waking);
                for (int p = 0; p < a.residency.pending_count; ++p)
                    holds |= other.source->arena && a.residency.pending_gpu[p].data == &a.models[other.model].data;
                if (holds) held += other.key_linear_bytes + other.mesh_bytes;
            }
            return held;
        };
        auto gargoyle = [&] { return r.map_.gargoyle_sounds.claimBytes() + arena() + weaponPackGeometryClaim(&a); };
        // The Burg arrival spot of the owner's Azahar route (cal40), 125 m from the shaft.
        const Vec3 arrival(-47.7f, -33.6f, 10.1f);
        for (unsigned i = 0; i < 30; ++i) {
            residencyFrame(r, arrival); requireLiftAsleep(r, u);
            REQUIRE(residencyGeometryClaim(&a) == arena() && r.map_.scfg.geometry_budget == kBudget - gargoyle());
        }
        // Between the radii, coming from far: still asleep (only load_radius wakes it), and the claim
        // follows the state, so nothing is claimed yet.
        for (unsigned i = 0; i < 30; ++i) {
            residencyFrame(r, atDistance(a, 60.f)); requireLiftAsleep(r, u);
            REQUIRE(residencyGeometryClaim(&a) == arena() && r.map_.scfg.geometry_budget == kBudget - gargoyle());
        }
        std::printf("burg_copy_sleep: arrival (%.1f m) and 60 m from far: claim 0, budget %lu KiB\n",
                    length(Vec3(std::fmax(lo.x - arrival.x, 0.f) + std::fmax(arrival.x - hi.x, 0.f), 0.f,
                                std::fmax(lo.z - arrival.z, 0.f) + std::fmax(arrival.z - hi.z, 0.f))),
                    (unsigned long)(kBudget >> 10));
        // Inside 55 m: wakes over a few updates, posed S1 from the first update its instance exists;
        // its bytes are claimed from the update the wake begins.
        const unsigned updates = wakeAt(r, u, atDistance(a, 54.f), 90, [&] {   // after a gargoyle, whose keys lie compact
            requirePose(a, fs::kPoseS1);
            REQUIRE(residencyGeometryClaim(&a) == bytes() + arena() && r.map_.scfg.geometry_budget == kBudget - bytes() - gargoyle());
        });
        // (The HOST renderer uploads nothing: it only binds the data. The mesh is the file's VDAT.)
        REQUIRE(m.gpu.data == &m.data && m.data.clip_keys && unit.mesh_bytes > 200000u);
        std::printf("burg_copy_sleep: woke at 54 m in %u updates, clip 12 pose, mesh %lu B, keys %lu B\n", updates,
                    (unsigned long)unit.mesh_bytes, (unsigned long)(unit.key_normal_bytes + unit.key_linear_bytes));
        // A roster member may have taken a slot that was free meanwhile; none loses its own to the copy.
        std::printf("burg_copy_sleep: %d of %d still wait, %lu instances\n", dormantActors(a), waiting, (unsigned long)a.world.count());
        REQUIRE(a.world.count() + tailSlot() <= a.world.capacity() && dormantActors(a) <= waiting);
        // Between the radii, coming from near: stays awake, pose unchanged, bytes still claimed.
        for (float d : {60.f, 69.5f}) for (unsigned i = 0; i < 30; ++i) {
            residencyFrame(r, atDistance(a, d));
            REQUIRE(unit.resident && a.world.valid(a.lift)); requirePose(a, fs::kPoseS1);
            REQUIRE(residencyGeometryClaim(&a) == bytes() + arena() && r.map_.scfg.geometry_budget == kBudget - bytes() - gargoyle());
        }
        // A budget the budget_mb cap holds below the linear one is not lowered by the claim.
        REQUIRE(r.residency_claim_ == bytes() + gargoyle());
        r.gameplay_linear_budget_ = kBudget + (8u << 20);
        REQUIRE(bytes() + gargoyle() <= (8u << 20) && r.gameplayGeometryBudget() == kBudget);
        r.gameplay_linear_budget_ = kBudget + bytes() / 2;  // the cap holds only part of the claim
        REQUIRE(r.gameplayGeometryBudget() == kBudget + bytes() / 2 - bytes() - gargoyle());
        r.gameplay_linear_budget_ = kBudget;
        REQUIRE(r.gameplayGeometryBudget() == kBudget - bytes() - gargoyle());
        // Beyond 70 m: asleep at the next update; its upload is freed at the next beginFrame and stays
        // claimed until then.
        residencyFrame(r, atDistance(a, 70.5f));
        requireLiftAsleep(r, u);
        REQUIRE(a.world.count() + 1 + tailSlot() <= a.world.capacity() && dormantActors(a) <= waiting);
        bool pending = false;
        for (int k = 0; k < R.pending_count; ++k) pending |= R.pending_gpu[k].data == &m.data;
        REQUIRE(pending);
        const uint32_t pending_bytes = bytes();
        for (unsigned i = 0; i < 3; ++i) {
            REQUIRE(residencyGeometryClaim(&a) == pending_bytes + arena() && r.map_.scfg.geometry_budget == kBudget - pending_bytes - gargoyle());
            residencyFrame(r, atDistance(a, 70.5f)); requireLiftAsleep(r, u);
        }
        releaseResidencyGpu(&a, &r.renderer);
        REQUIRE(R.pending_count == 0);
        residencyFrame(r, atDistance(a, 70.5f));
        REQUIRE(residencyGeometryClaim(&a) == arena() && r.map_.scfg.geometry_budget == kBudget - gargoyle());
        std::printf("burg_copy_sleep: asleep beyond 70 m, %lu B claimed until the upload is released at beginFrame, then 0\n",
                    (unsigned long)pending_bytes);
        // Back between the radii while asleep: nothing claimed, no wake.
        for (unsigned i = 0; i < 30; ++i) {
            residencyFrame(r, atDistance(a, 60.f)); requireLiftAsleep(r, u);
            REQUIRE(bytes() > 200000u && residencyGeometryClaim(&a) == arena() && r.map_.scfg.geometry_budget == kBudget - gargoyle());
        }
        std::printf("burg_copy_sleep: asleep at 60 m from far: claim 0, budget %lu KiB\n",
                    (unsigned long)(r.map_.scfg.geometry_budget >> 10));
        // Crossing either radius back and forth (with beginFrame's release each update) changes the
        // claim once: the state's hysteresis is the claim's.
        {
            StdoutCapture flap; flap.start();
            for (unsigned i = 0; i < 60; ++i) { residencyFrame(r, atDistance(a, i & 1 ? 55.1f : 54.9f)); releaseResidencyGpu(&a, &r.renderer); }
            const bool woke = unit.resident;
            for (unsigned i = 0; i < 60; ++i) { residencyFrame(r, atDistance(a, i & 1 ? 70.1f : 69.9f)); releaseResidencyGpu(&a, &r.renderer); }
            const std::string text = flap.stop();
            const unsigned changes = count(text, "geometry claim=");
            REQUIRE(woke && changes == 2);
            requireLiftAsleep(r, u);
            REQUIRE(residencyGeometryClaim(&a) == arena() && r.map_.scfg.geometry_budget == kBudget - gargoyle());
            std::printf("burg_copy_sleep: 60 updates across 55 m and 60 across 70 m: claim changed %u times\n", changes);
        }
        // A rest or respawn while it sleeps poses nothing and breaks nothing; the next wake poses it.
        p.resetEnemyDefeats(); respawnActors(&a, &p); mod.actorsReset(r); mod.worldObjectsRestored(r);
        requireLiftAsleep(r, u);
        wakeAt(r, u, atDistance(a, 10.f), 120, [&] { requirePose(a, fs::kPoseS1); });
        std::printf("burg_copy_sleep: rest while asleep, then wake -> clip 12 pose\n");
        // A wake refused for memory waits, logs once and retries like any residency member.
        residencyFrame(r, arrival); requireLiftAsleep(r, u); releaseResidencyGpu(&a, &r.renderer);
        R.room_override = true; R.room_normal = 64u << 20; R.room_linear = 0;
        StdoutCapture capture; capture.start();
        for (unsigned i = 0; i < 2 * ActorResidency::kRetryUpdates + 10; ++i) { residencyFrame(r, atDistance(a, 10.f)); requireLiftAsleep(r, u); }
        const std::string text = capture.stop();
        const unsigned deferred = count(text, "wake-deferred unit=o1460 reason=memory");
        REQUIRE(deferred == 1 && unit.deferred && unit.retry > 0);
        R.room_override = false;
        const unsigned retried = wakeAt(r, u, atDistance(a, 10.f), ActorResidency::kRetryUpdates + 120, [&] { requirePose(a, fs::kPoseS1); });
        REQUIRE(!unit.deferred);
        std::printf("burg_copy_sleep: refused wake logged %u time(s), woke %u updates after room returned\n", deferred, retried);
        r.shutdown();
        // S0 and the reference pose: wake from far after a sleep.
        for (int k = 0; k < 2; ++k) {
            auto b2 = boot(root, "m10_01_00_00", k == 0, false); auto& r2 = *b2->r; auto& a2 = r2.map_.actors;
            const int u2 = liftUnit(a2); REQUIRE(u2 >= 0);
            requireLiftAsleep(r2, u2);
            auto check = [&] { if (k == 0) requirePose(a2, fs::kPoseS0); else requireReference(a2); };
            wakeAt(r2, u2, atDistance(a2, 40.f), 120, check);
            residencyFrame(r2, atDistance(a2, 100.f)); requireLiftAsleep(r2, u2); releaseResidencyGpu(&a2, &r2.renderer);
            wakeAt(r2, u2, atDistance(a2, 0.f), 120, check);
            std::printf("burg_copy_sleep: flags %d/0 -> %s after wake, sleep, wake\n", k == 0, k == 0 ? "clip 11 end pose" : "reference pose");
            r2.shutdown();
        }
    }
};
} // namespace ds::runtime

int main(int argc, char** argv) {
    REQUIRE(argc == 2 || argc == 3);
    using H = ds::runtime::RuntimeInputHarness;
    if (argc == 3 && !std::strcmp(argv[2], "doors")) return H::doors(argv[1]);
    H::restoreUnactivated(argv[1]);
    H::firstRide(argv[1]);
    H::interruptedRide(argv[1]);
    H::restoreS0(argv[1]);
    H::flagPoolFull(argv[1]);
    H::burgCopy(argv[1], true, true);
    H::burgCopy(argv[1], true, false);
    H::burgCopy(argv[1], false, false);
    H::burgCopySleep(argv[1]);
    std::puts("FIRELINK_LIFT runtime PASS: restore S1/S0/reference, first ride with carry and sounds, pause, interrupted ride, "
              "full flag pool, Burg posed copy S1/S0/reference, Burg copy distance sleep 55/70 m");
    return 0;
}
