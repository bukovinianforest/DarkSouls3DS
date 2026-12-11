// Bell Gargoyles on the production map/player/interaction/progression paths (HOST fixture).
// Placements and the damage used to drive the HP ratio and the deaths are fixtures, never HID or
// native combat evidence. Needs a bundle with maps/m10_01_00_00/chars/c5350 and the o1403/o1404
// barriers in collision.dsc.
#include "runtime/game_runtime.h"
#include "gameplay/boss/asylum_demon_runtime.h"
#include "gameplay/boss/bell_gargoyle_fog_source.h"
#include "gameplay/boss/taurus_passage_source.h"
#include "gameplay/character/action_windows.h"
#include "gameplay/progression/world_object_policy.h"
#include "gameplay/progression/parish_bell_source.h"
#include "runtime/actor_integration.h"
#include "gameplay/cutscene/cinematic_video.h"
#include "cinematic_video_player_host.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
using namespace ds;
using namespace ds::gameplay;
namespace gs = ds::gameplay::bell_gargoyle_source;
#define REQUIRE(x) do { if (!(x)) { std::fprintf(stderr, "%s:%d REQUIRE %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)
namespace runtime_host { extern bool allow_cinematic_frames; }
namespace ds::runtime {
class RuntimeInputHarness {
    // Replays GroundedActionPassage::preflight sample by sample to name the refusing check.
    static void preflightReport(GameRuntime& r, const LineActionSource& source) {
        auto& m = r.map_; auto& A = m.actors;
        const auto& data = A.models[A.player_model].data; const int anim = animationIndex(data, source.clip);
        CharacterController::ActionClip clip;
        const bool ok = anim >= 0 && actionClip(data, source.clip, &clip) && sourceActionWindows(data, unsigned(anim), &clip);
        const auto& s = r.player.settings(); const WorldCollision& view = m.player_passage.collision();
        const int part = m.gargoyle_barriers.part(source.entity) >= 0 ? m.gargoyle_barriers.part(source.entity)
                                                                         : m.fog_barriers.part(source.entity);
        std::printf("preflight clip=%u ok=%u count=%d duration=%.3f radius=%.3f height=%.3f step=%.3f part=%d refusal=%u sample=%d\n",
                    unsigned(source.clip), unsigned(ok), clip.count, clip.duration, s.radius, s.height, s.step_height, part,
                    unsigned(m.player_passage.refusal()), m.player_passage.refusalSample());
        if (!ok) return;
        const Vec3 origin = r.player.position(); const Vec3 d = vec3(source.face) - origin;
        const float yaw = std::atan2(-d.x, -d.z); const Vec3 fwd(-std::sin(yaw), 0, -std::cos(yaw));
        struct Filter { const CollisionData* data; const PlayerCollisionLayers* layers; int part; } f{&m.coll, &m.player_collision_layers, part};
        CollisionFilter filter; filter.user = &f; filter.non_walkable_only = true;
        filter.accept = [](uint32_t t, void* u) { const auto& q = *static_cast<const Filter*>(u);
            return t < q.data->triangle_count && q.layers->accepts(t) && int(q.data->triangles[t].part) != q.part; };
        Vec3 prev = origin;
        for (int i = 0; i < clip.count; ++i) {
            Vec3 next = origin + fwd * clip.distance[i]; next.y = prev.y; SurfaceHit g, e;
            const Vec3 above(0, s.step_height + .04f, 0), lead = fwd * s.radius; const float reach = 2 * s.step_height + .08f;
            const bool centre = view.groundSupport(next + above, reach, s.radius, &g) && g.normal.y >= .65f;
            const bool leading = view.groundSupport(next + lead + above, reach, s.radius, &e) && e.normal.y >= .65f;
            const bool ground = centre || leading;
            if (leading && (!centre || e.point.y > g.point.y)) g = e;
            if (ground) next.y = g.point.y;
            const float support_y = next.y;
            const Vec3 before = next; view.resolveCapsule(&next, s.radius, s.height);
            SurfaceHit g2; bool ground2 = view.groundSupport(next + Vec3(0, .04f, 0), .08f, s.radius, &g2) && g2.normal.y >= .65f &&
                std::fabs(g2.point.y - next.y) <= .04f;
            if (!ground2) ground2 = view.groundSupport(next + lead + Vec3(0, .04f, 0), .08f, s.radius, &g2) && g2.normal.y >= .65f &&
                std::fabs(g2.point.y - next.y) <= .04f;
            const bool strict = ground2, descending = support_y < prev.y - 1e-3f;
            Vec3 again = next; view.resolveCapsule(&again, s.radius, s.height);
            const auto sweep = [&](float lift) { const Vec3 from = prev + Vec3(0, lift, 0);
                return m.col_query.sweepCapsule(from + Vec3(0, s.radius, 0), from + Vec3(0, s.height - s.radius, 0), s.radius,
                                                next - prev, filter, nullptr); };
            const bool plain = sweep(0), lifted = sweep(.01f);
            if (!ground2) { SurfaceHit low; ground2 = view.groundSupport(next + Vec3(0, .04f, 0), s.step_height + .08f, s.radius, &low) &&
                low.normal.y >= .65f && next.y - low.point.y <= s.step_height + .01f; if (ground2) g2 = low; }
            const unsigned swept = unsigned(plain) | unsigned(lifted) << 1;
            std::printf("  i=%02d strict=%u descending=%u support_y=%.4f previous_y=%.4f lift_support=%u sweep_plain=%u sweep_lift=%u\n",
                        i, unsigned(strict), unsigned(descending), support_y, prev.y, unsigned(ground2), unsigned(plain), unsigned(lifted));
            std::printf("  i=%02d dist=%.3f ground=%u gy=%.3f ny=%.3f resolve=%.4f support=%u sy=%.3f sny=%.3f settle=%.4f sweep_hit=%u at=(%.3f %.3f %.3f)\n",
                        i, clip.distance[i], unsigned(ground), g.point.y, g.normal.y, length(next - before), unsigned(ground2),
                        g2.point.y, g2.normal.y, length(again - next), unsigned(swept), next.x, next.y, next.z);
            prev = next;
        }
    }
    // test_taurus_fog_runtime's side approach: its root route hits the unrelated h1117B1 wall and must be refused.
    static int taurusSide(GameRuntime& r) {
        auto& m = r.map_;
        const auto place = [&](Vec3 feet, float yaw) {
            r.player.setStart(feet, yaw, &r.gameplayCollision());
            for (unsigned i = 0; i < 120; ++i) r.player.update({}, 0, 1.f / 60, &r.gameplayCollision());
            REQUIRE(r.player.grounded());
        };
        const auto press = [&](uint32_t down) { GameRuntime::Frame f{}; f.down = down; f.dt = 1.f / 60; r.updateLockAndInteractions(f); };
        place(Vec3(52.40999985f, 17.16279411f, 118.48999786f), 1.71523821f);
        for (unsigned i = 0; i < 180; ++i) { PlayerInput input; input.move_x = -1; r.player.update(input, 0, 1.f / 60, &r.gameplayCollision()); }
        press(0); REQUIRE(m.actors.taurus_fog_hint);
        press(KEY_A);
        std::printf("taurus side active=%u refusal=%u sample=%d\n", unsigned(m.player_passage.active()),
                    unsigned(m.player_passage.refusal()), m.player_passage.refusalSample());
        preflightReport(r, taurus_fog_source::kEntry);
        const bool refused = !m.player_passage.active();
        r.shutdown();
        std::puts(refused ? "TAURUS_SIDE refused PASS" : "TAURUS_SIDE admitted FAIL");
        return refused ? 0 : 1;
    }
    // Bell tower survey (flag 3 set before load): navmesh ladders, their source registration and
    // the lever/bell objects. Diagnostic output only.
    static int tower(GameRuntime& r) {
        auto& m = r.map_; auto& A = m.actors;
        std::printf("tower ladders total=%u\n", m.ladders.count());
        for (uint32_t i = 0; i < m.ladders.count(); ++i) {
            const auto& l = m.ladders.ladder(i);
            if (l.foot.x < -5 || l.foot.x > 30 || l.foot.z > -115 || l.foot.z < -160) continue;
            const auto* s = WorldObjectPolicy::ladder(1001, l.foot);
            std::printf("  ladder %u foot=(%.3f %.3f %.3f) top=%.3f facing=(%.2f %.2f) width=%.2f source=%lu\n", i, l.foot.x, l.foot.y,
                        l.foot.z, l.top, l.facing.x, l.facing.z, l.width, (unsigned long)(s ? s->entity : 0));
        }
        for (unsigned i = 0; i < A.doors.count(); ++i) {
            const auto h = A.doors.handle(int(i));
            if (!A.world.valid(h)) continue;
            const char* n = A.world.name(h);
            if (std::strncmp(n, "o1202", 5) && std::strncmp(n, "o1303", 5) && std::strncmp(n, "o1404", 5)) continue;
            DoorAction act; const bool has = A.doors.action(int(i), &act); CharTransform t; A.world.getTransform(h, &t);
            std::printf("  door %u %s at=(%.3f %.3f %.3f) action=%u anim=%u stand=(%.3f %.3f %.3f) facing=(%.2f %.2f)\n", i, n,
                        t.position.x, t.position.y, t.position.z, unsigned(has), act.player_anim, act.stand.x, act.stand.y, act.stand.z,
                        act.facing.x, act.facing.z);
        }
        const auto& scene = m.scene.data();
        for (uint32_t i = 0; i < scene.part_count; ++i)
            if (!std::strncmp(scene.parts[i].name, "o1202", 5) || !std::strncmp(scene.parts[i].name, "o1303", 5))
                std::printf("  scene part %s\n", scene.parts[i].name);
        for (unsigned i = 0; i < m.coll.part_count; ++i)
            if (!std::strncmp(m.coll.parts[i].name, "o1202", 5) || !std::strncmp(m.coll.parts[i].name, "o1303", 5))
                std::printf("  collision part %s\n", m.coll.parts[i].name);
        const Vec3 probes[] = {{7.09f, 49.9f, -131.0f}, {12.34f, 50.8f, -132.79f}, {10.75f, 67.0f, -142.37f}, {10.75f, 76.0f, -134.0f}};
        for (const auto& q : probes) {
            SurfaceHit g; const bool hit = m.player_passage.collision().groundSupport(q, 3.f, .3f, &g);
            std::printf("  ground below (%.2f %.2f %.2f): hit=%u y=%.3f ny=%.3f\n", q.x, q.y, q.z, unsigned(hit), g.point.y, g.normal.y);
        }
        r.shutdown();
        std::puts("TOWER survey done");
        return 0;
    }
    // Diagnostic (owner 2026-12-09: the far bell shots need the church too): what the source groups of
    // cut 35 show around the bell, by piece, chunk and cell, and the collision parts there.
    static int church(GameRuntime& r) {
        namespace pb = ds::gameplay::parish_bell_source;
        auto& m = r.map_; const SceneData& d = m.scene.data();
        const Vec3 bell(pb::kBellPosition[0], pb::kBellPosition[1], pb::kBellPosition[2]);
        const uint32_t* groups = CrowTransfer::sourceGroups(100100, 35); REQUIRE(groups);
        auto aabb2 = [](const Vec3& p, const float* mn, const float* mx) {
            float s = 0;
            for (int k = 0; k < 3; ++k) { const float v = (&p.x)[k]; const float e = v < mn[k] ? mn[k] - v : v > mx[k] ? v - mx[k] : 0; s += e * e; }
            return s;
        };
        for (uint32_t i = 0; i < d.chunk_count; ++i) {
            const auto& ch = d.chunks[i];
            if (ch.category == dsf::kCatMarker) continue;
            if (m.scene.chunkContext(i, groups, true) == -2) continue;
            const float b = std::sqrt(aabb2(bell, ch.aabb_min, ch.aabb_max));
            if (b > 90 && ch.category != dsf::kCatBackground) continue;
            uint64_t own[2] = {0, 0};  // the chunk's own vertex + index bytes (union of ranges) in its LOD1 / LOD0 batches
            uint32_t span[2][2] = {{~0u, 0}, {~0u, 0}};  // lowest and highest byte the chunk touches in that blob
            for (int lod = 0; lod < 2; ++lod) {
                const uint32_t first = lod ? ch.lod1_first_batch : ch.first_batch, count = lod ? ch.lod1_batch_count : ch.batch_count;
                std::vector<std::pair<uint32_t, uint32_t>> ranges;
                for (uint32_t k = first; k < first + count; ++k) {
                    const auto& bt = d.batches[k];
                    ranges.push_back({bt.vertex_offset, bt.vertex_offset + bt.vertex_count * dsf::kVertexStride[bt.vertex_format]});
                    ranges.push_back({bt.index_offset, bt.index_offset + bt.index_count * 2});
                }
                std::sort(ranges.begin(), ranges.end());
                uint32_t a0 = 0, a1 = 0; bool open = false;
                for (const auto& rg : ranges) {
                    span[lod][0] = std::min(span[lod][0], rg.first); span[lod][1] = std::max(span[lod][1], rg.second);
                    if (open && rg.first <= a1) { a1 = std::max(a1, rg.second); continue; }
                    if (open) own[lod] += a1 - a0;
                    a0 = rg.first; a1 = rg.second; open = true;
                }
                if (open) own[lod] += a1 - a0;
            }
            std::printf("church chunk %u %s cat=%u cell=%u cell_lod1=%u cell_lod0=%u lod1_tris=%u tris=%u own_lod1=%llu own_lod0=%llu span_lod1=%u-%u "
                        "aabb=(%.1f %.1f %.1f)-(%.1f %.1f %.1f) bell=%.1f\n",
                        i, d.parts[ch.part].name, unsigned(ch.category), ch.cell, d.cells[ch.cell].blob_size[1], d.cells[ch.cell].blob_size[0],
                        ch.lod1_triangle_count, ch.triangle_count, (unsigned long long)own[1], (unsigned long long)own[0], span[1][0], span[1][1], ch.aabb_min[0],
                        ch.aabb_min[1], ch.aabb_min[2], ch.aabb_max[0], ch.aabb_max[1], ch.aabb_max[2], b);
        }
        for (unsigned i = 0; i < m.coll.part_count; ++i) {
            const auto& cp = m.coll.parts[i];
            const float b = std::sqrt(aabb2(bell, cp.aabb_min, cp.aabb_max));
            if (b > 90) continue;
            std::printf("church collision %s aabb=(%.1f %.1f %.1f)-(%.1f %.1f %.1f) bell=%.1f\n", cp.name, cp.aabb_min[0], cp.aabb_min[1],
                        cp.aabb_min[2], cp.aabb_max[0], cp.aabb_max[1], cp.aabb_max[2], b);
        }
        r.shutdown();
        std::puts("CHURCH survey done");
        return 0;
    }
    // First Bell of Awakening after the gargoyles (flag 3 set before load): climb both tower ladders on
    // the production input path, pull the lever o1202 (ObjAct 11010700), then three bell sounds and a
    // disabled lever. Ladder-foot and landing placements are fixtures.
    // Diagnostic: the far-LOD coverage a cinematic view needs, split by the distance of each visible
    // cell to the bell (the shot's subject) and to the camera.
    static void subjectCoverage(MapSession& m, const VisParams& vp, unsigned cut) {
        namespace pb = ds::gameplay::parish_bell_source;
        const SceneData& d = m.scene.data();
        const Vec3 bell(pb::kBellPosition[0], pb::kBellPosition[1], pb::kBellPosition[2]);
        auto aabb2 = [](const Vec3& p, const float* mn, const float* mx) {
            float s = 0;
            for (int k = 0; k < 3; ++k) { const float v = (&p.x)[k]; const float e = v < mn[k] ? mn[k] - v : v > mx[k] ? v - mx[k] : 0; s += e * e; }
            return s;
        };
        std::vector<float> to_bell(d.cell_count, -1), to_eye(d.cell_count, -1);
        for (uint32_t i = 0; i < d.chunk_count; ++i) {
            const auto& ch = d.chunks[i];
            if (ch.category == dsf::kCatBackground || !(vp.category_mask & (1u << ch.category))) continue;
            if (m.scene.chunkContext(i, vp.draw_groups, vp.use_draw_groups) == -2) continue;
            const float e2 = aabb2(vp.eye, ch.aabb_min, ch.aabb_max);
            if (e2 > vp.draw_distance * vp.draw_distance || !vp.frustum.intersectsAabb(ch.aabb_min, ch.aabb_max)) continue;
            const float b = std::sqrt(aabb2(bell, ch.aabb_min, ch.aabb_max)), e = std::sqrt(e2);
            float& tb = to_bell[ch.cell]; float& te = to_eye[ch.cell];
            tb = tb < 0 ? b : std::min(tb, b); te = te < 0 ? e : std::min(te, e);
        }
        const float radii[] = {20, 40, 60, 80, 120, 200, 1e9f};
        std::printf("subject coverage cut=%u draw=%.1f:", cut, vp.draw_distance);
        for (float r : radii) {
            uint64_t bytes = 0; unsigned cells = 0;
            for (uint32_t c = 0; c < d.cell_count; ++c)
                if (to_bell[c] >= 0 && to_bell[c] <= r) { bytes += d.cells[c].blob_size[1] ? d.cells[c].blob_size[1] : d.cells[c].blob_size[0]; ++cells; }
            std::printf(" bell<=%.0f %u cells %.2f MiB;", r < 1e8f ? r : -1.0f, cells, bytes / 1048576.0);
        }
        uint64_t near_eye = 0;
        for (uint32_t c = 0; c < d.cell_count; ++c)
            if (to_eye[c] >= 0 && to_eye[c] <= 45) near_eye += d.cells[c].blob_size[1] ? d.cells[c].blob_size[1] : d.cells[c].blob_size[0];
        std::printf(" eye<=45 %.2f MiB\n", near_eye / 1048576.0);
    }
    static int bell(GameRuntime& r, PersistentSession& persistent) {
        namespace pb = ds::gameplay::parish_bell_source;
        auto& m = r.map_; auto& p = persistent.progression;
        r.use_groups = true;  // as the console session sets it (runtime_session_setup.cpp): the cut's source groups apply
        unsigned tick = 0;
        const auto frame = [&](uint32_t down, s16 dy) {
            runtime_hid_host::down = down; runtime_hid_host::held = down; runtime_hid_host::up = 0;
            runtime_hid_host::circle = {}; runtime_hid_host::circle.dy = dy;
            runtime_hid_host::advance(1.0 / 30); r.frame = ++tick; GameRuntime::Frame f;
            REQUIRE(r.pollInput(f)); REQUIRE(r.updatePlayer(f)); r.prepareView(f); r.updateCombat(f);
        };
        const auto place = [&](Vec3 feet, float yaw) {
            r.player.setStart(feet, yaw, &r.gameplayCollision());
            for (unsigned i = 0; i < 60; ++i) r.player.update({}, 0, 1.f / 60, &r.gameplayCollision());
            REQUIRE(r.player.grounded());
        };
        // Facing f in the runtime's forward convention (-sin yaw, -cos yaw).
        const auto yawOf = [](Vec3 f) { return std::atan2(-f.x, -f.z); };
        const auto climb = [&](uint32_t ladder) {
            const auto& l = m.ladders.ladder(ladder);
            place(l.foot - l.facing * .55f + Vec3(0, .3f, 0), yawOf(l.facing));
            frame(0, 0);
            std::printf("ladder %u foot=(%.3f %.3f %.3f) hint=%d\n", ladder, l.foot.x, l.foot.y, l.foot.z, m.actors.ladder_hint);
            REQUIRE(m.actors.ladder_hint == int(ladder));
            frame(KEY_A, 0);
            REQUIRE(r.player.state() == CharacterState::Climbing);
            unsigned frames = 0;
            for (; frames < 1800 && r.player.state() == CharacterState::Climbing; ++frames) frame(0, 150);
            for (unsigned i = 0; i < 30; ++i) frame(0, 0);
            std::printf("ladder %u climbed frames=%u feet=(%.3f %.3f %.3f) top=%.3f grounded=%u\n", ladder, frames,
                        r.player.position().x, r.player.position().y, r.player.position().z, l.top, unsigned(r.player.grounded()));
            REQUIRE(r.player.grounded() && std::fabs(r.player.position().y - l.top) < .6f);
        };
        int lower = -1, upper = -1;
        for (uint32_t i = 0; i < m.ladders.count(); ++i) {
            const auto* s = WorldObjectPolicy::ladder(1001, m.ladders.ladder(i).foot);
            if (s && s->entity == 1011146) lower = int(i);
            if (s && s->entity == 1011150) upper = int(i);
        }
        REQUIRE(lower >= 0 && upper >= 0);
        REQUIRE(!m.world.partEnabled(m.gargoyle_barriers.part(gs::kExitFog)));
        climb(uint32_t(lower));
        climb(uint32_t(upper));

        // Lever: not offered from behind, offered at the ObjAct point facing the lever.
        const Vec3 stand(pb::kStand[0], pb::kStand[1], pb::kStand[2]), facing(pb::kFacing[0], pb::kFacing[1], pb::kFacing[2]);
        place(stand + Vec3(0, .6f, 0), yawOf(facing * -1.f));
        frame(0, 0);
        REQUIRE(!m.parish_bell.hint);
        place(stand + Vec3(0, .6f, 0), yawOf(facing));
        frame(0, 0);
        std::printf("lever stand feet=(%.3f %.3f %.3f) hint=%u rung=%u\n", r.player.position().x, r.player.position().y,
                    r.player.position().z, unsigned(m.parish_bell.hint), unsigned(p.flag(pb::kRung)));
        REQUIRE(m.parish_bell.hint && !p.flag(pb::kRung));
        runtime_host::allow_cinematic_frames = true; // beginCrowScene's fade frame and preload, CPU only
        // Without its cinematic (beginCrowScene refuses outside game mode) the pull falls back to the
        // ObjAct player clip 8000; the flag and the three sounds are the same.
        frame(KEY_A, 0);
        REQUIRE(p.flag(pb::kRung) && m.parish_bell.cutscene_pending);
        r.game_mode = false; r.map_module_.get().afterFrame(r); r.game_mode = true;
        std::printf("fallback clip=%u state=%u rung=%u sounds_left=%u crow=%u\n", unsigned(r.player.actionClipId()),
                    unsigned(r.player.state()), unsigned(p.flag(pb::kRung)), unsigned(m.parish_bell.sounds_left),
                    unsigned(m.crow_transfer.active()));
        REQUIRE(!m.parish_bell.cutscene_pending && !m.crow_transfer.active() && r.player.actionClipId() == pb::kPlayerClip);
        // EMEVD 11015170: the first sound at once, then two after 0.5-2.0 s each (<= 4 s in all).
        unsigned frames = 0;
        for (; frames < 150 && m.parish_bell.sounds_left; ++frames) frame(0, 0);
        std::printf("fallback bell sounds done frames=%u (%.2f s)\n", frames, frames / 30.0);
        REQUIRE(!m.parish_bell.sounds_left && frames >= 15 && frames <= 121);
        for (unsigned i = 0; i < 150; ++i) frame(0, 0);
        REQUIRE(r.player.state() != CharacterState::Acting);

        // Cutscene 100100 (same lever, flag cleared again for the test).
        REQUIRE(p.setFlag(pb::kRung, false));
        place(stand + Vec3(0, .6f, 0), yawOf(facing));
        frame(0, 0); REQUIRE(m.parish_bell.hint);
        frame(KEY_A, 0);
        const Vec3 before = r.player.position(); const float yaw_before = r.player.yaw();
        r.map_module_.get().afterFrame(r);
        std::printf("cutscene scene=%u cut=%u duration=%.3f pose_bytes=%zu bell_bones=%u clip=%u sounds_left=%u\n",
                    unsigned(m.crow_transfer.scene()), unsigned(m.crow_transfer.cut()), m.crow_transfer.duration(),
                    m.crow_transfer.residentBytes(), unsigned(m.bell_cinematic_data.bone_count),
                    unsigned(r.player.actionClipId()), unsigned(m.parish_bell.sounds_left));
        REQUIRE(m.crow_transfer.active() && m.crow_transfer.scene() == pb::kCutscene && m.crow_transfer.cut() == pb::kCutsceneCuts[0]);
        REQUIRE(m.bell_cinematic_data.bone_count > 0 && r.player.actionClipId() != pb::kPlayerClip);
        // The main loop's cinematic branch: CrowTransfer, the module's cinematic hook, then the view.
        unsigned cuts = 1, sounds_done = 0; uint32_t last = m.crow_transfer.cut(); bool finished = false;
        frames = 0;
        // Per cut: the view range (owner 2026-12-09: cinematic wide shots past the fog wall) and the
        // streamed geometry at the cut's first frame, its last frame and its peak.
        struct CutRange {
            float clear = -1, fog_far = 0, draw = 0, zfar = 0; uint32_t first = 0, last = 0, peak = 0, lod1 = 0; unsigned frames = 0;
            uint32_t visible[2] = {0, 0}, resident[2] = {0, 0}; uint64_t coverage = 0;  // first and last frame
            unsigned island = 0, island_resident[2] = {0, 0}, draws_min = ~0u, outside = 0, tower = 0, spanning = 0;
            unsigned video = 0, video_drawn = 0, video_draws_nonzero = 0, video_streamed = 0;  // pre-rendered frames
        } ranges[3];
        // The pre-rendered pack of cuts 30 and 35 (maps/<burg>/cinematics/s100100.dsv), when the bundle has it.
        const bool video = r.video_ != nullptr;
        std::printf("cinematic video pack=%u images=%u\n", unsigned(video), video ? unsigned(r.video_->imageCount()) : 0u);
        const uint32_t video_draws_before = video_host::draws;
        unsigned video_held = 0, video_blank = 0, video_skipped = 0;
        // The host session never allocates the world draw list; the island filter is checked on one here.
        const bool own_draw_list = !m.dl.capacity;
        if (own_draw_list) REQUIRE(Scene::allocDrawList(&m.dl, m.scene.data().batch_count));
        // The host preload is a stub: give the scene the REMO geometry budget Azahar logged for it.
        const uint32_t host_budget = m.scfg.geometry_budget; m.scfg.geometry_budget = 6094u << 10;
        while (frames < 700) {
            runtime_hid_host::down = runtime_hid_host::held = runtime_hid_host::up = 0; runtime_hid_host::circle = {};
            runtime_hid_host::advance(1.0 / 30); r.frame = ++tick; GameRuntime::Frame f;
            REQUIRE(r.pollInput(f));
            m.crow_transfer.update(f.dt, m.cameras, &m.audio);
            if (!m.crow_transfer.active()) { finished = m.crow_transfer.state() == CrowTransfer::State::Finished; r.finishCrowTransfer(); break; }
            r.map_module_.get().cinematicFrame(r, f.dt);
            r.updateCinematicVideo();
            const uint64_t loads_before = m.sstats.loaded_blobs[0] + m.sstats.loaded_blobs[1];
            r.prepareView(f);
            if (r.cinematicVideoFrame()) r.drawCinematicVideo();  // renderEye, in place of the world
            if (r.video_) { video_held = r.video_->heldFrames(); video_blank = r.video_->blankFrames(); video_skipped = r.video_->skippedImages(); }
            ++frames;
            if (const unsigned ci = m.crow_transfer.cutIndex(); ci < 3) {
                auto& c = ranges[ci]; const auto& rs = r.renderer.settings();
                const unsigned at = c.frames ? 1 : 0;
                c.visible[at] = m.sstats.visible_cells; c.resident[at] = m.sstats.resident_visible_cells;
                c.coverage = std::max(c.coverage, m.sstats.visible_coverage_bytes);
                // Island cuts: every drawn chunk is an island chunk, the tower column is among them, no
                // map-spanning mesh is (the church and terrain pieces would float in the fog as shards),
                // and the island's cells stay resident.
                if (r.cinematicVideoFrame()) {
                    ++c.video; c.video_drawn += r.video_slot_ >= 0; c.video_draws_nonzero += m.dl.count != 0;
                    c.video_streamed += m.sstats.loaded_blobs[0] + m.sstats.loaded_blobs[1] != loads_before;
                }
                c.island = r.island_.count; c.island_resident[at] = 0;
                for (unsigned k = 0; k < r.island_.count; ++k)
                    c.island_resident[at] += m.scene.blobLoaded(r.island_.cells[k], 0) || m.scene.blobLoaded(r.island_.cells[k], 1);
                if (r.island_.count) {
                    c.draws_min = std::min(c.draws_min, m.dl.count);

                    for (uint32_t k = 0; k < m.dl.count; ++k) {
                        const uint32_t chunk = m.dl.items[k].chunk; bool in = false;
                        for (unsigned j = 0; j < r.island_.chunk_count; ++j) in |= r.island_.chunks[j] == chunk;
                        c.outside += !in;
                    }
                    for (unsigned j = 0; j < r.island_.chunk_count; ++j) {
                        const auto& ch = m.scene.data().chunks[r.island_.chunks[j]];
                        const char* name = m.scene.data().parts[ch.part].name;
                        c.tower += !std::strcmp(name, "m3500B1");
                        c.spanning += !std::strcmp(name, "m2390B1") || !std::strcmp(name, "m2510B1");
                    }
                }
                if (!c.frames++) c.first = m.scene.geometryBytes();
                c.clear = rs.fog_wall_clear; c.fog_far = rs.fog_far; c.draw = f.vp.draw_distance; c.zfar = rs.zfar;
                c.last = m.scene.geometryBytes(); c.peak = std::max(c.peak, c.last); c.lod1 = m.sstats.loaded_blobs[1];
                REQUIRE(c.last <= m.scfg.geometry_budget);
                if (ci && c.frames == 100) subjectCoverage(m, f.vp, unsigned(pb::kCutsceneCuts[ci]));

                if (c.frames % 5 == 1)
                    std::printf("coverage frame=%u cut=%u need=%llu resident_cells=%u visible_cells=%u geometry=%u eye=(%.2f %.2f %.2f) fov=%.1f\n", frames,
                                unsigned(pb::kCutsceneCuts[ci]), (unsigned long long)m.sstats.visible_coverage_bytes,
                                m.sstats.resident_visible_cells, m.sstats.visible_cells, m.scene.geometryBytes(),
                                f.eye.x, f.eye.y, f.eye.z, f.view_fov);
            }
            if (m.crow_transfer.cut() != last) { last = m.crow_transfer.cut(); ++cuts; }
            if (!sounds_done && !m.parish_bell.sounds_left) sounds_done = frames;
        }
        const Vec3 d = r.player.position() - before;
        std::printf("cutscene done frames=%u (%.2f s) cuts=%u sounds_done=%u finished=%u moved=%.6f bell_bones=%u\n",
                    frames, frames / 30.0, cuts, sounds_done, unsigned(finished), std::sqrt(dot(d, d)),
                    unsigned(m.bell_cinematic_data.bone_count));
        REQUIRE(finished && cuts == 3 && frames >= 525 && frames <= 535 && sounds_done >= 15 && sounds_done <= 121);
        for (unsigned i = 0; i < 3; ++i)
            std::printf("cut=%u frames=%u clear=%.1f opaque=%.1f draw=%.1f zfar=%.1f geometry first=%u last=%u peak=%u budget=%u "
                        "lod1_blobs=%u visible_cells first=%u/%u last=%u/%u coverage_max=%llu island=%u resident first=%u last=%u draws_min=%u outside=%u "
                        "tower_chunk_frames=%u spanning_chunk_frames=%u video_frames=%u video_drawn=%u video_world_draws=%u video_streamed=%u\n",
                        unsigned(pb::kCutsceneCuts[i]), ranges[i].frames, ranges[i].clear, ranges[i].fog_far, ranges[i].draw, ranges[i].zfar,
                        ranges[i].first, ranges[i].last, ranges[i].peak, 6094u << 10, ranges[i].lod1,
                        ranges[i].resident[0], ranges[i].visible[0], ranges[i].resident[1], ranges[i].visible[1],
                        (unsigned long long)ranges[i].coverage, ranges[i].island, ranges[i].island_resident[0], ranges[i].island_resident[1],
                        ranges[i].island ? ranges[i].draws_min : 0u, ranges[i].outside, ranges[i].tower, ranges[i].spanning,
                        ranges[i].video, ranges[i].video_drawn, ranges[i].video_draws_nonzero, ranges[i].video_streamed);
        m.scfg.geometry_budget = host_budget;
        if (own_draw_list) Scene::freeDrawList(&m.dl);
        // Cut 20 films the lever up close: the gameplay wall, no island. Cuts 30 and 35: the wall behind
        // the island around the farthest actor (the bell tower), owner 2026-12-09 "tower in fog".
        REQUIRE(ranges[0].clear == 0 && ranges[0].fog_far == m.rset.fog_far && ranges[0].draw == r.cfg.draw_distance && !ranges[0].island);
        REQUIRE(!ranges[0].video);
        if (video) {
            // Owner 2026-12-09 "pre-render in our engine": cuts 30 and 35 show the pack's frames, every frame
            // an image read during the cut before (prebuffer) or the cut itself; no world is drawn or
            // streamed, and the view keeps the gameplay range (no island, no moved wall).
            std::printf("video draws=%u held=%u blank=%u skipped=%u\n", video_host::draws - video_draws_before,
                        video_held, video_blank, video_skipped);
            // The host reader is synchronous: every frame shows its own image.
            REQUIRE(!video_held && !video_blank && !video_skipped);
            for (unsigned i = 1; i < 3; ++i)
                REQUIRE(ranges[i].video == ranges[i].frames && ranges[i].video_drawn == ranges[i].frames &&
                        ranges[i].video_draws_nonzero == 0 && ranges[i].video_streamed == 0 && !ranges[i].island &&
                        ranges[i].clear == 0 && ranges[i].fog_far == m.rset.fog_far);
            REQUIRE(video_host::draws - video_draws_before == ranges[1].frames + ranges[2].frames);
        } else {
            REQUIRE(ranges[2].draw > ranges[2].fog_far && ranges[2].draw <= 480 && ranges[1].fog_far > ranges[1].clear);
            REQUIRE(ranges[1].clear > 85 && ranges[1].clear < 100 && ranges[2].clear > 300 && ranges[2].clear < 320);
            // Cut 30 may open with one island cell still loading: the cut-20 view fills the budget, and the
            // island prefetch ranks below it (here a 1.6 KiB cell of 36 triangles); cut 35 opens complete.
            for (unsigned i = 1; i < 3; ++i)
                REQUIRE(ranges[i].island >= 1 && ranges[i].island <= 4 && ranges[i].island_resident[0] + (i == 1 ? 1u : 0u) >= ranges[i].island &&
                        ranges[i].island_resident[1] == ranges[i].island && ranges[i].draws_min > 0 && ranges[i].outside == 0 &&
                        ranges[i].tower > 0 && ranges[i].spanning == 0);
        }
        // The whole far view would need 2-4x the console REMO budget (cut 35: 24.7 MiB); the island is filmed instead.
        std::printf("far shot fit: cut 30 coverage %.2f MiB, cut 35 coverage %.2f MiB, budget %.2f MiB; cut 35 resident cells %u/%u at its "
                    "first frame, %u/%u at its last\n", ranges[1].coverage / 1048576.0, ranges[2].coverage / 1048576.0,
                    (6094u << 10) / 1048576.0, ranges[2].resident[0], ranges[2].visible[0], ranges[2].resident[1], ranges[2].visible[1]);
        REQUIRE(m.crow_transfer.state() == CrowTransfer::State::Idle && !m.bell_cinematic_data.bone_count);
        REQUIRE(dot(d, d) < 1e-8f && r.player.yaw() == yaw_before && p.flag(pb::kRung));
        for (unsigned i = 0; i < 30; ++i) frame(0, 0);
        // Gameplay range again after the scene (in the game already in preloadMap, a host stub here).
        REQUIRE(r.renderer.settings().fog_wall_clear == 0 && r.renderer.settings().fog_far == m.rset.fog_far &&
                r.renderer.settings().zfar == m.rset.zfar && r.island_.count == 0);
        REQUIRE(!r.video_ && video_host::created == video_host::destroyed);  // closed with the scene
        // The event flag disables the ObjAct: no prompt and no second pull.
        place(stand + Vec3(0, .6f, 0), yawOf(facing));
        frame(0, 0); REQUIRE(!m.parish_bell.hint);
        frame(KEY_A, 0);
        REQUIRE(r.player.actionClipId() != pb::kPlayerClip && !m.parish_bell.sounds_left && !m.parish_bell.cutscene_pending);
        r.shutdown();
        std::puts("PARISH_BELL runtime PASS");
        return 0;
    }
public:
    static int run(const char* assets, const char* mode) {
        ds::app::GameApp app; PersistentSession persistent;
        auto owner = std::make_unique<GameRuntime>(app, persistent); auto& r = *owner; auto& m = r.map_; auto& c = app.config();
        REQUIRE(std::strlen(assets) < sizeof(c.data_root));
        std::strcpy(c.data_root, assets); std::strcpy(c.map, "m10_01_00_00");
        c.async = c.sound = c.ui = c.title_screen = c.anim_lod = false; c.game = true; c.original_ai = true;
        auto& p = persistent.progression; p.newGame(7);
        REQUIRE(p.initializeKnightEquipment()); REQUIRE(p.enterMap(world_maps::Burg));
        const bool after = !std::strcmp(mode, "tower") || !std::strcmp(mode, "bell") || !std::strcmp(mode, "church");
        if (after) REQUIRE(p.setFlag(gs::kDefeated));
        m.lifecycle_.begin(); std::strcpy(m.map_id_, c.map);
        REQUIRE(r.loadScene()); r.initializeActors(); REQUIRE(r.initializePlayer());
        auto& A = m.actors;
        if (!std::strcmp(mode, "taurus-side")) return taurusSide(r);
        if (!std::strcmp(mode, "tower")) return tower(r);
        if (!std::strcmp(mode, "church")) return church(r);
        if (!std::strcmp(mode, "bell")) return bell(r, persistent);
        REQUIRE(A.gargoyle_model >= 0 && A.gargoyles[0].bound && A.gargoyles[1].bound && A.gargoyle_statue.active());
        REQUIRE(m.gargoyle_barriers.count() == 2);
        const int entry = m.gargoyle_barriers.part(gs::kEntryFog), exit = m.gargoyle_barriers.part(gs::kExitFog);
        REQUIRE(entry >= 0 && exit >= 0 && m.world.partEnabled(entry) && m.world.partEnabled(exit));
        // EMEVD 11010000 before the swap: statue on the tower, 1010800 disabled, 1010801 perched (7000).
        REQUIRE(A.world.visible(A.gargoyle_statue.handle()) && !A.world.visible(A.gargoyles[0].boss.handle()));
        REQUIRE(A.world.visible(A.gargoyles[1].boss.handle()) && A.gargoyles[1].boss.clipState().anim_id == gs::kStandbyClip);
        REQUIRE(A.gargoyles[1].controller.hp() == gs::kSecondStartHp && A.gargoyles[1].controller.maxHp() == gs::kHp);

        unsigned tick = 0;
        const auto frame = [&](uint32_t down, float dt) {
            runtime_hid_host::down = runtime_hid_host::held = down; runtime_hid_host::up = 0; runtime_hid_host::circle = {};
            runtime_hid_host::advance(dt); r.frame = ++tick; GameRuntime::Frame f;
            REQUIRE(r.pollInput(f)); REQUIRE(r.updatePlayer(f)); r.prepareView(f); r.updateCombat(f);
        };
        const auto place = [&](Vec3 feet, float yaw) {
            r.player.setStart(feet, yaw, &r.gameplayCollision());
            for (unsigned i = 0; i < 120; ++i) r.player.update({}, 0, 1.f / 60, &r.gameplayCollision());
            REQUIRE(r.player.grounded());
        };
        // Fog walk: the source anchor box 1012998 facing the wall (forward is -z at yaw 0). "near"
        // starts at the region's wall side, where the capsule already touches the doorway sill.
        const bool near = !std::strcmp(mode, "near");
        place(Vec3(17.34f, 47.9f, near ? -73.85f : -72.9f), 0.f);
        frame(0, 1.f / 60);
        std::printf("fog anchor feet=(%.4f %.4f %.4f) hint=%u\n", r.player.position().x, r.player.position().y,
                    r.player.position().z, unsigned(A.taurus_fog_hint));
        REQUIRE(A.taurus_fog_hint);
        frame(KEY_A, 1.f / 60);
        std::printf("fog passage active=%u clip=%u walked=%u\n", unsigned(m.player_passage.active()),
                    unsigned(r.player.actionClipId()), unsigned(p.flag(gs::kFogWalked)));
        if (!m.player_passage.active()) preflightReport(r, gs::kEntry);
        REQUIRE(m.player_passage.active() && r.player.actionClipId() == 7410 && p.flag(gs::kFogWalked));
        for (unsigned i = 0; i < 240 && (m.player_passage.active() || r.player.actionClipId() == 7410); ++i) frame(0, 1.f / 60);
        const Vec3 through = r.player.position();
        std::printf("fog passage end feet=(%.4f %.4f %.4f) battle=%u\n", through.x, through.y, through.z,
                    unsigned(p.flag(gs::kBattle)));
        REQUIRE(!m.player_passage.active() && through.z < -74.8f && r.player.grounded());
        REQUIRE(p.flag(gs::kBattle) && !p.flag(gs::kSwap));
        if (near) { r.shutdown(); std::puts("BELL_GARGOYLES near-sill walk PASS"); return 0; }

        // Swap (11010000) in 1012999, then the first AI (11015392) in the arena 1012990.
        place(Vec3(11.f, 49.5f, -96.f), 0.f);
        frame(0, 1.f / 60);
        REQUIRE(p.flag(gs::kSwap) && !A.world.visible(A.gargoyle_statue.handle()) && A.world.visible(A.gargoyles[0].boss.handle()));
        REQUIRE(A.gargoyle_encounter.firstAi() && A.gargoyle_encounter.bar(0) && !A.gargoyle_encounter.bar(1));
        for (unsigned i = 0; i < 900 && r.player.health() > 0; ++i) frame(0, 1.f / 30);
        auto& first = A.gargoyles[0];
        auto& second = A.gargoyles[1];
        std::printf("first AI decisions=%u If=%u state=%s clip=%u feet=(%.3f %.3f %.3f) player_hp=%.1f error=%s\n",
                    first.ai.decisions(), first.ai.ifCalls(), asylumDemonStateName(first.controller.state()),
                    unsigned(first.boss.clipState().anim_id), first.boss.feet().x, first.boss.feet().y, first.boss.feet().z,
                    r.player.health(), first.ai.error() ? first.ai.error() : "none");
        REQUIRE(first.ai.decisions() > 0 && !first.ai.error());
        REQUIRE(second.controller.state() == AsylumDemonState::Standby);

        // HP ratio <= 0.6 (fixture damage): 1010801 joins with 7001 and lands on the roof.
        r.player.heal(r.player.maxHealth());
        REQUIRE(!applyPlayerDamageToAsylumDemon(first.controller, first.boss, gs::kHp * .45f));
        bool landed = false;
        for (unsigned i = 0; i < 400 && !landed; ++i) { frame(0, 1.f / 30); landed = A.gargoyle_encounter.bar(1); }
        const Vec3 land = second.boss.feet();
        std::printf("second joined landed=%u feet=(%.4f %.4f %.4f) source=(%.4f %.4f %.4f) state=%s\n", unsigned(landed),
                    land.x, land.y, land.z, gs::kSecondLanding[0], gs::kSecondLanding[1], gs::kSecondLanding[2],
                    asylumDemonStateName(second.controller.state()));
        REQUIRE(landed && length(land - Vec3(gs::kSecondLanding[0], gs::kSecondLanding[1], gs::kSecondLanding[2])) < .5f);
        for (unsigned i = 0; i < 300; ++i) { r.player.heal(r.player.maxHealth()); frame(0, 1.f / 30); }
        std::printf("second AI decisions=%u state=%s hp=%.0f error=%s\n", second.ai.decisions(),
                    asylumDemonStateName(second.controller.state()), second.controller.hp(),
                    second.ai.error() ? second.ai.error() : "none");
        REQUIRE(second.ai.decisions() > 0 && !second.ai.error());

        // Both deaths (fixture damage) -> 11010001: flag 3, KillBoss souls, both walls off.
        const uint32_t souls = p.souls();
        REQUIRE(applyPlayerDamageToAsylumDemon(first.controller, first.boss, first.controller.hp()));
        REQUIRE(!p.flag(gs::kDefeated));
        for (unsigned i = 0; i < 200; ++i) { r.player.heal(r.player.maxHealth()); frame(0, 1.f / 30); }
        REQUIRE(first.dead && !p.flag(gs::kDefeated));
        REQUIRE(applyPlayerDamageToAsylumDemon(second.controller, second.boss, second.controller.hp()));
        for (unsigned i = 0; i < 200 && !p.flag(gs::kDefeated); ++i) { r.player.heal(r.player.maxHealth()); frame(0, 1.f / 30); }
        std::printf("victory flag3=%u souls=%u (+%u) entry_wall=%u exit_wall=%u\n", unsigned(p.flag(gs::kDefeated)),
                    unsigned(p.souls()), unsigned(p.souls() - souls), unsigned(m.world.partEnabled(entry)),
                    unsigned(m.world.partEnabled(exit)));
        REQUIRE(p.flag(gs::kDefeated) && p.souls() == souls + gs::kSouls);
        REQUIRE(!m.world.partEnabled(entry) && !m.world.partEnabled(exit));
        frame(0, 1.f / 30);
        REQUIRE(p.souls() == souls + gs::kSouls);
        r.shutdown();
        std::puts("BELL_GARGOYLES runtime PASS");
        return 0;
    }
};
} // namespace ds::runtime
int main(int argc, char** argv) {
    if (argc != 2 && argc != 3) return 2;
    setvbuf(stdout, nullptr, _IOLBF, 0);
    return ds::runtime::RuntimeInputHarness::run(argv[1], argc == 3 ? argv[2] : "fight");
}
