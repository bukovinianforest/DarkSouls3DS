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
#include "gameplay/progression/actor_residency_tables.h"
#include "runtime/actor_integration.h"
#include "runtime/encounter_flames.h"
#include "runtime/gargoyle_integration.h"
#include "runtime/segmented_key_owner.h"
#include "gameplay/cutscene/cinematic_video.h"
#include "cinematic_video_player_host.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>
using namespace ds;
using namespace ds::gameplay;
namespace gs = ds::gameplay::bell_gargoyle_source;
static const float kGargoyleHp = sourceNpcVariant(gs::kFirst)->hp;
#define REQUIRE(x) do { if (!(x)) { std::fprintf(stderr, "%s:%d REQUIRE %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)
namespace runtime_host { extern bool allow_cinematic_frames; extern uint32_t music_sound, music_opens; }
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
            const Vec3 above(0, s.step_height + .04f, 0), lead = fwd * s.radius; const float reach = s.step_height + s.step_down + .08f;
            const bool centre = view.groundSupport(next + above, reach, s.radius, &g) && g.normal.y >= .65f;
            const bool leading = view.groundSupport(next + lead + above, reach, s.radius, &e) && e.normal.y >= .65f;
            const bool ground = centre || leading;
            if (leading && (!centre || e.point.y > g.point.y)) g = e;
            if (ground) next.y = g.point.y;
            const float support_y = next.y;
            const Vec3 before = next, held(next.x, prev.y, next.z); view.resolveCapsule(&next, s.radius, s.height);
            if (support_y < prev.y - 1e-3f && length(Vec3(next.x - held.x, 0, next.z - held.z)) > .01f) {  // stays up on the ledge
                Vec3 clear = held; if (view.resolveCapsule(&clear, s.radius, s.height) == 0) next = held;
            }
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
            if (!ground2) { SurfaceHit low; ground2 = view.groundSupport(next + Vec3(0, .04f, 0), s.step_down + .08f, s.radius, &low) &&
                low.normal.y >= .65f && next.y - low.point.y <= s.step_down + .01f; if (ground2) g2 = low; }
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
    // Task 10 size gate (diagnostic): resident bytes of clip 8000 on c5350 and of c5352, from the files
    // as the Burg loaders store them. c5350 (ambush owner): compact keys per distinct clip with an
    // AmbushKeyBlock prefix, the first 512 KiB of them on the normal heap, the rest linear; the core
    // (everything but keys and mesh) stays on the normal heap; the mesh is uploaded to linear memory.
    // c5352 (plain loadCharacter): the whole file minus its mesh on the normal heap, the mesh linear,
    // its texture shared with c5350. DS_T10_OLD_C5350 names a c5350.dsa without clip 8000 to compare.
    struct DsaSizes { uint64_t keys_raw = 0, keys_compact = 0, core = 0, mesh = 0, textures = 0, file = 0; int clips = 0; };
    static DsaSizes dsaSizes(const char* path, uint32_t clip, uint64_t* clip_compact, bool* clip_normal) {
        DsaSizes s; CharacterData c;
        REQUIRE(loadCharacter(path, &c) == LoadError::None);
        const uint32_t tracks = c.info->track_count;
        size_t remaining = 512u << 10;
        for (uint32_t i = 0; i < c.anim_count; ++i) {
            bool shared = false;
            for (uint32_t j = 0; j < i; ++j)
                shared |= c.anims[j].key_offset == c.anims[i].key_offset && c.anims[j].frame_count == c.anims[i].frame_count;
            if (shared) continue;
            const uint64_t raw = uint64_t(c.anims[i].frame_count) * tracks * sizeof(dsf::AnimKey);
            const uint64_t stored = compactClipKeyBytes(c, i) + sizeof(AmbushKeyBlock);
            const bool normal = stored <= remaining;
            if (normal) remaining -= stored;
            s.keys_raw += raw; s.keys_compact += stored;
            if (c.anims[i].id == clip) { *clip_compact = stored; *clip_normal = normal; }
        }
        s.file = c.size; s.mesh = c.vdat_size; s.clips = int(c.anim_count);
        s.core = c.size - uint64_t(c.key_count) * sizeof(dsf::AnimKey) - c.vdat_size;
        for (uint32_t t = 0; t < c.texture_count; ++t) s.textures += c.textures[t].gpu_bytes;
        freeCharacter(&c);
        return s;
    }
    static int tailSizes(GameRuntime& r) {
        auto& A = r.map_.actors;
        char path[400];
        std::snprintf(path, sizeof(path), "%s/chars/c5350/c5350.dsa", r.map_.map_dir);
        uint64_t c8000 = 0; bool c8000_normal = false;
        const DsaSizes now = dsaSizes(path, gs::kCutClip, &c8000, &c8000_normal);
        std::printf("tail sizes c5350 file=%llu clips=%d keys raw=%llu compact+prefix=%llu core=%llu mesh=%llu textures=%llu\n",
                    (unsigned long long)now.file, now.clips, (unsigned long long)now.keys_raw, (unsigned long long)now.keys_compact,
                    (unsigned long long)now.core, (unsigned long long)now.mesh, (unsigned long long)now.textures);
        std::printf("tail sizes clip8000 resident keys=%llu placement=%s (by the 512 KiB normal budget in clip order)\n",
                    (unsigned long long)c8000, c8000_normal ? "normal" : "linear");
        // The loaded model: where its clip 8000 block actually went.
        for (int i = 0; i < A.model_count; ++i) {
            if (std::strcmp(A.models[i].name, "c5350")) continue;
            const auto& d = A.models[i].data; const int k = animationIndex(d, gs::kCutClip);
            REQUIRE(k >= 0 && d.clip_keys && d.clip_keys[k]);
            const auto* block = reinterpret_cast<const AmbushKeyBlock*>(d.clip_keys[k]) - 1;
            std::printf("tail sizes loaded c5350 clip8000 index=%d compact=%u block=%s\n", k,
                        unsigned(d.compact_clips && d.compact_clips[k].slots), block->linear ? "linear" : "normal");
        }
        for (int i = 0; i < A.model_count; ++i) {
            if (std::strcmp(A.models[i].name, "c5350")) continue;
            const auto& d = A.models[i].data;
            for (uint32_t k = 0; k < d.instance_count; ++k)
                std::printf("tail sizes c5350 instance entity=%d reserved=%08lx\n", d.instances[k].entity_id, (unsigned long)d.instances[k].reserved);
            for (uint32_t k = 0; k < d.batch_count; ++k)
                std::printf("tail sizes c5350 batch %u material=%u part=%u\n", k, unsigned(d.batches[k].material),
                            unsigned(d.materials[d.batches[k].material].reserved));
        }
        for (int i = 0; i < A.model_count; ++i) {
            if (std::strcmp(A.models[i].name, "c5350")) continue;
            const auto& d = A.models[i].data;
            std::printf("tail sizes c5350 dummies:");
            for (uint32_t k = 0; k < d.dummy_count; ++k) std::printf(" %d", d.dummies[k].ref_id);
            std::printf("\n");
        }
        if (const char* old = std::getenv("DS_T10_OLD_C5350")) {
            uint64_t none = 0; bool unused = false;
            const DsaSizes before = dsaSizes(old, gs::kCutClip, &none, &unused);
            REQUIRE(none == 0);
            std::printf("tail sizes c5350 without 8000: file=%llu clips=%d compact+prefix=%llu core=%llu; delta keys=%lld core=%lld\n",
                        (unsigned long long)before.file, before.clips, (unsigned long long)before.keys_compact,
                        (unsigned long long)before.core, (long long)(now.keys_compact - before.keys_compact),
                        (long long)(now.core - before.core));
        }
        std::snprintf(path, sizeof(path), "%s/chars/c5352/c5352.dsa", r.map_.map_dir);
        uint64_t c8100 = 0; bool c8100_normal = false;
        const DsaSizes tail = dsaSizes(path, gs::kTailClip, &c8100, &c8100_normal);
        std::printf("tail sizes c5352 file=%llu clips=%d keys raw=%llu compact+prefix=%llu core=%llu mesh=%llu textures=%llu (shared)\n",
                    (unsigned long long)tail.file, tail.clips, (unsigned long long)tail.keys_raw, (unsigned long long)tail.keys_compact,
                    (unsigned long long)tail.core, (unsigned long long)tail.mesh, (unsigned long long)tail.textures);
        r.shutdown();
        std::puts("TAIL sizes done");
        return 0;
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
            frame(KEY_B, 0);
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
        frame(KEY_B, 0);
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
        frame(KEY_B, 0);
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
        frame(KEY_B, 0);
        REQUIRE(r.player.actionClipId() != pb::kPlayerClip && !m.parish_bell.sounds_left && !m.parish_bell.cutscene_pending);
        r.shutdown();
        std::puts("PARISH_BELL runtime PASS");
        return 0;
    }
    // Fixture (not source behaviour): gargoyle i stands at `feet` facing `target` and plays `clip` from 0.
    // The Entrance state keeps the FSM from replacing the clip (it acts only when 7001 finishes) and keeps
    // its melee attacks and hurt boxes off, so only the breath touches the player.
    static void forceClip(GameRuntime& r, unsigned i, Vec3 feet, Vec3 target, uint32_t clip) {
        auto& A = r.map_.actors; auto& g = A.gargoyles[i];
        REQUIRE(g.controller.state() == AsylumDemonState::Standby && g.controller.beginEntrance());
        A.world.setVisible(g.boss.handle(), true);
        const Vec3 d = target - feet;
        REQUIRE(g.boss.setPlacement(feet, std::atan2(d.x, d.z)));
        REQUIRE(g.boss.playClip(clip, false, 0));
    }
    // The gargoyles' model sleeps far from the roof (Unit::arena); who is put on the roof at once finds it awake, as
    // after a load there.
    static void wakeRoof(GameRuntime& r) {
        auto& A = r.map_.actors;
        releaseResidencyGpu(&A, &r.renderer); // an upload that waits for its frame holds its unit back
        updateActorResidency(&A, &r.renderer, Vec3(gs::kFirstHome[0], gs::kFirstHome[1], gs::kFirstHome[2]), true);
        releaseResidencyGpu(&A, &r.renderer);
        REQUIRE(residencyAwake(&A, A.gargoyle_model));
    }
    static bool mouth(GameRuntime& r, unsigned i, Vec3* out) {
        auto& A = r.map_.actors; auto& g = A.gargoyles[i]; const auto& cd = A.models[A.gargoyle_model].data;
        const PoseSource pose{&A.anim, g.boss.animation(), nullptr};
        for (unsigned d = 0; d < cd.dummy_count; ++d)
            if (cd.dummies[d].ref_id == 20) return dummyWorldPosition(cd, d, pose, g.boss.worldMatrix(), out);
        return false;
    }
    static Vec3 rotate(const float* q, const float* v) {  // quaternion x, y, z, w
        const Vec3 u(q[0], q[1], q[2]), p(v[0], v[1], v[2]);
        const Vec3 t = cross(u, p) * 2.f;
        return p + t * q[3] + cross(u, t);
    }
    // Task 9 (fire breath in the fight). Placements and forced clips are fixtures; the 30 FPS step only.
    template <class Frame, class Place>
    static int breath(GameRuntime& r, const char* mode, Frame& frame, Place& place) {
        auto& A = r.map_.actors; auto& m = r.map_;
        const float dt = 1.f / 30;
        const Vec3 roof(gs::kFirstHome[0], gs::kFirstHome[1], gs::kFirstHome[2]);
        const auto& w26 = gs::kBreath[1];
        REQUIRE(w26.clip == 3026 && w26.attack.id == 53500);
        wakeRoof(r);
        if (!std::strcmp(mode, "breath_hits_player") || !std::strcmp(mode, "breath_no_hit_outside_window")) {
            const bool outside = !std::strcmp(mode, "breath_no_hit_outside_window");
            // 1010801 on the 1010800 roof home, the player 5 m in front of it.
            place(roof + Vec3(0, .6f, 5), float(M_PI));
            const Vec3 feet = r.player.position();
            forceClip(r, 1, Vec3(roof.x, feet.y, feet.z - 5), feet, 3026);
            auto& g = A.gargoyles[1];
            const float hp0 = r.player.health();
            float first_hit = -1, first_drop = 0, hp = hp0; uint32_t hits = 0, spawned_before = 0;
            for (unsigned i = 0; i < 240; ++i) {
                const float before = r.player.health();
                frame(0, dt);
                const auto clip = g.boss.clipState();
                if (g.breath_hits != hits) {
                    hits = g.breath_hits;
                    std::printf("breath hit %u clip=%u time=%.3f attack=%u hp %.2f -> %.2f\n", unsigned(hits),
                                unsigned(clip.anim_id), clip.time, unsigned(g.breath_attack), before, r.player.health());
                    if (first_hit < 0) { first_hit = clip.time; first_drop = before - r.player.health(); }
                }
                if (outside && clip.time + dt >= w26.start) { spawned_before = uint32_t(g.breath.spawnedTotal()); break; }
                if (clip.anim_id != 3026 || clip.finished) { if (!g.breath.count()) break; }
                hp = r.player.health();
            }
            const Vec3 at = g.boss.feet(); Vec3 mo; const bool mok = mouth(r, 1, &mo);
            std::printf("breath summary hits=%u attack=%u first=%.3f drop=%.3f hp=%.2f->%.2f spawned=%d live=%d gargoyle=(%.3f %.3f %.3f) mouth=%u (%.3f %.3f %.3f) player=(%.3f %.3f %.3f)\n",
                        unsigned(g.breath_hits), unsigned(g.breath_attack), first_hit, first_drop, hp0, hp,
                        g.breath.spawnedTotal(), g.breath.count(), at.x, at.y, at.z, unsigned(mok), mo.x, mo.y, mo.z,
                        feet.x, feet.y, feet.z);
            if (outside) {
                // Clip 3026 before 1.5 s: no bullet, no swing, no hit.
                REQUIRE(spawned_before == 0 && g.breath_hits == 0 && g.breath_swing < 0 && r.player.health() == hp0);
                // ...and the same breath does start at the window (the check above is not vacuous).
                for (unsigned i = 0; i < 6; ++i) frame(0, dt);
                std::printf("breath after start time=%.3f spawned=%d swing=%d\n", g.boss.clipState().time,
                            g.breath.spawnedTotal(), g.breath_swing);
                REQUIRE(g.breath.spawnedTotal() > 0 && g.breath_swing >= 0);
                r.shutdown(); std::puts("breath_no_hit_outside_window PASS"); return 0;
            }
            // AtkParam_Npc 53500 through the source receiving kernel: fire 225 against the player's fire
            // defense (the player stands unguarded).
            const HitInfo expected = sourceNpcHit(ownedAttack(w26.attack, gs::kFirst), Vec3(), kNpcPhysicalScale, &r.player.combatSettings());
            std::printf("breath expected damage=%.3f\n", expected.damage);
            REQUIRE(g.breath_hits >= 1 && g.breath_hits <= 2);
            REQUIRE(g.breath_attack == 53500 && first_hit >= w26.start);
            REQUIRE(expected.damage > 0 && std::fabs(first_drop - expected.damage) < 1e-3f);
            r.shutdown(); std::puts("breath_hits_player PASS"); return 0;
        }
        if (!std::strcmp(mode, "breath_breaks_props")) {
            REQUIRE(A.breakables && m.breakables.on);
            // The prop nearest the roof that atkObj 100 breaks (defense < 100).
            const auto& t = m.breakables.table; int pick = -1; float best = 1e30f; Vec3 centre;
            for (uint32_t k = 0; k < t.record_count; ++k) {
                const auto& rec = t.records[k];
                if (rec.defense >= 100 || A.breakables->broken(k)) continue;
                const Vec3 c = Vec3(rec.position[0], rec.position[1], rec.position[2]) + rotate(rec.rotation, rec.box_center);
                const float d = length(c - roof);
                if (d < best) { best = d; pick = int(k); centre = c; }
            }
            REQUIRE(pick >= 0);
            std::printf("breath prop index=%d entity=%ld defense=%u centre=(%.3f %.3f %.3f) roof_distance=%.1f\n", pick,
                        long(t.records[pick].entity_id), unsigned(t.records[pick].defense), centre.x, centre.y, centre.z, best);
            place(roof + Vec3(0, .6f, 5), float(M_PI));
            // The gargoyle 6 m from the prop; at 1.4 s (no bullet yet) it is moved so that dummy 20 sits
            // 3 m before the prop on the 3026 bullet line.
            const Vec3 start = centre + Vec3(0, 0, -6);
            forceClip(r, 1, start - Vec3(0, 3, 0), centre, 3026);
            auto& g = A.gargoyles[1];
            while (g.boss.clipState().time + dt < 1.4f) frame(0, dt);
            Vec3 mo; REQUIRE(mouth(r, 1, &mo));
            const float yaw = g.boss.yaw(), ca = std::cos(w26.angle);
            const Vec3 dir(std::sin(yaw) * ca, std::sin(w26.angle), std::cos(yaw) * ca);
            REQUIRE(g.boss.setPlacement(g.boss.feet() + (centre - dir * 3.f - mo), yaw));
            bool broke = false;
            for (unsigned i = 0; i < 150 && !broke; ++i) { frame(0, dt); broke = A.breakables->broken(uint32_t(pick)); }
            REQUIRE(mouth(r, 1, &mo));
            std::printf("breath prop broken=%u clip_time=%.3f spawned=%d mouth=(%.3f %.3f %.3f)\n", unsigned(broke),
                        g.boss.clipState().time, g.breath.spawnedTotal(), mo.x, mo.y, mo.z);
            REQUIRE(broke);
            r.shutdown(); std::puts("breath_breaks_props PASS"); return 0;
        }
        if (!std::strcmp(mode, "flame_slots_capped")) {
            place(roof + Vec3(0, .6f, 5), float(M_PI));
            const Vec3 feet = r.player.position();
            const Vec3 second(gs::kSecondLanding[0], gs::kSecondLanding[1], gs::kSecondLanding[2]);
            forceClip(r, 0, roof + Vec3(-4, 0, 0), feet, 3026);
            forceClip(r, 1, second, feet, 3026);
            for (unsigned i = 0; i < 90 && !(A.gargoyles[0].breath.count() > 8 && A.gargoyles[1].breath.count() > 8); ++i)
                frame(0, dt);
            REQUIRE(A.gargoyles[0].breath.count() > 0 && A.gargoyles[1].breath.count() > 0);
            REQUIRE(A.burg_fire_owner >= 0);
            // The Burg's own flames, or two stand-in records when this bundle's lighting has none.
            dsl::FlameRecord stand_in[2]{};
            stand_in[0].entity = 1; stand_in[1].entity = 2;
            const bool own = m.light_data.flame_count > 0;
            const dsl::FlameRecord* map_flames = own ? m.light_data.flames : stand_in;
            const unsigned map_count = own ? m.light_data.flame_count : 2;
            dsl::FlameRecord out[dsl::kMaxFlames]; uint32_t lit = 0;
            const unsigned n = composeFlames(A, map_flames, map_count, out, &lit);
            unsigned garg[2] = {0, 0}, corpses = 0;
            for (unsigned k = 0; k < n; ++k) {
                if (out[k].entity == gs::kFirst) ++garg[0]; else if (out[k].entity == gs::kSecond) ++garg[1];
                else if (k >= map_count) ++corpses;
            }
            std::printf("flame slots map=%u (own=%u) total=%u gargoyle=%u/%u corpses=%u lit=%08lx live=%d/%d\n", map_count,
                        unsigned(own), n, garg[0], garg[1], corpses, (unsigned long)lit, A.gargoyles[0].breath.count(),
                        A.gargoyles[1].breath.count());
            REQUIRE(n <= dsl::kMaxFlames);
            for (unsigned k = 0; k < std::min<unsigned>(map_count, dsl::kMaxFlames); ++k)
                REQUIRE(!std::memcmp(&out[k], &map_flames[k], sizeof(dsl::FlameRecord)));
            REQUIRE(garg[0] >= 1 && garg[0] <= 3 && garg[1] >= 1 && garg[1] <= 3);
            const unsigned room = dsl::kMaxFlames - std::min<unsigned>(map_count, dsl::kMaxFlames);
            REQUIRE(garg[0] + garg[1] == std::min(room, 6u));
            for (unsigned k = map_count; k < n; ++k) REQUIRE(lit & (1u << k));
            r.shutdown(); std::puts("flame_slots_capped PASS"); return 0;
        }
        return 2;
    }
    // Task 10 (tail cut, Tail Axe). Hits go through receiveGargoyleHit, the combat path's routing, on
    // source bodies of the tail volumes; their damage, the placements and the filled inventory are
    // fixtures. The 30 FPS step only.
    static int tailVolume(int skip) {
        for (int i = 0; i < 64; ++i)
            if ((gs::kTailVolumes >> i) & 1u) { if (!skip--) return i; }
        return -1;
    }
    static bool gargoyleDummy(Actors& A, unsigned i, int ref, Vec3* out) {
        auto& g = A.gargoyles[i]; const auto& cd = A.models[A.gargoyle_model].data;
        const PoseSource pose{&A.anim, g.boss.animation(), nullptr};
        for (unsigned d = 0; d < cd.dummy_count; ++d)
            if (cd.dummies[d].ref_id == ref) return dummyWorldPosition(cd, d, pose, g.boss.worldMatrix(), out);
        return false;
    }
    static void step(GameRuntime& r, uint32_t down, float dt) {
        static unsigned tick = 100000;
        runtime_hid_host::down = runtime_hid_host::held = down; runtime_hid_host::up = 0; runtime_hid_host::circle = {};
        runtime_hid_host::advance(dt); r.frame = ++tick; GameRuntime::Frame f;
        REQUIRE(r.pollInput(f)); REQUIRE(r.updatePlayer(f)); r.prepareView(f); r.updateCombat(f);
    }
    static void stand(GameRuntime& r, Vec3 feet, float yaw) {
        r.player.setStart(feet, yaw, &r.gameplayCollision());
        for (unsigned i = 0; i < 120; ++i) r.player.update({}, 0, 1.f / 30, &r.gameplayCollision());
        REQUIRE(r.player.grounded());
    }
    // Swap and first AI on the roof, then the roof wake loads c5352 under the claim.
    static void tailArena(GameRuntime& r, bool expect_tail) {
        auto& A = r.map_.actors; const float dt = 1.f / 30;
        // The host preloadMap is a stub (runtime_burg_platform.cpp): stand in for the Burg gameplay budget it
        // sets (6094 KiB, the Azahar figure used above), so the roof claim can be applied.
        r.gameplay_geometry_budget = r.gameplay_linear_budget_ = 6094u << 10;
        r.map_.scfg.geometry_budget = r.gameplayGeometryBudget();
        wakeRoof(r);
        stand(r, Vec3(11.f, 49.5f, -96.f), 0.f);
        step(r, 0, dt);
        REQUIRE(A.gargoyle_encounter.firstAi() && A.world.visible(A.gargoyles[0].boss.handle()));
        unsigned waited = 0;
        for (; waited < 30 && (A.gargoyle_tail_model < 0 || waited < 3); ++waited) { r.player.heal(r.player.maxHealth()); step(r, 0, dt); }
        std::printf("tail roof wake model=%d frames=%u bytes=%lu claim=%lu applied=%u held=%lu\n", A.gargoyle_tail_model, waited,
                    (unsigned long)A.gargoyle_tail_bytes, (unsigned long)r.map_.gargoyle_sounds.claimBytes(),
                    unsigned(r.map_.gargoyle_sounds.fixedClaimApplied()), (unsigned long)r.map_.gargoyle_sounds.heldBytes());
        if (!expect_tail) {
            REQUIRE(A.gargoyle_tail_model < 0 && !A.gargoyle_tail && r.map_.gargoyle_sounds.claimBytes() == 0);
            return;
        }
        REQUIRE(A.gargoyle_tail_bytes > 0 && A.gargoyle_tail_model >= 0 && A.gargoyle_tail && !A.world.visible(A.gargoyle_tail));
        REQUIRE(!std::strcmp(A.models[A.gargoyle_tail_model].name, "c5352"));
        REQUIRE(r.map_.gargoyle_sounds.claimBytes() == A.gargoyle_tail_bytes && r.map_.gargoyle_sounds.heldBytes() == A.gargoyle_tail_bytes);
    }
    static int tail(std::unique_ptr<GameRuntime>& owner, ds::app::GameApp& app, PersistentSession& persistent, const char* mode) {
        GameRuntime& r = *owner; auto& A = r.map_.actors; auto& p = persistent.progression;
        const float dt = 1.f / 30;
        const uint32_t axe = inventoryKey(ItemKind::Weapon, 705000), receipt = 51010970;
        auto& first = A.gargoyles[0]; auto& second = A.gargoyles[1];
        // EMEVD 11015398: 1010801's partsHitMaskNo 1 and 2 volumes are off from the bind; 1010800 keeps all.
        std::printf("tail masks first=%016llx second=%016llx display first=%08lx\n", (unsigned long long)first.boss.bodyPartMask(),
                    (unsigned long long)second.boss.bodyPartMask(), (unsigned long)A.world.displayMask(first.boss.handle()));
        REQUIRE((second.boss.bodyPartMask() & gs::kSecondMasked) == 0 && (second.boss.bodyPartMask() | gs::kSecondMasked) == UINT64_MAX);
        REQUIRE(first.boss.bodyPartMask() == UINT64_MAX && !first.tail.cut() && gargoyleBrokenParts(first) == 0);
        REQUIRE(A.gargoyle_tail_model < 0);  // not loaded with the map
        tailArena(r, true);
        const int tv = tailVolume(0), tv2 = tailVolume(1);
        REQUIRE(tv >= 0 && tv2 > tv);
        if (!std::strcmp(mode, "second_gargoyle_tail_immune")) {
            const float hp0 = second.controller.hp();
            for (unsigned k = 0; k < 3; ++k) { REQUIRE(!receiveGargoyleHit(A, 1, 100, k ? tv2 : tv)); step(r, 0, dt); }
            for (unsigned k = 0; k < 30; ++k) { r.player.heal(r.player.maxHealth()); step(r, 0, dt); }
            std::printf("tail second hp %.1f -> %.1f first part=%.1f cut=%u axe=%u\n", hp0, second.controller.hp(), first.tail.health(),
                        unsigned(p.flag(gs::kTailCut)), unsigned(p.quantity(axe)));
            REQUIRE(second.controller.hp() == hp0 - 300 && !second.tail.cutPending() && !second.tail.cut());
            REQUIRE(first.tail.health() == kGargoyleTailPart.health && !first.tail.cutPending() && !p.flag(gs::kTailCut));
            REQUIRE(p.quantity(axe) == 0 && !p.flag(receipt) && !A.world.visible(A.gargoyle_tail));
            REQUIRE(second.boss.clipState().anim_id != gs::kCutClip && first.boss.clipState().anim_id != gs::kCutClip);
            // Sleep beyond kSoundSleep (the Taurus bridge side, ~230 m): c5352 is freed and leaves the claim;
            // back on the roof it loads again under it.
            stand(r, Vec3(52.40999985f, 17.16279411f, 118.48999786f), 1.71523821f);
            step(r, 0, dt); step(r, 0, dt);
            std::printf("tail asleep model=%d claim=%lu\n", A.gargoyle_tail_model, (unsigned long)r.map_.gargoyle_sounds.claimBytes());
            REQUIRE(A.gargoyle_tail_model < 0 && !A.gargoyle_tail && r.map_.gargoyle_sounds.claimBytes() == 0 &&
                    r.map_.gargoyle_sounds.heldBytes() == 0);
            wakeRoof(r);
            stand(r, Vec3(11.f, 49.5f, -96.f), 0.f);
            for (unsigned k = 0; k < 5 && A.gargoyle_tail_model < 0; ++k) step(r, 0, dt);
            REQUIRE(A.gargoyle_tail_model >= 0 && A.gargoyle_tail && r.map_.gargoyle_sounds.claimBytes() == A.gargoyle_tail_bytes);
            r.shutdown(); std::puts("second_gargoyle_tail_immune PASS"); return 0;
        }
        if (!std::strcmp(mode, "tail_no_instance_once")) {
            // Azahar Task 13: with the whole Burg roster awake the world instance pool is full. Fixture: fill it
            // (invisible c5350 instances), leave the roof (c5352 freed) and come back: one refusal, no file read,
            // no claim; a freed instance then lets c5352 load once.
            stand(r, Vec3(52.40999985f, 17.16279411f, 118.48999786f), 1.71523821f);
            step(r, 0, dt); step(r, 0, dt);
            REQUIRE(A.gargoyle_tail_model < 0 && r.map_.gargoyle_sounds.claimBytes() == 0);
            // The residency roster leaves the tail's slot free while c5352 is not loaded (memberSlotFree).
            std::printf("tail slot reserved=%u live=%lu/%lu\n", unsigned(A.gargoyle_tail_reserve), (unsigned long)A.world.count(),
                        (unsigned long)A.world.capacity());
            REQUIRE(A.gargoyle_tail_reserve && A.world.count() < A.world.capacity());
            CharHandle fillers[kMaxWorldInstances]; unsigned filled = 0;
            while (A.world.count() < A.world.capacity()) {
                const CharHandle h = A.world.create(A.models[A.gargoyle_model].world_model);
                REQUIRE(h && filled < kMaxWorldInstances);
                A.world.setVisible(h, false); fillers[filled++] = h;
            }
            const uint32_t reads = A.gargoyle_tail_reads, refusals = A.gargoyle_tail_refusals;
            wakeRoof(r);
            stand(r, Vec3(11.f, 49.5f, -96.f), 0.f);
            for (unsigned k = 0; k < 120; ++k) { r.player.heal(r.player.maxHealth()); step(r, 0, dt); }
            std::printf("tail no instance filled=%u live=%lu/%lu reads=%lu refusals=%lu model=%d claim=%lu held=%lu\n", filled,
                        (unsigned long)A.world.count(), (unsigned long)A.world.capacity(), (unsigned long)(A.gargoyle_tail_reads - reads),
                        (unsigned long)(A.gargoyle_tail_refusals - refusals), A.gargoyle_tail_model,
                        (unsigned long)r.map_.gargoyle_sounds.claimBytes(), (unsigned long)r.map_.gargoyle_sounds.heldBytes());
            REQUIRE(A.gargoyle_tail_reads == reads && A.gargoyle_tail_refusals == refusals + 1 && A.gargoyle_tail_model < 0);
            REQUIRE(r.map_.gargoyle_sounds.claimBytes() == 0 && r.map_.gargoyle_sounds.heldBytes() == 0);
            // An instance is freed (a roster unit sleeps): c5352 loads once, under the claim.
            A.world.destroy(fillers[--filled]);
            for (unsigned k = 0; k < 10 && A.gargoyle_tail_model < 0; ++k) { r.player.heal(r.player.maxHealth()); step(r, 0, dt); }
            std::printf("tail instance freed reads=%lu model=%d claim=%lu\n", (unsigned long)(A.gargoyle_tail_reads - reads),
                        A.gargoyle_tail_model, (unsigned long)r.map_.gargoyle_sounds.claimBytes());
            REQUIRE(A.gargoyle_tail_reads == reads + 1 && A.gargoyle_tail_model >= 0 && A.gargoyle_tail &&
                    r.map_.gargoyle_sounds.claimBytes() == A.gargoyle_tail_bytes);
            while (filled) A.world.destroy(fillers[--filled]);
            r.shutdown(); std::puts("tail_no_instance_once PASS"); return 0;
        }
        if (!std::strcmp(mode, "tail_after_death_none")) {
            // One tail-volume hit breaks the part and kills 1010800 together: the event returns (health
            // ratio <= 0), so neither the cut nor the lot happens.
            REQUIRE(receiveGargoyleHit(A, 0, 5000, tv));
            REQUIRE(first.controller.hp() <= 0 && first.tail.cutPending());
            for (unsigned k = 0; k < 150; ++k) { r.player.heal(r.player.maxHealth()); step(r, 0, dt); }
            std::printf("tail after death cut=%u part=%u axe=%u model=%d clip=%u\n", unsigned(p.flag(gs::kTailCut)), unsigned(first.tail.cut()),
                        unsigned(p.quantity(axe)), A.gargoyle_tail_model, unsigned(first.boss.clipState().anim_id));
            REQUIRE(first.dead && !p.flag(gs::kTailCut) && !first.tail.cut() && gargoyleBrokenParts(first) == 0);
            REQUIRE(p.quantity(axe) == 0 && !p.flag(receipt) && first.boss.clipState().anim_id != gs::kCutClip);
            // c5352 is no longer wanted: freed, and its claim term gone.
            REQUIRE(A.gargoyle_tail_model < 0 && !A.gargoyle_tail && r.map_.gargoyle_sounds.claimBytes() == 0);
            r.shutdown(); std::puts("tail_after_death_none PASS"); return 0;
        }
        const bool victory_full = !std::strcmp(mode, "tail_full_victory_reload");
        if (victory_full || !std::strcmp(mode, "tail_victory_frees_c5352")) {
            uint32_t vfiller = 0;
            if (victory_full) {
                for (uint32_t id = 9100000; id < 9100000 + 600 && p.add(id, 1); ++id) vfiller = id;
                REQUIRE(vfiller && !p.add(9109999, 1));
            }
            // HP ratio <= 0.6 (fixture damage): 1010801 joins and lands, as in the fight mode.
            REQUIRE(!applyPlayerDamageToAsylumDemon(first.controller, first.boss, kGargoyleHp * .45f));
            bool landed = false;
            for (unsigned i = 0; i < 400 && !landed; ++i) { r.player.heal(r.player.maxHealth()); step(r, 0, dt); landed = A.gargoyle_encounter.bar(1); }
            REQUIRE(landed && second.controller.active() && A.gargoyle_tail_model >= 0);
            REQUIRE(!receiveGargoyleHit(A, 0, 40, tv) && !receiveGargoyleHit(A, 0, 40, tv2));
            step(r, 0, dt);
            REQUIRE(p.flag(gs::kTailCut) && A.world.visible(A.gargoyle_tail));
            REQUIRE(p.quantity(axe) == (victory_full ? 0u : 1u));
            if (!victory_full) {
                // Victory while c5352 is shown. Not reachable by natural timing at 30 FPS: 1010800 must live at the
                // cut and its death clip 2200 (about 4.07 s) outlasts kTailHide (3.833 s), so 11010001 always comes
                // after the hide. Fixture: the post-victory state (flag 3, both controllers Defeated) right now.
                first.controller.reset(true); second.controller.reset(true);
                REQUIRE(p.setFlag(gs::kDefeated) && A.world.visible(A.gargoyle_tail) && A.gargoyle_tail_model >= 0);
            } else {
                // Both deaths (fixture damage) -> 11010001 sets flag 3 after the death clips.
                REQUIRE(applyPlayerDamageToAsylumDemon(first.controller, first.boss, first.controller.hp()));
                REQUIRE(applyPlayerDamageToAsylumDemon(second.controller, second.boss, second.controller.hp()));
            }
            unsigned k = 0;
            for (; k < 400 && !p.flag(gs::kDefeated); ++k) { r.player.heal(r.player.maxHealth()); step(r, 0, dt); }
            std::printf("tail victory after %u frames flag3=%u shown=%u model=%d claim=%lu\n", k, unsigned(p.flag(gs::kDefeated)),
                        unsigned(A.gargoyle_tail && A.world.visible(A.gargoyle_tail)), A.gargoyle_tail_model,
                        (unsigned long)r.map_.gargoyle_sounds.claimBytes());
            REQUIRE(p.flag(gs::kDefeated));
            // c5352 finishes its clip, is hidden and freed; the claim is back to the bank's own bytes (no audio
            // in this harness: 0).
            for (k = 0; k < 200 && A.gargoyle_tail_model >= 0; ++k) { r.player.heal(r.player.maxHealth()); step(r, 0, dt); }
            std::printf("tail after victory frames=%u model=%d visible=%u claim=%lu held=%lu applied=%u\n", k, A.gargoyle_tail_model,
                        unsigned(A.gargoyle_tail && A.world.visible(A.gargoyle_tail)), (unsigned long)r.map_.gargoyle_sounds.claimBytes(),
                        (unsigned long)r.map_.gargoyle_sounds.heldBytes(), unsigned(r.map_.gargoyle_sounds.fixedClaimApplied()));
            REQUIRE(A.gargoyle_tail_model < 0 && !A.gargoyle_tail && r.map_.gargoyle_sounds.claimBytes() == 0 &&
                    r.map_.gargoyle_sounds.heldBytes() == 0 && !r.map_.gargoyle_sounds.fixedClaimApplied());
            if (!victory_full) {
                REQUIRE(p.quantity(axe) == 1 && p.flag(receipt));
                r.shutdown(); std::puts("tail_victory_frees_c5352 PASS"); return 0;
            }
            REQUIRE(p.flag(gs::kTailCut) && p.quantity(axe) == 0 && !p.flag(receipt));
            // Save (the progression snapshot), reload the map with flag 3 set, then make space.
            const auto saved = p.snapshot();
            r.shutdown();
            ProgressionState restored; REQUIRE(restored.restore(saved)); p = restored;
            owner = std::make_unique<GameRuntime>(app, persistent);
            GameRuntime& again = *owner; auto& m = again.map_; auto& B = m.actors;
            m.lifecycle_.begin(); std::strcpy(m.map_id_, app.config().map);
            REQUIRE(again.loadScene()); again.initializeActors(); REQUIRE(again.initializePlayer());
            stand(again, Vec3(11.f, 49.5f, -96.f), 0.f);
            for (k = 0; k < 10; ++k) { again.player.heal(again.player.maxHealth()); step(again, 0, dt); }
            std::printf("tail reload after victory c5350=%d bound=%u flag3=%u cut=%u axe=%u\n", B.gargoyle_model,
                        unsigned(B.gargoyles[0].bound), unsigned(p.flag(gs::kDefeated)), unsigned(p.flag(gs::kTailCut)),
                        unsigned(p.quantity(axe)));
            REQUIRE(p.flag(gs::kDefeated) && p.flag(gs::kTailCut) && p.quantity(axe) == 0 && B.gargoyle_tail_model < 0);
            REQUIRE(p.consume(vfiller, 1));
            step(again, 0, dt);
            std::printf("tail award after reload axe=%u receipt=%u cut=%u\n", unsigned(p.quantity(axe)), unsigned(p.flag(receipt)),
                        unsigned(p.flag(gs::kTailCut)));
            REQUIRE(p.quantity(axe) == 1 && p.flag(receipt) && p.flag(gs::kTailCut));
            for (k = 0; k < 30; ++k) { again.player.heal(again.player.maxHealth()); step(again, 0, dt); }
            REQUIRE(p.quantity(axe) == 1 && p.flag(gs::kTailCut));
            again.shutdown(); std::puts("tail_full_victory_reload PASS"); return 0;
        }
        const bool full = !std::strcmp(mode, "inventory_full_retries");
        uint32_t filler = 0;
        if (full) {
            for (uint32_t id = 9100000; id < 9100000 + 600 && p.add(id, 1); ++id) filler = id;
            REQUIRE(filler && !p.add(9109999, 1));
        }
        // 40 leaves 38 of the 78 HP; 40 more breaks the part. The body takes both (correction 1).
        const float hp0 = first.controller.hp();
        REQUIRE(!receiveGargoyleHit(A, 0, 40, tv));
        REQUIRE(!first.tail.cutPending() && first.tail.health() == 38.0f);
        REQUIRE(!receiveGargoyleHit(A, 0, 40, tv2));
        REQUIRE(first.tail.cutPending() && first.controller.hp() == hp0 - 80);
        // Turning at the cut (fixture command, 0.05 rad a frame): ForceAnimation 8000 must not keep turning; the
        // yaw follows only clip 8000's own root yaw (it turns about 3.34 rad by itself).
        first.command.turn = 0.05f;
        const float yaw_cut = first.boss.yaw();
        step(r, 0, dt);
        Vec3 anchor; CharTransform t;
        const bool anchored = gargoyleDummy(A, 0, int(gs::kTailDummy), &anchor);
        A.world.getTransform(A.gargoyle_tail, &t);
        const auto th = A.world.animation(A.gargoyle_tail);
        const uint32_t display = A.world.displayMask(first.boss.handle());
        std::printf("tail cut flag=%u clip=%u visible=%u tail=(%.3f %.3f %.3f) dummy130=(%.3f %.3f %.3f) display=%08lx mask=%016llx axe=%u receipt=%u\n",
                    unsigned(p.flag(gs::kTailCut)), unsigned(first.boss.clipState().anim_id), unsigned(A.world.visible(A.gargoyle_tail)),
                    t.position.x, t.position.y, t.position.z, anchor.x, anchor.y, anchor.z, (unsigned long)display,
                    (unsigned long long)first.boss.bodyPartMask(), unsigned(p.quantity(axe)), unsigned(p.flag(receipt)));
        REQUIRE(p.flag(gs::kTailCut) && first.tail.cut() && gargoyleBrokenParts(first) == 1);
        REQUIRE(first.boss.clipState().anim_id == gs::kCutClip);
        REQUIRE(anchored && A.world.visible(A.gargoyle_tail) && length(t.position - anchor) < 1e-3f);
        REQUIRE(A.anim.clip(th) == animationIndex(A.models[A.gargoyle_tail_model].data, gs::kTailClip));
        REQUIRE((display & 1u) == 0 && (display & (1u << 31)) && first.boss.bodyPartMask() == ~gs::kTailVolumes);
        // c5352 hides at kTailHide (TAE 193 opacity reaches 0); clip 8000 runs once.
        unsigned frames = 0, cut_starts = 1; uint32_t previous = gs::kCutClip; bool resumed = false;
        const int cut_index = animationIndex(A.models[A.gargoyle_model].data, gs::kCutClip);
        REQUIRE(cut_index >= 0);
        // Yaw since the cut minus the clip's root yaw over [0, clip time], wrapped to (-pi, pi].
        auto turnBeyondClip = [&]() {
            Vec3 d; float root = 0;
            REQUIRE(rootMotionDelta(A.models[A.gargoyle_model].data, uint32_t(cut_index), 0, first.boss.clipState().time, &d, &root));
            const float e = first.boss.yaw() - yaw_cut - root;
            return std::fabs(std::atan2(std::sin(e), std::cos(e)));
        };
        float yaw_drift = turnBeyondClip(); unsigned yaw_frames = 1;
        for (; frames < 400 && (A.world.visible(A.gargoyle_tail) || frames < 200); ++frames) {
            const bool shown = A.world.visible(A.gargoyle_tail);
            r.player.heal(r.player.maxHealth()); step(r, 0, dt);
            if (shown && !A.world.visible(A.gargoyle_tail))
                std::printf("tail hidden after %u frames = %.4f s (kTailHide %.4f) clip time %.4f\n", frames + 1, (frames + 1) * dt,
                            gs::kTailHide, A.anim.time(th));
            if (shown && !A.world.visible(A.gargoyle_tail)) {
                REQUIRE(std::fabs((frames + 1) * dt - gs::kTailHide) <= dt + 1e-4f);
            }
            const uint32_t clip = first.boss.clipState().anim_id;
            if (clip == gs::kCutClip && first.cut_reaction) {
                REQUIRE(first.command.turn == 0.f);
                yaw_drift = std::fmax(yaw_drift, turnBeyondClip()); ++yaw_frames;
            }
            if (clip == gs::kCutClip && previous != gs::kCutClip) ++cut_starts;
            resumed |= previous == gs::kCutClip && clip != gs::kCutClip;
            previous = clip;
        }
        std::printf("tail after %u frames visible=%u cut_starts=%u resumed=%u reaction=%u state=%s decisions=%u axe=%u\n", frames,
                    unsigned(A.world.visible(A.gargoyle_tail)), cut_starts, unsigned(resumed), unsigned(first.cut_reaction),
                    asylumDemonStateName(first.controller.state()), first.ai.decisions(), unsigned(p.quantity(axe)));
        std::printf("tail yaw during 8000 frames=%u turn beyond the clip root yaw=%.6f\n", yaw_frames, yaw_drift);
        REQUIRE(yaw_frames > 100 && yaw_drift <= 1e-4f);
        REQUIRE(!A.world.visible(A.gargoyle_tail) && cut_starts == 1 && resumed && !first.cut_reaction && first.controller.active());
        if (full) {
            // Capacity: the event flag stays (the entitlement), the lot is retried when the inventory changes.
            REQUIRE(p.flag(gs::kTailCut) && p.quantity(axe) == 0 && !p.flag(receipt));
            REQUIRE(p.awardLot(gs::kTailLot) == ProgressionState::LotResult::Capacity);
            REQUIRE(p.consume(filler, 1));
            step(r, 0, dt);
            std::printf("tail award after space axe=%u receipt=%u\n", unsigned(p.quantity(axe)), unsigned(p.flag(receipt)));
            REQUIRE(p.quantity(axe) == 1 && p.flag(receipt));
            for (unsigned k = 0; k < 30; ++k) { r.player.heal(r.player.maxHealth()); step(r, 0, dt); }
            REQUIRE(p.quantity(axe) == 1 && first.boss.clipState().anim_id != gs::kCutClip && !A.world.visible(A.gargoyle_tail));
            r.shutdown(); std::puts("inventory_full_retries PASS"); return 0;
        }
        REQUIRE(p.quantity(axe) == 1 && p.flag(receipt));
        // c5352 is freed once hidden: the cut needs it no more.
        REQUIRE(A.gargoyle_tail_model < 0 && r.map_.gargoyle_sounds.claimBytes() == 0);
        if (!std::strcmp(mode, "tail_cut_awards_axe")) { r.shutdown(); std::puts("tail_cut_awards_axe PASS"); return 0; }
        REQUIRE(!std::strcmp(mode, "reload_keeps_cut"));
        // Save (the progression snapshot) and reload the map from it.
        const auto saved = p.snapshot();
        r.shutdown();
        ProgressionState restored; REQUIRE(restored.restore(saved)); p = restored;
        owner = std::make_unique<GameRuntime>(app, persistent);
        GameRuntime& again = *owner; auto& m = again.map_; auto& B = m.actors;
        m.lifecycle_.begin(); std::strcpy(m.map_id_, app.config().map);
        REQUIRE(again.loadScene()); again.initializeActors(); REQUIRE(again.initializePlayer());
        auto& g0 = B.gargoyles[0];
        const uint32_t shown = B.world.displayMask(g0.boss.handle());
        std::printf("tail reload cut=%u broken=%u display=%08lx mask=%016llx axe=%u model=%d\n", unsigned(g0.tail.cut()),
                    unsigned(gargoyleBrokenParts(g0)), (unsigned long)shown, (unsigned long long)g0.boss.bodyPartMask(),
                    unsigned(p.quantity(axe)), B.gargoyle_tail_model);
        REQUIRE(g0.tail.cut() && gargoyleBrokenParts(g0) == 1 && (shown & 1u) == 0 && (shown & (1u << 31)));
        REQUIRE(g0.boss.bodyPartMask() == ~gs::kTailVolumes && (B.gargoyles[1].boss.bodyPartMask() & gs::kSecondMasked) == 0);
        tailArena(again, false);
        for (unsigned k = 0; k < 30; ++k) { again.player.heal(again.player.maxHealth()); step(again, 0, dt); }
        REQUIRE(p.quantity(axe) == 1 && B.gargoyle_tail_model < 0 && g0.boss.clipState().anim_id != gs::kCutClip);
        // Tail hits after the reload: the volumes are off, and the part stays cut.
        REQUIRE(!receiveGargoyleHit(B, 0, 30, tv) && g0.tail.cut() && !g0.tail.cutPending());
        again.shutdown(); std::puts("reload_keeps_cut PASS"); return 0;
    }
    // Task 11 (death lots 53500000/53500100, lot 9020). The deaths are fixture damage; the fight starts from the
    // swap on the roof (fixture flags 11015390/11015393). The 30 FPS step only.
    static uint32_t xorshiftStep(uint32_t x) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }
    static GameRuntime& reload(std::unique_ptr<GameRuntime>& owner, ds::app::GameApp& app, PersistentSession& persistent) {
        auto& p = persistent.progression;
        const auto saved = p.snapshot();
        owner->shutdown();
        ProgressionState restored; REQUIRE(restored.restore(saved)); p = restored;
        owner = std::make_unique<GameRuntime>(app, persistent);
        GameRuntime& again = *owner; auto& m = again.map_;
        m.lifecycle_.begin(); std::strcpy(m.map_id_, app.config().map);
        REQUIRE(again.loadScene()); again.initializeActors(); REQUIRE(again.initializePlayer());
        REQUIRE(!m.actors.gargoyle_walked_this_life);  // ruling R12: runtime only, cleared at map load
        return again;
    }
    static void lotArena(GameRuntime& r) {
        auto& A = r.map_.actors;
        stand(r, Vec3(11.f, 49.5f, -96.f), 0.f);
        step(r, 0, 1.f / 30);
        REQUIRE(A.gargoyle_encounter.firstAi() && A.world.visible(A.gargoyles[0].boss.handle()));
    }
    // Kills gargoyle i (fixture damage) and steps until its death clip ends (cmd.victory, g.dead).
    static unsigned killGargoyle(GameRuntime& r, unsigned i) {
        auto& g = r.map_.actors.gargoyles[i];
        REQUIRE(applyPlayerDamageToAsylumDemon(g.controller, g.boss, g.controller.hp()));
        unsigned k = 0;
        for (; k < 400 && !g.dead; ++k) { r.player.heal(r.player.maxHealth()); step(r, 0, 1.f / 30); }
        REQUIRE(g.dead);
        return k;
    }
    static int lots(std::unique_ptr<GameRuntime>& owner, ds::app::GameApp& app, PersistentSession& persistent, const char* mode) {
        auto& p = persistent.progression;
        const float dt = 1.f / 30;
        const uint32_t seed = p.snapshot().loot_rng;
        lotArena(*owner);
        if (!std::strcmp(mode, "death_roll_once")) {
            REQUIRE(!p.flag(gs::kDeathRolled[0]) && !p.flag(gs::kDeathRolled[1]));
            const unsigned frames = killGargoyle(*owner, 0);
            const uint32_t rolled = p.snapshot().loot_rng;
            std::printf("death roll gargoyle0 after %u frames flag=%u/%u rng %08lx -> %08lx (expected %08lx) notice=%08lx\n", frames,
                        unsigned(p.flag(gs::kDeathRolled[0])), unsigned(p.flag(gs::kDeathRolled[1])), (unsigned long)seed,
                        (unsigned long)rolled, (unsigned long)xorshiftStep(xorshiftStep(xorshiftStep(seed))),
                        (unsigned long)owner->map_.actors.gargoyle_lot_notice);
            REQUIRE(p.flag(gs::kDeathRolled[0]) && !p.flag(gs::kDeathRolled[1]));
            REQUIRE(rolled == xorshiftStep(xorshiftStep(xorshiftStep(seed))));
            REQUIRE(owner->map_.actors.gargoyle_pending_lot[0] == 0);
            const auto items = p.snapshot();
            // Reload (flag 3 off: both gargoyles are back) and kill 1010800 again: the roll flag holds, no draw.
            GameRuntime& again = reload(owner, app, persistent);
            REQUIRE(again.map_.actors.gargoyles[0].controller.hp() == kGargoyleHp && !p.flag(gs::kDefeated));
            lotArena(again);
            killGargoyle(again, 0);
            for (unsigned k = 0; k < 30; ++k) { again.player.heal(again.player.maxHealth()); step(again, 0, dt); }
            const auto after = p.snapshot();
            std::printf("death roll after reload rng=%08lx pending=%lu\n", (unsigned long)after.loot_rng,
                        (unsigned long)again.map_.actors.gargoyle_pending_lot[0]);
            REQUIRE(after.loot_rng == rolled && after.goods_count == items.goods_count);
            REQUIRE(!std::memcmp(after.goods, items.goods, sizeof(items.goods)) &&
                    !std::memcmp(after.quantities, items.quantities, sizeof(items.quantities)));
            REQUIRE(again.map_.actors.gargoyle_pending_lot[0] == 0 && !p.flag(gs::kDeathRolled[1]));
            again.shutdown(); std::puts("death_roll_once PASS"); return 0;
        }
        if (!std::strcmp(mode, "death_lot_capacity_retries")) {
            // Seed 45 wins row 53500002 (protector 630000) by the rule (gameplay_tests' search finds it first).
            auto s = p.snapshot(); s.loot_rng = 45; REQUIRE(p.restore(s));
            const uint32_t helm = inventoryKey(ItemKind::Protector, 630000);
            uint32_t filler = 0;
            for (uint32_t id = 9100000; id < 9100000 + 600 && p.add(id, 1); ++id) filler = id;
            REQUIRE(filler && !p.add(9109999, 1));
            killGargoyle(*owner, 0);
            auto& A = owner->map_.actors;
            std::printf("capacity roll flag=%u pending=%lu rng=%08lx helm=%u\n", unsigned(p.flag(gs::kDeathRolled[0])),
                        (unsigned long)A.gargoyle_pending_lot[0], (unsigned long)p.snapshot().loot_rng, unsigned(p.quantity(helm)));
            // The roll flag is set at the roll; the lot waits with the RNG untouched.
            REQUIRE(p.flag(gs::kDeathRolled[0]) && A.gargoyle_pending_lot[0] == gs::kDeathLot[0]);
            REQUIRE(p.snapshot().loot_rng == 45 && p.quantity(helm) == 0);
            for (unsigned k = 0; k < 45; ++k) { owner->player.heal(owner->player.maxHealth()); step(*owner, 0, dt); }
            REQUIRE(A.gargoyle_pending_lot[0] == gs::kDeathLot[0] && p.snapshot().loot_rng == 45 && p.quantity(helm) == 0);
            REQUIRE(p.consume(filler, 1));
            unsigned k = 0;
            for (; k < 40 && A.gargoyle_pending_lot[0]; ++k) { owner->player.heal(owner->player.maxHealth()); step(*owner, 0, dt); }
            std::printf("capacity retry after %u frames helm=%u notice=%08lx rng=%08lx\n", k, unsigned(p.quantity(helm)),
                        (unsigned long)A.gargoyle_lot_notice, (unsigned long)p.snapshot().loot_rng);
            REQUIRE(A.gargoyle_pending_lot[0] == 0 && k <= 31 && p.quantity(helm) == 1 && A.gargoyle_lot_notice == helm);
            REQUIRE(p.snapshot().loot_rng == xorshiftStep(xorshiftStep(xorshiftStep(45))));
            for (k = 0; k < 60; ++k) { owner->player.heal(owner->player.maxHealth()); step(*owner, 0, dt); }
            REQUIRE(p.quantity(helm) == 1 && p.snapshot().loot_rng == xorshiftStep(xorshiftStep(xorshiftStep(45))));
            owner->shutdown(); std::puts("death_lot_capacity_retries PASS"); return 0;
        }
        const uint32_t twin0 = p.quantity(501);
        killGargoyle(*owner, 0);
        REQUIRE(applyPlayerDamageToAsylumDemon(owner->map_.actors.gargoyles[1].controller, owner->map_.actors.gargoyles[1].boss,
                                               owner->map_.actors.gargoyles[1].controller.hp()));
        unsigned k = 0;
        for (; k < 400 && !p.flag(gs::kDefeated); ++k) { owner->player.heal(owner->player.maxHealth()); step(*owner, 0, dt); }
        REQUIRE(p.flag(gs::kDefeated) && p.flag(gs::kDeathRolled[0]) && p.flag(gs::kDeathRolled[1]));
        REQUIRE(p.snapshot().loot_rng == xorshiftStep(xorshiftStep(xorshiftStep(xorshiftStep(xorshiftStep(seed))))));
        const uint32_t twin1 = p.quantity(501);
        std::printf("victory after %u frames twin humanities %lu -> %lu timer=%.4f\n", k, (unsigned long)twin0, (unsigned long)twin1,
                    owner->map_.actors.gargoyle_lot_timer);
        REQUIRE(twin1 == twin0);  // the death rows hold no goods 501
        if (!std::strcmp(mode, "victory_lot_after_5s")) {
            // The frame of flag 3 was the last step; n more steps are n/30 s after it.
            unsigned n = 0;
            for (; n < 147; ++n) { owner->player.heal(owner->player.maxHealth()); step(*owner, 0, dt); }
            std::printf("victory lot at %.4f s: 501=%lu\n", n * dt, (unsigned long)p.quantity(501));
            REQUIRE(p.quantity(501) == twin1);
            for (; n < 160 && p.quantity(501) == twin1; ++n) { owner->player.heal(owner->player.maxHealth()); step(*owner, 0, dt); }
            std::printf("victory lot 9020 awarded after %u frames = %.4f s: 501=%lu notice=%08lx timer=%.4f\n", n, n * dt,
                        (unsigned long)p.quantity(501), (unsigned long)owner->map_.actors.gargoyle_lot_notice,
                        owner->map_.actors.gargoyle_lot_timer);
            REQUIRE(p.quantity(501) == twin1 + 1 && n >= 149 && n <= 151);
            REQUIRE(owner->map_.actors.gargoyle_lot_notice == 501 && owner->map_.actors.gargoyle_lot_timer < 0);
            // Once per victory: nothing more on later frames.
            for (unsigned j = 0; j < 300; ++j) { owner->player.heal(owner->player.maxHealth()); step(*owner, 0, dt); }
            REQUIRE(p.quantity(501) == twin1 + 1);
            owner->shutdown(); std::puts("victory_lot_after_5s PASS"); return 0;
        }
        if (!std::strcmp(mode, "victory_lot_survives_death")) {
            // Ruling R14: common event 970 is ContinueOnRest; a death after flag 3 keeps the 9020 wait. The death is at
            // 1 s, not 2 s: the respawn (actorsReset) takes about 95 updates, so a death at 2 s respawns after the award.
            unsigned n = 0;
            for (; n < 30; ++n) { owner->player.heal(owner->player.maxHealth()); step(*owner, 0, dt); }
            REQUIRE(p.quantity(501) == twin1 && owner->map_.actors.gargoyle_lot_timer >= 0);
            owner->player.kill();
            unsigned awarded = 0, respawned = 0;
            for (; n < 460; ++n) {
                const bool dead = owner->player.health() <= 0 || owner->player.state() == CharacterState::Dead;
                if (!dead) owner->player.heal(owner->player.maxHealth());
                step(*owner, 0, dt);
                if (!respawned && dead && owner->player.health() > 0 && owner->player.state() != CharacterState::Dead) respawned = n + 1;
                if (!awarded && p.quantity(501) != twin1) awarded = n + 1;
            }
            std::printf("victory lot with a death at 1 s: respawn after %u frames, 9020 after %u frames = %.4f s: 501=%lu "
                        "notice=%08lx timer=%.4f\n", respawned, awarded, awarded * dt, (unsigned long)p.quantity(501),
                        (unsigned long)owner->map_.actors.gargoyle_lot_notice, owner->map_.actors.gargoyle_lot_timer);
            REQUIRE(respawned > 30 && respawned < awarded && awarded >= 149 && awarded <= 151);
            REQUIRE(p.quantity(501) == twin1 + 1 && owner->map_.actors.gargoyle_lot_timer < 0);
            REQUIRE(owner->map_.actors.gargoyle_lot_notice == 501);
            owner->shutdown(); std::puts("victory_lot_survives_death PASS"); return 0;
        }
        REQUIRE(!std::strcmp(mode, "victory_lot_lost_on_reload"));
        for (unsigned n = 0; n < 90; ++n) { owner->player.heal(owner->player.maxHealth()); step(*owner, 0, dt); }
        REQUIRE(p.quantity(501) == twin1 && owner->map_.actors.gargoyle_lot_timer >= 0);
        // Reload 3 s after flag 3: common event 970 ends on the set flag at load, 9020 is never awarded.
        GameRuntime& again = reload(owner, app, persistent);
        stand(again, Vec3(11.f, 49.5f, -96.f), 0.f);
        for (unsigned n = 0; n < 300; ++n) { again.player.heal(again.player.maxHealth()); step(again, 0, dt); }
        std::printf("victory lot after reload 501=%lu timer=%.4f\n", (unsigned long)p.quantity(501), again.map_.actors.gargoyle_lot_timer);
        REQUIRE(p.quantity(501) == twin1 && again.map_.actors.gargoyle_lot_timer < 0);
        again.shutdown(); std::puts("victory_lot_lost_on_reload PASS"); return 0;
    }
    // Task 12: the Burg music (Taurus / Bell Gargoyle track) and the roof wind. The production audio order of
    // runtime_audio.cpp on the host's CPU music model (runtime_burg_platform.cpp): select, then BossMusic::update.
    static void musicFrame(GameRuntime& r) {
        r.selectBurgMusic();
        r.map_.boss_music.update(!r.map_.crow_transfer.active() && r.burgMusicEncounter(),
                                 r.player.health() > 0 && r.player.state() != CharacterState::Dead);
    }
    static void musicStep(GameRuntime& r) { r.player.heal(r.player.maxHealth()); step(r, 0, 1.f / 30); r.gateRoofWind(); musicFrame(r); }
    static void printMusic(const char* what, GameRuntime& r) {
        const auto& m = r.map_;
        std::printf("music %s track=%u sound=%lu opens=%lu playing=%u starts=%lu stops=%lu first_ai=%u flag3=%u taurus_hud=%u\n", what,
                    unsigned(m.music_track), (unsigned long)runtime_host::music_sound, (unsigned long)runtime_host::music_opens,
                    unsigned(m.boss_music.playing()), (unsigned long)m.boss_music.starts(), (unsigned long)m.boss_music.stops(),
                    unsigned(m.actors.gargoyle_encounter.firstAi()), unsigned(r.persistent_.progression.flag(gs::kDefeated)),
                    unsigned(m.actors.taurus_hud));
    }
    static int music(std::unique_ptr<GameRuntime>& owner, ds::app::GameApp& app, PersistentSession& persistent, const char* mode) {
        namespace bm = ds::gameplay::burg_music;
        GameRuntime& r = *owner; auto& m = r.map_; auto& A = m.actors; auto& p = persistent.progression;
        const uint32_t opens0 = runtime_host::music_opens;
        REQUIRE(r.loadBurgMusic());
        printMusic("loaded", r);
        if (!std::strcmp(mode, "music_old_bundle")) {
            // A bundle without gargoyle_music.dsb (logged once at load): the Taurus track alone, as before Task 12.
            REQUIRE(!m.gargoyle_music_data.info && m.music_track == bm::kTaurus && runtime_host::music_opens == opens0 + 1);
            lotArena(r);
            for (unsigned k = 0; k < 30; ++k) musicStep(r);
            printMusic("gargoyle ai without track", r);
            REQUIRE(A.gargoyle_encounter.firstAi() && m.music_track == bm::kTaurus && !m.boss_music.playing());
            REQUIRE(runtime_host::music_opens == opens0 + 1 && runtime_host::music_sound == bm::kTaurusSound);
            A.taurus_hud = true; musicFrame(r);
            REQUIRE(m.boss_music.playing() && m.music_track == bm::kTaurus);
            r.shutdown(); std::puts("music_old_bundle PASS"); return 0;
        }
        REQUIRE(m.gargoyle_music_data.info && m.gargoyle_music_data.emitter_count == 1 &&
                m.gargoyle_music_data.emitters[0].sound_id == bm::kGargoyleSound);
        REQUIRE(m.music_track == bm::kTaurus && runtime_host::music_sound == bm::kTaurusSound && runtime_host::music_opens == opens0 + 1);
        // Before the first AI nothing plays and the Taurus track stays resident.
        for (unsigned k = 0; k < 3; ++k) musicStep(r);
        REQUIRE(!m.boss_music.playing() && m.music_track == bm::kTaurus && runtime_host::music_opens == opens0 + 1);
        if (!std::strcmp(mode, "taurus_music_kept")) {
            // The Taurus boss bar (fixture: set as BurgModule does in 1012890) keeps the Taurus track and plays it.
            A.taurus_hud = true; musicFrame(r); printMusic("taurus hud", r);
            REQUIRE(m.music_track == bm::kTaurus && runtime_host::music_sound == bm::kTaurusSound && m.boss_music.playing());
            REQUIRE(runtime_host::music_opens == opens0 + 1);
            A.taurus_hud = false; musicFrame(r);
            REQUIRE(!m.boss_music.playing() && m.music_track == bm::kTaurus);
            // After a gargoyle fight the Taurus bar switches back to 100100001 once the gargoyle track is silent.
            lotArena(r); musicFrame(r); printMusic("gargoyle ai", r);
            REQUIRE(m.music_track == bm::kGargoyles && runtime_host::music_sound == bm::kGargoyleSound && m.boss_music.playing());
            A.taurus_hud = true; musicFrame(r); printMusic("taurus hud during gargoyles", r);
            REQUIRE(m.music_track == bm::kGargoyles && m.boss_music.playing());  // no switch while playing
            r.player.kill(); musicFrame(r); printMusic("player dead", r);
            REQUIRE(!m.boss_music.playing());
            musicFrame(r); printMusic("taurus hud after silence", r);
            REQUIRE(m.music_track == bm::kTaurus && runtime_host::music_sound == bm::kTaurusSound && runtime_host::music_opens == opens0 + 3);
            r.shutdown(); std::puts("taurus_music_kept PASS"); return 0;
        }
        lotArena(r); musicFrame(r); printMusic("gargoyle ai", r);
        REQUIRE(m.music_track == bm::kGargoyles && runtime_host::music_sound == bm::kGargoyleSound && m.boss_music.playing());
        REQUIRE(m.boss_music.starts() == 1 && runtime_host::music_opens == opens0 + 2);
        if (!std::strcmp(mode, "music_after_death")) {
            r.player.kill();
            unsigned k = 0;
            for (; k < 900 && (r.player.health() <= 0 || r.player.state() == CharacterState::Dead); ++k) {
                step(r, 0, 1.f / 30); musicFrame(r);
                REQUIRE(!m.boss_music.playing());
            }
            printMusic("respawned", r);
            std::printf("music respawn after %u frames feet=(%.2f %.2f %.2f)\n", k, r.player.position().x, r.player.position().y,
                        r.player.position().z);
            REQUIRE(r.player.health() > 0 && !A.gargoyle_encounter.firstAi() && !m.boss_music.playing());
            REQUIRE(m.music_track == bm::kGargoyles && m.boss_music.stops() == 1);
            for (unsigned j = 0; j < 3; ++j) { r.player.heal(r.player.maxHealth()); step(r, 0, 1.f / 30); musicFrame(r); }
            REQUIRE(!m.boss_music.playing());
            lotArena(r); musicFrame(r); printMusic("gargoyle ai again", r);
            REQUIRE(m.music_track == bm::kGargoyles && m.boss_music.playing() && m.boss_music.starts() == 2);
            REQUIRE(runtime_host::music_opens == opens0 + 2);  // the resident track is kept, not re-opened
            r.shutdown(); std::puts("music_after_death PASS"); return 0;
        }
        REQUIRE(!std::strcmp(mode, "music_starts_with_ai"));
        // Plays through the fight until flag 3 (both deaths, fixture damage), then stops; the track stays.
        auto& g0 = A.gargoyles[0]; auto& g1 = A.gargoyles[1];
        REQUIRE(applyPlayerDamageToAsylumDemon(g0.controller, g0.boss, g0.controller.hp()));
        for (unsigned k = 0; k < 400 && !g0.dead; ++k) { musicStep(r); REQUIRE(m.boss_music.playing()); }
        REQUIRE(g0.dead && !p.flag(gs::kDefeated) && m.boss_music.playing());
        REQUIRE(applyPlayerDamageToAsylumDemon(g1.controller, g1.boss, g1.controller.hp()));
        unsigned k = 0;
        for (; k < 400 && !p.flag(gs::kDefeated); ++k) {
            r.player.heal(r.player.maxHealth()); step(r, 0, 1.f / 30);
            const bool defeated = p.flag(gs::kDefeated);
            musicFrame(r);
            REQUIRE(m.boss_music.playing() == !defeated);
        }
        printMusic("flag 3", r);
        REQUIRE(p.flag(gs::kDefeated) && !m.boss_music.playing() && m.boss_music.stops() == 1 && m.music_track == bm::kGargoyles);
        for (unsigned j = 0; j < 30; ++j) musicStep(r);
        REQUIRE(!m.boss_music.playing() && m.boss_music.starts() == 1 && runtime_host::music_opens == opens0 + 2);
        r.shutdown(); std::puts("music_starts_with_ai PASS"); return 0;
    }
    // Roof wind = MSB sound 1013801, the one ambience emitter named kRoofWindName among the seven with sound 100100001.
    static int roofWind(std::unique_ptr<GameRuntime>& owner, ds::app::GameApp& app, PersistentSession& persistent) {
        auto& p = persistent.progression;
        char path[256];
        const auto bind = [&](GameRuntime& r) {
            std::snprintf(path, sizeof(path), "%s/ambience.dsb", r.map_.map_dir);
            REQUIRE(loadAmbience(path, &r.map_.ambience) == LoadError::None);
            r.bindRoofWind();
            return r.map_.roof_wind_emitter;
        };
        // The other emitters with the roof wind's sound id are never gated.
        const auto others_on = [](GameRuntime& r) {
            unsigned n = 0, on = 0;
            for (uint32_t e = 0; e < r.map_.ambience.emitter_count; ++e)
                if (r.map_.ambience.emitters[e].sound_id == gs::kRoofWindSound && int32_t(e) != r.map_.roof_wind_emitter) {
                    ++n; on += r.map_.amb.emitterEnabled(e);
                }
            std::printf("roof wind siblings=%u enabled=%u\n", n, on);
            return n == 6 && on == 6;
        };
        GameRuntime& r = *owner;
        const int32_t e = bind(r);
        std::printf("roof wind emitter=%ld of %lu name='%.16s' enabled=%u flag3=%u\n", (long)e, (unsigned long)r.map_.ambience.emitter_count,
                    e >= 0 ? r.map_.ambience.emitters[e].name : "", e >= 0 ? unsigned(r.map_.amb.emitterEnabled(uint32_t(e))) : 0u,
                    unsigned(p.flag(gs::kDefeated)));
        REQUIRE(e >= 0 && r.map_.ambience.emitters[e].sound_id == gs::kRoofWindSound);
        REQUIRE(!r.map_.amb.emitterEnabled(uint32_t(e)) && others_on(r));
        lotArena(r); r.gateRoofWind();
        REQUIRE(!r.map_.amb.emitterEnabled(uint32_t(e)));
        killGargoyle(r, 0); r.gateRoofWind();
        REQUIRE(!p.flag(gs::kDefeated) && !r.map_.amb.emitterEnabled(uint32_t(e)));
        auto& g1 = r.map_.actors.gargoyles[1];
        REQUIRE(applyPlayerDamageToAsylumDemon(g1.controller, g1.boss, g1.controller.hp()));
        for (unsigned k = 0; k < 400 && !p.flag(gs::kDefeated); ++k) {
            r.player.heal(r.player.maxHealth()); step(r, 0, 1.f / 30); r.gateRoofWind();
            REQUIRE(r.map_.amb.emitterEnabled(uint32_t(e)) == p.flag(gs::kDefeated));
        }
        std::printf("roof wind at flag 3 enabled=%u\n", unsigned(r.map_.amb.emitterEnabled(uint32_t(e))));
        REQUIRE(p.flag(gs::kDefeated) && r.map_.amb.emitterEnabled(uint32_t(e)) && others_on(r));
        // Reload with flag 3 (event 0 skips the disable): on from the load.
        GameRuntime& again = reload(owner, app, persistent);
        const int32_t e2 = bind(again);
        std::printf("roof wind after reload emitter=%ld enabled=%u\n", (long)e2, unsigned(again.map_.amb.emitterEnabled(uint32_t(e2))));
        REQUIRE(e2 == e && again.map_.amb.emitterEnabled(uint32_t(e2)) && others_on(again));
        again.gateRoofWind();
        REQUIRE(again.map_.amb.emitterEnabled(uint32_t(e2)));
        again.shutdown(); std::puts("roof_wind_gated PASS"); return 0;
    }
    // Task 14 (owner decision 2026-12-11): the Parish residency units sleep while the arena is sealed. The
    // whole roster (config default) is awake at placement; the lift copy o1460 (object unit) wakes at the Burg
    // side of its doorway. Placements, the member HP fixture and the deaths are fixtures. The HOST renderer has
    // no frame: releaseResidencyGpu after each update stands in for beginFrame's deferred release.
    static void sealStep(GameRuntime& r) {
        r.player.heal(r.player.maxHealth()); step(r, 0, 1.f / 30); releaseResidencyGpu(&r.map_.actors, &r.renderer);
    }
    // The entry fog walk (EMEVD 11015390, clip 7410) from the source anchor box 1012998, facing the wall, at 30 FPS.
    // Ruling R12: its end on the arena side marks this life's walk.
    static void fogWalk(GameRuntime& r) {
        auto& m = r.map_;
        stand(r, Vec3(17.34f, 47.9f, -72.9f), 0.f);
        sealStep(r);
        REQUIRE(m.actors.taurus_fog_hint);
        r.player.heal(r.player.maxHealth()); step(r, KEY_B, 1.f / 30); releaseResidencyGpu(&m.actors, &r.renderer);
        REQUIRE(m.player_passage.active() && r.player.actionClipId() == 7410);
        unsigned k = 0;
        for (; k < 120 && (m.player_passage.active() || r.player.actionClipId() == 7410); ++k) {
            REQUIRE(!m.actors.gargoyle_walked_this_life);
            sealStep(r);
        }
        const Vec3 through = r.player.position();
        std::printf("fog walk end after %u updates feet=(%.3f %.3f %.3f) walked=%u sealed=%u first_ai=%u\n", k, through.x,
                    through.y, through.z, unsigned(m.actors.gargoyle_walked_this_life), unsigned(m.actors.residency.sealed),
                    unsigned(m.actors.gargoyle_encounter.firstAi()));
        REQUIRE(!m.player_passage.active() && through.z < -74.8f && r.player.grounded() && m.actors.gargoyle_walked_this_life);
    }
    // Kills the player and steps (no heal) until the respawn; the seal is off throughout.
    static unsigned dieAndRespawn(GameRuntime& r) {
        auto& A = r.map_.actors; auto& R = A.residency;
        r.player.kill();
        step(r, 0, 1.f / 30); releaseResidencyGpu(&A, &r.renderer);
        REQUIRE(!R.sealed && R.seal_held == 0);
        unsigned k = 0;
        for (; k < 900 && (r.player.health() <= 0 || r.player.state() == CharacterState::Dead); ++k) {
            step(r, 0, 1.f / 30); releaseResidencyGpu(&A, &r.renderer); REQUIRE(!R.sealed);
        }
        REQUIRE(r.player.health() > 0 && !A.gargoyle_walked_this_life && !A.gargoyle_encounter.firstAi());
        return k;
    }
    static uint64_t unitLinear(const ResidencyUnitState& u) { return uint64_t(u.key_linear_bytes) + u.mesh_bytes; }
    static bool unitAlive(const Actors& A, int u) {
        const auto& unit = A.residency.units[u];
        if (unit.object) return true;
        for (int i = 0; i < A.actor_count; ++i)
            if (A.actors[i].model == unit.model && A.actors[i].visit_enabled && !A.actors[i].dead) return true;
        return false;
    }
    // The gargoyles' own model, which their sealed arena keeps.
    static bool fightsHere(const Actors& A, int u) { return A.residency.units[u].model == A.gargoyle_model; }
    static void printSeal(const char* what, GameRuntime& r) {
        const auto& R = r.map_.actors.residency; int awake = 0;
        for (int u = 0; u < R.count; ++u) awake += R.units[u].resident;
        std::printf("seal %s sealed=%u awake=%d/%d waking=%d seal_sleeps=%u linear=%lu normal=%lu credit=%lu claim=%lu budget=%lu\n",
                    what, unsigned(R.sealed), awake, R.count, R.waking, unsigned(R.seal_sleeps), (unsigned long)R.seal_linear,
                    (unsigned long)R.seal_normal, (unsigned long)r.residency_credit_, (unsigned long)r.residency_claim_,
                    (unsigned long)r.map_.scfg.geometry_budget);
    }
    // The roof first AI (fixture flags 11015390/11015393): the seal begins in the same update. Returns the
    // budget gain the credit gives (budget with the credit less the budget without it).
    static uint32_t creditGain(GameRuntime& r) {
        const uint32_t with = r.gameplayGeometryBudget(), credit = r.residency_credit_;
        r.residency_credit_ = 0; const uint32_t without = r.gameplayGeometryBudget(); r.residency_credit_ = credit;
        REQUIRE(with >= without);
        return with - without;
    }
    // A digest of the unit's keys, clip by clip, and of the poses read from them; every block lies in the pool its
    // record names.
    static uint64_t unitKeys(const Actors& A, int u) {
        const auto& unit = A.residency.units[u]; const auto& c = A.models[unit.model].data;
        uint64_t h = 1469598103934665603ull, normal = 0, linear = 0; int n = 0;
        for (uint32_t i = 0; i < c.anim_count; ++i) {
            bool shared = !c.clip_keys[i] || (c.borrowed_clip_keys && c.borrowed_clip_keys[i]);
            for (uint32_t j = 0; j < i; ++j) shared |= c.clip_keys[j] == c.clip_keys[i];
            if (shared) continue;
            REQUIRE(n < unit.keys.count);
            const uint32_t entry = unit.keys.block[n++], bytes = entry & ~ResidencyKeyBlocks::kLinear;
            const auto* block = reinterpret_cast<const AmbushKeyBlock*>(c.clip_keys[i]) - 1;
            REQUIRE((block->linear != 0) == ((entry & ResidencyKeyBlocks::kLinear) != 0));
            (block->linear ? linear : normal) += bytes;
            for (uint32_t k = sizeof(AmbushKeyBlock); k < bytes; ++k) h = (h ^ reinterpret_cast<const uint8_t*>(block)[k]) * 1099511628211ull;
        }
        REQUIRE(n == unit.keys.count && normal == unit.key_normal_bytes && linear == unit.key_linear_bytes && c.keys == c.clip_keys[0]);
        std::vector<Mat34> model(c.bone_count), skin(c.bone_count);
        for (uint32_t i = 0; i < c.anim_count; ++i) for (float f : {0.f, .37f, .81f, 1.f}) {
            evaluatePose(c, int(i), c.anims[i].duration * f, model.data(), skin.data());
            for (size_t k = 0; k < model.size() * sizeof(Mat34); ++k) h = (h ^ reinterpret_cast<const uint8_t*>(model.data())[k]) * 1099511628211ull;
        }
        return h;
    }
    // settleResidencyKeys over a modelled heap: nothing below what it keeps, then a part, then every linear key.
    static void settleKeys(Actors& A, uint64_t* digest) {
        auto& R = A.residency; uint64_t keep = 0, linear = 0;
        for (int u = 0; u < R.count; ++u) {
            const auto& unit = R.units[u]; if (unit.object || (unit.source->arena && unit.resident)) continue;
            if (unit.person || !unit.resident) keep = std::max(keep, uint64_t(unit.key_normal_bytes) + unit.core_bytes + unit.scratch_bytes);
            if (unit.person || !unit.resident) continue;
            linear += unit.key_linear_bytes; digest[u] = unitKeys(A, u);
        }
        int waiting = 0;
        for (int i = 0; i < A.actor_count; ++i)
            waiting += A.actors[i].residency_group >= 0 && A.actors[i].dormant && A.actors[i].visit_enabled && !A.actors[i].dead;
        keep += uint64_t(waiting) * ActorResidency::kGroupMemberNormal + ActorResidency::kSettlePlayMargin + uint64_t(ActorResidency::kNormalReserve) + ActorResidency::kPlacementMargin;
        REQUIRE(linear > 1000000);
        R.room_override = true;
        R.room_normal = keep; REQUIRE(settleResidencyKeys(&A) == 0);
        R.room_normal = keep + 300000; const uint32_t part = settleResidencyKeys(&A);
        REQUIRE(part > 200000 && part <= 300000);
        R.room_normal = keep + linear; const uint32_t rest = settleResidencyKeys(&A);
        REQUIRE(part + uint64_t(rest) == linear && settleResidencyKeys(&A) == 0);
        R.room_override = false;
        checkSettled(A, digest);
        std::printf("seal settled keys: %u then %u of %llu B to normal heap, digests equal\n", part, rest, (unsigned long long)linear);
    }
    static void checkSettled(const Actors& A, const uint64_t* digest) {
        for (int u = 0; u < A.residency.count; ++u) {
            const auto& unit = A.residency.units[u];
            if (digest[u] && unit.resident) REQUIRE(unitKeys(A, u) == digest[u] && unit.key_linear_bytes == 0);
        }
    }
    // The models of Taurus and the gargoyles (Unit::arena) are in memory only near their arenas, the whole roster held or
    // not; their bosses keep place, clip and health meanwhile, and the streamed world gets the bytes.
    static int arenaModels(GameRuntime& r) {
        auto& A = r.map_.actors; auto& R = A.residency;
        r.gameplay_geometry_budget = r.gameplay_linear_budget_ = 10449u << 10;
        r.gameplay_budget_cap_ = uint32_t(r.cfg.budget_mb) << 20;
        r.map_.scfg.geometry_budget = r.gameplayGeometryBudget();
        const auto unitOf = [&](int model) { return model < 0 ? -1 : A.models[model].residency_unit; };
        const int taurus = unitOf(A.taurus_model), gargoyles = unitOf(A.gargoyle_model);
        REQUIRE(R.whole_map && taurus >= 0 && gargoyles >= 0 && R.units[taurus].source->arena && R.units[gargoyles].source->arena);
        const auto settle = [&](Vec3 at, unsigned updates) { stand(r, at, 0.f); for (unsigned k = 0; k < updates; ++k) sealStep(r); };
        const auto bytes = [&](int u) { return R.units[u].key_linear_bytes + R.units[u].mesh_bytes; };
        const Vec3 far(-47.7f, -33.6f, 10.1f);
        settle(far, 60);
        REQUIRE(!R.units[taurus].resident && !R.units[gargoyles].resident && R.waking < 0);
        REQUIRE(!A.models[A.gargoyle_model].gpu.data && A.gargoyles[1].boss.clipState().anim_id == gs::kStandbyClip);
        const Vec3 perch = A.gargoyles[1].boss.feet(), tower = A.taurus_boss.feet();
        const uint32_t open = r.map_.scfg.geometry_budget;
        for (int round = 0; round < 2; ++round) {
            settle(Vec3(11.f, 49.5f, -96.f), 200);
            std::printf("arena models: roof taurus=%u gargoyles=%u budget %lu of %lu KiB\n", unsigned(R.units[taurus].resident),
                        unsigned(R.units[gargoyles].resident), (unsigned long)(r.map_.scfg.geometry_budget >> 10), (unsigned long)(open >> 10));
            REQUIRE(R.units[gargoyles].resident && !R.units[taurus].resident);
            REQUIRE(A.models[A.gargoyle_model].gpu.data && A.world.visible(A.gargoyle_statue.handle()) &&
                    A.world.visible(A.gargoyles[1].boss.handle()) && !A.world.visible(A.gargoyles[0].boss.handle()));
            REQUIRE(r.map_.scfg.geometry_budget + bytes(gargoyles) <= open);
            settle(tower + Vec3(0, 0, -20.f), 200);
            REQUIRE(R.units[taurus].resident && !R.units[gargoyles].resident && A.world.visible(A.taurus_boss.handle()));
            settle(far, 60);
            REQUIRE(!R.units[taurus].resident && !R.units[gargoyles].resident && r.map_.scfg.geometry_budget == open);
            REQUIRE(length(A.gargoyles[1].boss.feet() - perch) < .001f && length(A.taurus_boss.feet() - tower) < .001f);
        }
        r.shutdown(); std::puts("arena_models_sleep PASS"); return 0;
    }
    static int seal(std::unique_ptr<GameRuntime>& owner, PersistentSession& persistent, const char* mode) {
        GameRuntime& r = *owner; auto& A = r.map_.actors; auto& R = A.residency; auto& p = persistent.progression;
        // The host preloadMap is a stub: the Burg gameplay budget it sets (6094 KiB, the Azahar figure used
        // above) and its budget_mb cap.
        r.gameplay_geometry_budget = r.gameplay_linear_budget_ = 6094u << 10;
        r.gameplay_budget_cap_ = uint32_t(r.cfg.budget_mb) << 20;
        r.map_.scfg.geometry_budget = r.gameplayGeometryBudget();
        REQUIRE(R.whole_map && R.count >= 3 && !R.sealed);
        int lift = -1;
        for (int u = 0; u < R.count; ++u) if (R.units[u].object) lift = u;
        REQUIRE(lift >= 0);
        // The lift copy wakes by its distance (Burg side of its doorway, outside the arena).
        stand(r, Vec3(-1.5f, 28.5f, -108.f), 0.f);
        for (unsigned k = 0; k < 300 && (!R.units[lift].resident || R.waking >= 0 || !residencyAwake(&A, A.gargoyle_model)); ++k) {
            sealStep(r); REQUIRE(!R.sealed);
        }
        for (unsigned k = 0; k < 3; ++k) sealStep(r);
        printSeal("doorway", r);
        REQUIRE(R.units[lift].resident && R.waking < 0);
        for (int u = 0; u < R.count; ++u) if (unitAlive(A, u) && !R.units[u].person) REQUIRE(R.units[u].resident); // people sleep by distance
        const bool settled = !std::strcmp(mode, "arena_seal_settled_keys");
        uint64_t digest[ActorResidency::kMaxUnits]{};
        if (settled) settleKeys(A, digest);
        if (!std::strcmp(mode, "no_seal_outside_fight")) {
            // On the roof before the fog walk: no swap, no first AI, no seal; residency as before.
            bool resident[ActorResidency::kMaxUnits]; uint32_t sleeps[ActorResidency::kMaxUnits];
            for (int u = 0; u < R.count; ++u) { resident[u] = R.units[u].resident; sleeps[u] = R.units[u].sleeps; }
            const uint32_t budget = r.map_.scfg.geometry_budget;
            stand(r, Vec3(11.f, 49.5f, -96.f), 0.f);
            for (unsigned k = 0; k < 60; ++k) {
                sealStep(r);
                REQUIRE(!R.sealed && !A.gargoyle_encounter.firstAi() && r.residency_credit_ == 0 && R.seal_sleeps == 0);
            }
            printSeal("roof before the fog", r);
            for (int u = 0; u < R.count; ++u) REQUIRE(R.units[u].resident == resident[u] && R.units[u].sleeps == sleeps[u]);
            REQUIRE(!p.flag(gs::kFogWalked) && R.units[lift].resident && r.map_.scfg.geometry_budget <= budget);
            r.shutdown(); std::puts("no_seal_outside_fight PASS"); return 0;
        }
        if (!std::strcmp(mode, "arena_seal_pinned_unit")) {
            // Ruling R13: a living member of an awake character unit is engaged (fixture: critical_reserved) when the
            // seal starts. Its unit stays awake while the others sleep, and still after it calms, until the seal ends.
            int pu = -1, pi = -1;
            for (int u = 0; u < R.count && pu < 0; ++u) {
                if (R.units[u].object || !R.units[u].resident) continue;
                for (int i = 0; i < A.actor_count && pu < 0; ++i)
                    if (A.actors[i].model == R.units[u].model && A.actors[i].visit_enabled && !A.actors[i].dead &&
                        !A.actors[i].dormant) { pu = u; pi = i; }
            }
            REQUIRE(pu >= 0);
            A.actors[pi].critical_reserved = true; REQUIRE(residencyPinned(&A, pi));
            fogWalk(r); lotArena(r);
            REQUIRE(R.sealed);
            for (unsigned k = 0; k < 30; ++k) sealStep(r);
            printSeal("pinned at the seal", r);
            for (int u = 0; u < R.count; ++u) REQUIRE(R.units[u].resident == (u == pu || fightsHere(A, u)));
            REQUIRE(R.waking < 0);
            A.actors[pi].critical_reserved = false; REQUIRE(!residencyPinned(&A, pi));
            for (unsigned k = 0; k < 90; ++k) { sealStep(r); REQUIRE(R.sealed && R.units[pu].resident && R.waking < 0); }
            printSeal("calm, still sealed", r);
            REQUIRE(R.seal_held >> pu & 1u);
            std::printf("seal pinned unit %d (%s) awake 90 updates after it calmed\n", pu, A.models[R.units[pu].model].name);
            // The seal ends (death): the hold ends with it, the roster's rules apply; sealed again, the quiet unit
            // sleeps like the others.
            dieAndRespawn(r);
            REQUIRE(R.seal_held == 0);
            fogWalk(r); lotArena(r);
            REQUIRE(R.sealed);
            for (unsigned k = 0; k < 30; ++k) sealStep(r);
            printSeal("sealed again", r);
            for (int u = 0; u < R.count; ++u) REQUIRE(R.units[u].resident == fightsHere(A, u));
            REQUIRE(R.seal_held == 0);
            r.shutdown(); std::puts("arena_seal_pinned_unit PASS"); return 0;
        }
        // Member state across the seal: one living member at 37 % HP (fixture), every member's HP and death.
        float health[kMaxActors]; bool dead[kMaxActors]; int hurt = -1;
        for (int i = 0; i < A.actor_count; ++i) {
            bool unit = false;
            for (int u = 0; u < R.count; ++u) unit |= !R.units[u].object && A.actors[i].model == R.units[u].model;
            if (unit && hurt < 0 && A.actors[i].visit_enabled && !A.actors[i].dead) {
                hurt = i; A.actors[i].health = A.actors[i].max_health * .37f;
            }
            health[i] = A.actors[i].health; dead[i] = A.actors[i].dead;
        }
        REQUIRE(hurt >= 0);
        uint64_t awake_linear = 0, char_linear = 0, object_linear = 0, person_linear = 0, largest_person = 0; int awake = 0;
        for (int u = 0; u < R.count; ++u) if (R.units[u].resident && !fightsHere(A, u) && (settled || !R.units[u].person)) {   // people sleep by their distance on the walk
            ++awake; awake_linear += unitLinear(R.units[u]);
            (R.units[u].object ? object_linear : char_linear) += unitLinear(R.units[u]);
            if (R.units[u].person) { person_linear += unitLinear(R.units[u]); largest_person = std::max<uint64_t>(largest_person, unitLinear(R.units[u])); }
        }
        int people = 0;
        for (int u = 0; u < R.count; ++u) people += R.units[u].resident && R.units[u].person && !fightsHere(A, u) && !settled;
        const uint32_t claim_before = r.residency_claim_;
        // Placed group members (the whole roster leaves some waiting for an instance): none is placed while sealed.
        const auto placedMembers = [&A] { int n = 0; for (int i = 0; i < A.actor_count; ++i) n += A.actors[i].residency_group >= 0 && !A.actors[i].dormant; return n; };
        const int placed = placedMembers();
        if (settled) { // the walk's result as a fixture: this mode is about the keys
            REQUIRE(p.setFlag(gs::kFogWalked)); stand(r, Vec3(11.f, 49.5f, -96.f), 0.f); A.gargoyle_walked_this_life = true;
        } else fogWalk(r);
        lotArena(r);
        printSeal("first AI", r);
        REQUIRE(R.sealed && r.map_.gargoyle_barriers.part(gs::kEntryFog) >= 0 && !p.flag(gs::kDefeated));
        unsigned updates = 1;
        for (; updates < 30; ++updates) {
            bool any = R.waking >= 0;
            for (int u = 0; u < R.count; ++u) any |= R.units[u].resident && !fightsHere(A, u);
            if (!any && R.pending_count == 0 && r.residency_credit_) break;
            sealStep(r);
        }
        sealStep(r);  // the budget follows the released uploads in the next update
        printSeal("sealed", r);
        const uint32_t gain = creditGain(r);
        std::printf("seal slept %d units in %u updates: linear %llu (characters %llu, lift %llu); credit %lu, budget gain %lu, "
                    "claim %lu -> %lu (lift claim %lu)\n", awake, updates, (unsigned long long)awake_linear,
                    (unsigned long long)char_linear, (unsigned long long)object_linear, (unsigned long)r.residency_credit_,
                    (unsigned long)gain, (unsigned long)claim_before, (unsigned long)r.residency_claim_,
                    (unsigned long)residencyGeometryClaim(&A));
        for (int u = 0; u < R.count; ++u) REQUIRE(R.units[u].resident == fightsHere(A, u));
        // A person still near on the walk sleeps with them.
        REQUIRE(R.waking < 0 && (R.seal_sleeps == awake ? R.seal_linear == awake_linear :
                                 R.seal_sleeps > awake && R.seal_sleeps <= awake + people && R.seal_linear > awake_linear));
        // The characters' bytes through the credit, the lift's through the claim it no longer holds.
        // Of the people the reserve holds one group that stands together, so several woken by the fixture count once.
        REQUIRE(gain >= char_linear - person_linear + largest_person && residencyGeometryClaim(&A) == unitLinear(R.units[A.models[A.gargoyle_model].residency_unit]));
        REQUIRE(r.map_.scfg.geometry_budget == r.gameplayGeometryBudget());
        for (int i = 0; i < A.actor_count; ++i) REQUIRE(A.actors[i].health == health[i] && A.actors[i].dead == dead[i]);
        // Still sealed: nothing wakes, and no group member takes what the units freed.
        for (unsigned k = 0; k < 60; ++k) {
            sealStep(r);
            for (int u = 0; u < R.count; ++u) REQUIRE(R.units[u].resident == fightsHere(A, u) && R.waking < 0);
        }
        std::printf("seal group members placed %d before, %d sealed\n", placed, placedMembers());
        REQUIRE(placedMembers() == placed);
        // Ruling R10: the seal follows the fight, not region 1012990. The 1 m roof strip at x = -6 behind the fog lies
        // outside the region (HOST floor probe): standing there keeps the seal and nothing wakes.
        {
            stand(r, Vec3(-6.f, 49.5f, -108.f), 0.f);
            bool inside = true; REQUIRE(A.original_ai.data()->contains(gs::kArena, r.player.position(), inside));
            for (unsigned k = 0; k < 30; ++k) {
                sealStep(r);
                REQUIRE(R.sealed && R.waking < 0);
                for (int u = 0; u < R.count; ++u) REQUIRE(R.units[u].resident == fightsHere(A, u));
            }
            const Vec3 at = r.player.position();
            std::printf("seal outside 1012990 feet=(%.2f %.2f %.2f) inside=%u sealed=%u\n", at.x, at.y, at.z, unsigned(inside),
                        unsigned(R.sealed));
            REQUIRE(!inside && R.sealed);
            stand(r, Vec3(11.f, 49.5f, -96.f), 0.f); sealStep(r); REQUIRE(R.sealed);
        }
        if (!std::strcmp(mode, "arena_seal_sleeps_parish")) { r.shutdown(); std::puts("arena_seal_sleeps_parish PASS"); return 0; }
        if (!std::strcmp(mode, "arena_death_unseals")) {
            r.player.kill();
            sealStep(r);
            printSeal("player dead", r);
            REQUIRE(!R.sealed && r.residency_credit_ == 0 && r.map_.scfg.geometry_budget == r.gameplayGeometryBudget());
            unsigned k = 0;
            for (; k < 900 && (r.player.health() <= 0 || r.player.state() == CharacterState::Dead); ++k) {
                step(r, 0, 1.f / 30); releaseResidencyGpu(&A, &r.renderer); REQUIRE(!R.sealed);
            }
            for (unsigned j = 0; j < 3; ++j) { sealStep(r); REQUIRE(!R.sealed); }
            printSeal("respawned", r);
            std::printf("seal respawn after %u frames feet=(%.2f %.2f %.2f) first_ai=%u walked=%u\n", k, r.player.position().x,
                        r.player.position().y, r.player.position().z, unsigned(A.gargoyle_encounter.firstAi()),
                        unsigned(A.gargoyle_walked_this_life));
            REQUIRE(r.player.health() > 0 && !A.gargoyle_encounter.firstAi() && R.seal_sleeps == 0);
            REQUIRE(!A.gargoyle_walked_this_life);
            // Ruling R12: back in front of the fog with 11015390/11015393/11010000 still set. Region 1012990 covers the
            // anchor, so the first AI fires again (as in the source), but the player has not walked through in this
            // life: no seal, and the Parish wakes.
            REQUIRE(p.flag(gs::kFogWalked) && p.flag(gs::kBattle) && p.flag(gs::kSwap));
            stand(r, Vec3(17.34f, 47.9f, -72.9f), 0.f);
            unsigned w = 0;
            for (; w < 1200; ++w) {
                sealStep(r);
                REQUIRE(!R.sealed && R.seal_sleeps == 0 && r.residency_credit_ == 0);
                bool all = R.waking < 0 && w >= 30;
                for (int u = 0; u < R.count; ++u) if (!R.units[u].object && !R.units[u].person && unitAlive(A, u)) all &= R.units[u].resident;
                if (all) break;
            }
            printSeal("in front of the fog", r);
            std::printf("seal in front of the fog: first_ai=%u, roster awake after %u updates\n",
                        unsigned(A.gargoyle_encounter.firstAi()), w);
            REQUIRE(A.gargoyle_encounter.firstAi() && w < 1200);
            for (int u = 0; u < R.count; ++u) if (!R.units[u].object && !R.units[u].person && unitAlive(A, u)) REQUIRE(R.units[u].resident);
            // Walking through again seals the arena.
            fogWalk(r);
            printSeal("walked again", r);
            REQUIRE(R.sealed);
            lotArena(r);
            printSeal("fight again", r);
            REQUIRE(R.sealed);
            r.shutdown(); std::puts("arena_death_unseals PASS"); return 0;
        }
        REQUIRE(settled || !std::strcmp(mode, "arena_unseal_wakes"));
        // Victory (both deaths, fixture damage): flag 3 ends the seal; the whole roster wakes again and the lift
        // copy follows its distance (bounds within 55 m of the roof: needed).
        killGargoyle(r, 0); REQUIRE(R.sealed);
        auto& g1 = A.gargoyles[1];
        REQUIRE(applyPlayerDamageToAsylumDemon(g1.controller, g1.boss, g1.controller.hp()));
        for (unsigned k = 0; k < 400 && !p.flag(gs::kDefeated); ++k) { sealStep(r); REQUIRE(R.sealed == !p.flag(gs::kDefeated)); }
        REQUIRE(p.flag(gs::kDefeated) && !R.sealed && r.residency_credit_ == 0 && R.seal_sleeps == 0);
        printSeal("flag 3", r);
        const auto gap = [](float v, float lo, float hi) { return v < lo ? lo - v : v > hi ? v - hi : 0.f; };
        const auto& L = R.units[lift]; const Vec3 at = r.player.position();
        const float lift_distance = length(Vec3(gap(at.x, L.object_min.x, L.object_max.x), gap(at.y, L.object_min.y, L.object_max.y),
                                                gap(at.z, L.object_min.z, L.object_max.z)));
        const bool lift_needed = lift_distance < L.source->load_radius;
        unsigned k = 0;
        for (; k < 1200; ++k) {
            bool all = R.waking < 0 && R.units[lift].resident == lift_needed;
            for (int u = 0; u < R.count; ++u) if (!R.units[u].object && !R.units[u].person && unitAlive(A, u)) all &= R.units[u].resident;
            if (all) break;
            sealStep(r);
        }
        printSeal("after victory", r);
        std::printf("seal woke the roster in %u updates; lift %.1f m from its bounds, resident=%u\n", k, lift_distance,
                    unsigned(R.units[lift].resident));
        for (int u = 0; u < R.count; ++u) if (!R.units[u].object && !R.units[u].person && unitAlive(A, u)) REQUIRE(R.units[u].resident);
        REQUIRE(R.units[lift].resident == lift_needed);
        for (int i = 0; i < A.actor_count; ++i) REQUIRE(A.actors[i].health == health[i] && A.actors[i].dead == dead[i]);
        if (settled) checkSettled(A, digest); // read again from the file into the pool they moved to
        r.shutdown(); std::printf("%s PASS\n", mode); return 0;
    }
    // The two walls of light on the way through the map (EMEVD 11010090): solid and drawn, crossed once with clip 7410 from
    // the side it is met on, then gone for good; the other side of the second one works too.
    static int light(GameRuntime& r) {
        auto& m = r.map_; auto& p = r.persistent_.progression;
        struct Wall { const char* part; uint32_t effect, done; Vec3 from, to; };
        // Region centres 1012600/1012601 and 1012603/1012602 (MSB, runtime axes), done = 11010090 + slot.
        const Wall walls[] = {{"o1419_0000", 1011701, 11010090, {-49.49f, -21.8f, 33.88f}, {-50.4f, -21.9f, 31.95f}},
                              {"o1416_0000", 1011703, 11010091, {0.75f, 27.5f, -37.08f}, {2.8f, 27.6f, -37.08f}}};
        const auto shown = [&](uint32_t effect) {
            RuntimeFrame f; r.map_module_.get().prepareVisuals(r, f);
            for (unsigned i = 0; i < f.fog_gates.count; ++i) if (f.fog_gates.instances[i].entity == effect) return f.fog_gates.instances[i].enabled;
            return false;
        };
        for (const Wall& w : walls) {
            int part = -1; const auto& c = *m.world.data();
            for (uint32_t k = 0; k < c.part_count; ++k) if (!std::strcmp(c.parts[k].name, w.part)) part = int(k);
            const Vec3 way = w.to - w.from; const float yaw = std::atan2(-way.x, -way.z); // forward is -z at yaw 0
            stand(r, w.from, yaw); sealStep(r); sealStep(r);
            std::printf("%s part=%d enabled=%d shown=%d prompt=%s feet=%.2f %.2f %.2f\n", w.part, part, part >= 0 && m.world.partEnabled(part),
                        shown(w.effect), m.script_hint ? m.script_hint : "-", r.player.position().x, r.player.position().y, r.player.position().z);
            REQUIRE(part >= 0 && m.world.partEnabled(part) && shown(w.effect) && !p.flag(w.done) && m.script_hint);
            r.player.heal(r.player.maxHealth()); step(r, KEY_B, 1.f / 30); releaseResidencyGpu(&m.actors, &r.renderer);
            bool walked = false;
            for (unsigned k = 0; k < 150; ++k) { sealStep(r); walked |= r.player.actionClipId() == 7410; }
            const Vec3 at = r.player.position(); const float along = dot(at - w.from, way) / dot(way, way);
            std::printf("%s after: feet=%.2f %.2f %.2f along=%.2f walked=%d enabled=%d shown=%d flag=%d\n", w.part, at.x, at.y, at.z, along,
                        walked, m.world.partEnabled(part), shown(w.effect), p.flag(w.done));
            REQUIRE(walked && along > .6f && r.player.grounded() && !m.world.partEnabled(part) && !shown(w.effect) && p.flag(w.done));
        }
        r.shutdown(); std::puts("light PASS"); return 0;
    }
    // The player's own moves by the pad: the running jump (MoveParam.dashEscapeF, clip 900: 6 m along the ground, a roll
    // at the end, 30 stamina, no second one before the clip lets go) and the strike out of a fall.
    // Where the player starts and where the characters of the map stand.
    static std::vector<Vec3> places(GameRuntime& r) {
        std::vector<Vec3> at{r.player.position()}; auto& a = r.map_.actors;
        for (int i = 0; i < a.actor_count; ++i) {
            if (a.actors[i].entity_id == 1010400) continue;  // the crystal lizard sits inside a barrel (event 11015130)
            SurfaceHit hit; const Vec3 p = a.actors[i].home;
            if (r.gameplayCollision().groundSupport(p + Vec3(0, .5f, 0), 1.5f, .3f, &hit)) at.push_back(hit.point);
        }
        return at;
    }
    // Jump after jump into whatever stands around, in sixteen directions from each of those places: no way through a wall, no
    // climb a step would not give, and never hung up in the air.
    static int hops(GameRuntime& r) {
        const auto& world = r.gameplayCollision(); const float dt = 1.f / 60; const auto at = places(r);
        unsigned jumps = 0, through = 0, climbs = 0, hung = 0;
        for (const Vec3& from : at) for (int k = 0; k < 16; ++k) {
            const float yaw = k * .392699f; r.player.setStart(from, yaw, &world);
            float air = 0; Vec3 last = r.player.position(), rest = last; bool bad = false;
            for (int t = 0; t < 420 && !bad; ++t) {
                PlayerInput in; in.move_z = 1; in.run = true; in.jump = t > 30 && t % 8 == 0;
                if (t % 60 == 0) r.player.heal(r.player.maxHealth());
                const bool was = r.player.leaping(); r.player.update(in, yaw, dt, &world);
                jumps += !was && r.player.leaping();
                const Vec3 now = r.player.position(); SurfaceHit hit; const Vec3 up(0, .9f, 0), step = now - last; const float far = length(step);
                if (far > 1e-3f && world.raycast(last + up, step * (1 / far), far, &hit) && hit.normal.y < .5f) {
                    ++through; bad = true;
                    std::printf("hops through a wall at %.2f %.2f %.2f, from %.1f %.1f %.1f yaw %.2f\n", now.x, now.y, now.z, from.x, from.y, from.z, yaw);
                }
                if (now.y > last.y + .45f) { // more than a step in one tick; stairs rise by their treads
                    ++climbs; bad = true;
                    std::printf("hops climbed %.2f m at %.2f %.2f %.2f, from %.1f %.1f %.1f yaw %.2f\n", now.y - last.y, now.x, now.y, now.z, from.x, from.y, from.z, yaw);
                }
                if (r.player.grounded() || length(now - rest) > .25f) { air = 0; rest = now; } else air += dt;
                if (air > 1.5f) { // the leap itself holds its height for .57 s
                    ++hung; bad = true;
                    std::printf("hops hung at %.2f %.2f %.2f, from %.1f %.1f %.1f yaw %.2f\n", now.x, now.y, now.z, from.x, from.y, from.z, yaw);
                }
                if (from.y - now.y > 30) break;
                last = now;
            }
        }
        std::printf("hops places=%zu jumps=%u through=%u climbs=%u hung=%u\n", at.size(), jumps, through, climbs, hung);
        REQUIRE(jumps > 1000 && !through && !climbs && !hung);
        r.shutdown(); std::puts("hops PASS"); return 0;
    }
    static int moves(GameRuntime& r) {
        auto& p = r.persistent_.progression; const float dt = 1.f / 30;
        const auto frame = [&](uint32_t down, uint32_t held, float stick) {
            static unsigned tick = 500000;
            runtime_hid_host::down = down; runtime_hid_host::held = down | held; runtime_hid_host::up = 0;
            runtime_hid_host::circle = {0, short(stick * 156)};
            runtime_hid_host::advance(dt); r.frame = ++tick; GameRuntime::Frame f;
            REQUIRE(r.pollInput(f)); REQUIRE(r.updatePlayer(f)); r.prepareView(f); r.updateCombat(f);
            releaseResidencyGpu(&r.map_.actors, &r.renderer);
        };
        Vec3 at; float best = -1, yaw = 0;
        const auto homes = places(r);
        for (const Vec3& home : homes) for (int k = 0; k < 32 && best < 15; ++k) { // the longest level way ahead
            const float a = float(k) * .19635f; const Vec3 way(-std::sin(a), 0, -std::cos(a)), from = home + way * 1.5f; float free = 0;
            bool met = false; // somebody stands on it
            for (const Vec3& h : homes) {
                const Vec3 off = h - from; const float along = dot(off, way);
                met |= along > -.5f && along < 16 && length(off - way * along) < 1.5f;
            }
            if (met) continue;
            for (; free < 16; free += .5f) {
                Vec3 q = from + way * free + Vec3(0, .02f, 0); const Vec3 asked = q; SurfaceHit hit;
                if (r.gameplayCollision().resolveCapsule(&q, .3f, 1.7f) && length(q - asked) > .05f) break;
                if (!r.gameplayCollision().groundSupport(q + Vec3(0, .3f, 0), .8f, .3f, &hit) || std::fabs(hit.point.y - from.y) > .2f) break;
            }
            if (free > best) { best = free; yaw = a; at = from; }
        }
        stand(r, at, yaw);
        std::printf("moves at %.1f %.1f %.1f, %.1f m free\n", at.x, at.y, at.z, best); REQUIRE(best >= 12);
        r.player.setStart(at, yaw, &r.gameplayCollision()); r.follow.reset(r.player.position(), yaw, &r.cameraCollision());
        const auto run = [&](float seconds) { for (int k = 0; k < int(seconds * 30); ++k) frame(0, KEY_A, 1); };
        for (int i = 0; i < r.map_.actors.actor_count; ++i) r.map_.actors.actors[i].visit_enabled = false; // nobody in the way
        frame(0, 0, 0);     // keys count only after a frame without any: the layout has just changed
        frame(KEY_A, 0, 1); // the button counts from the frame it goes down
        for (int k = 0; k < 8 && r.player.state() != CharacterState::Running; ++k) run(.2f);
        std::printf("moves state=%d speed=%.2f stamina=%.0f\n", int(r.player.state()), r.player.speed(), r.player.stamina());
        std::printf("moves input: tracking=%d held=%.2f since=%.2f\n", int(r.b_tracking), r.b_held_time, r.since_run_input);
        REQUIRE(r.player.state() == CharacterState::Running);
        frame(0, 0, 1); const float before = r.player.stamina();
        unsigned pressed = 0; for (; pressed < 6 && !r.player.leaping(); ++pressed) frame(pressed % 2 ? 0 : KEY_A, 0, 1);
        const Vec3 start = r.player.position(); REQUIRE(r.player.leaping() && r.player.evadeClipId() == 900);
        std::printf("moves jump cost=%.1f\n", before - r.player.stamina());
        float safe = 0, high = 0, wide = 0, again = -1; const float t0 = r.player.stateTime(); int leaps = 1; float t = t0;
        for (int k = 0; k < 75; ++k) { // B again and again, as a player who hops along does
            const float last = r.player.stateTime(); const bool was = r.player.leaping();
            frame(k % 2 ? 0 : KEY_A, 0, 1); t += dt;
            if (r.player.leaping() && (!was || r.player.stateTime() < last)) { ++leaps; if (again < 0) again = t; }
            if (leaps == 1 && r.player.leaping()) { safe += r.player.invulnerable() ? dt : 0; wide = length(r.player.position() - start); }
            high = std::fmax(high, r.player.position().y - start.y);
        }
        std::printf("moves jump went %.2f m, rose %.2f m, safe %.2f s, next evade after %.2f s, leaps=%d\n", wide, high, safe, again, leaps);
        REQUIRE(wide > 5.f && high < .35f && safe > .28f && safe < .4f && (again < 0 || again > 1.2f));
        // A strike out of a fall, with each weapon class a new character can hold. The game has no such clip for
        // katanas and thrusting swords (KB 64, 407): those keep falling.
        const uint32_t held = p.weapon(); unsigned struck = 0, tried = 0;
        for (uint32_t weapon : {held, 100000u, 200000u, 300000u, 400000u, 700000u, 750000u, 800000u, 1000000u, 1100000u, 1450000u}) {
            if (weapon != held && (!p.add(inventoryKey(ItemKind::Weapon, weapon), 1) || !p.equip(EquipmentSlot::RightHand1, weapon))) continue;
            ++tried; stand(r, at, yaw); for (int k = 0; k < 90; ++k) { frame(0, 0, 0); r.streamWeaponPacks(); r.commitWeaponPacks(); } // as the main loop does
            r.player.setStart(at + Vec3(0, 7, 0), yaw, &r.gameplayCollision()); r.player.heal(r.player.maxHealth());
            bool air = false; uint32_t clip = 0; const char* why = "-";
            for (int k = 0; k < 40 && !r.player.grounded(); ++k) {
                frame(k == 6 ? KEY_R : 0, 0, 0);
                if (r.player.fallingAction()) { air = true; clip = r.player.actionClipId(); }
                else if (r.map_.actors.player_admission) why = r.map_.actors.player_admission;
            }
            std::printf("moves fall weapon=%u strike=%d clip=%u refused=%s\n", unsigned(weapon), air, unsigned(clip), why); struck += air;
        }
        std::printf("moves %u of %u weapons strike out of a fall\n", struck, tried); REQUIRE(struck == tried && tried > 3);
        r.shutdown(); std::puts("moves PASS"); return 0;
    }
    // A second in place, with the player's motion packs streamed as the main loop does: the pull clips come near a door.
    static void settle(GameRuntime& r) {
        for (int k = 0; k < 30; ++k) { sealStep(r); r.streamWeaponPacks(); r.commitWeaponPacks(); }
    }
    // The lever o1200_1001 raises the gate o1201_1001 for good (EMEVD 11010621), an open door is used from the side it
    // swings to as well (o1313_0000: only that side has a floor), and what no ObjAct names asks for nothing (o1290).
    static int gate(GameRuntime& r) {
        auto& m = r.map_; auto& a = m.actors; auto& p = r.persistent_.progression;
        const auto door = [&](const char* name) {
            for (uint32_t i = 0; i < a.doors.count(); ++i) if (!std::strcmp(a.world.name(a.doors.handle(int(i))), name)) return int(i);
            return -1;
        };
        REQUIRE(m.side_gate.present && door("o1200_1001") >= 0 && door("o1201_1001") >= 0);
        const Vec3 through(19.f, 10.6f, 21.9f);
        const auto blocked = [&] {
            CollisionHit hit; const Vec3 way(std::sin(-1.0471976f), 0, std::cos(-1.0471976f));
            return m.col_query.raycast(through - way * 1.5f, way, 3.f, {}, &hit) && int(hit.surface.part) == m.side_gate.collision_part;
        };
        DoorAction use; REQUIRE(a.doors.action(door("o1200_1001"), &use));
        stand(r, use.stand + Vec3(0, .2f, 0), std::atan2(-use.facing.x, -use.facing.z));
        for (int k = 0; k < 6; ++k) sealStep(r);
        std::printf("gate lever hint=%d blocked=%d\n", m.side_gate.hint, blocked());
        REQUIRE(m.side_gate.hint && !m.parish_gate.hint && blocked());
        step(r, KEY_B, 1.f / 30); releaseResidencyGpu(&a, &r.renderer);
        for (unsigned k = 0; k < 240; ++k) sealStep(r);
        std::printf("gate up flag=%d blocked=%d hint=%d\n", p.flag(parish_gate::kSideOpen), blocked(), m.side_gate.hint);
        REQUIRE(p.flag(parish_gate::kSideOpen) && !blocked() && !m.side_gate.hint && !m.side_gate.moving);
        const int pull = door("o1313_0000"); const Vec3 inside(24.f, -15.f, 102.9f);
        const float* mn = m.coll.parts[a.doors.collisionPart(pull)].aabb_min; const float* mx = m.coll.parts[a.doors.collisionPart(pull)].aabb_max;
        const Vec3 middle(.5f * (mn[0] + mx[0]), mn[1], .5f * (mn[2] + mx[2]));
        const Vec3 way = middle - inside; DoorAction drawn; REQUIRE(a.doors.action(pull, inside, &drawn));
        std::printf("pull stand point %.2f %.2f %.2f\n", drawn.stand.x, drawn.stand.y, drawn.stand.z);
        stand(r, drawn.stand + Vec3(0, .2f, 0), std::atan2(-way.x, -way.z)); settle(r);
        const Vec3 at = r.player.position();
        std::printf("pull hint=%d door=%d push=%d at %.2f %.2f %.2f, %.2f m from the stand point\n", a.door_hint, pull,
                    a.doors.pushSide(pull, at), at.x, at.y, at.z, a.doors.pullDistance(at));
        REQUIRE(a.door_hint == pull && !a.doors.pushSide(pull, r.player.position()));
        r.player.heal(r.player.maxHealth()); step(r, KEY_B, 1.f / 30); releaseResidencyGpu(&a, &r.renderer);
        REQUIRE(r.player.actionClipId() == 7112);
        for (unsigned k = 0; k < 150; ++k) sealStep(r);
        REQUIRE(a.doors.state(pull) == DoorState::Open);
        unsigned bare = 0;
        for (uint32_t i = 0; i < a.doors.count(); ++i) {
            CharTransform t;
            if (WorldObjectPolicy::object(world_maps::Burg, a.world.name(a.doors.handle(int(i)))) || !a.world.getTransform(a.doors.handle(int(i)), &t)) continue;
            ++bare;
            for (int k = 0; k < 16; ++k) {
                const float yaw = k * .392699f; const Vec3 ahead(-std::sin(yaw), 0, -std::cos(yaw));
                REQUIRE(a.doors.findInteractable(t.position - ahead, ahead) != int(i));
            }
        }
        std::printf("gate %u door-like objects without an action ask for nothing\n", bare); REQUIRE(bare);
        r.shutdown(); std::puts("gate PASS"); return 0;
    }
    // The one-way door o1314_0000 (ObjActParam 1314, effect 4150): EMEVD 11010150 gives the effect in region 1012401, so
    // it stays shut from 1012400 and opens for good from the other side. Region centres: MSB, runtime axes.
    static int side(GameRuntime& r) {
        auto& m = r.map_; auto& p = r.persistent_.progression;
        const Vec3 shut(-6.6f, -9.6f, 103.39f), open(-5.5f, -9.6f, 104.5f), middle = (shut + open) * .5f;
        const auto use = [&](const Vec3& from) {
            const Vec3 way = middle - from; stand(r, from, std::atan2(-way.x, -way.z)); settle(r);
            const int door = m.actors.door_hint;
            const Vec3 at = r.player.position();
            std::printf("side from %.2f %.2f %.2f door=%s\n", at.x, at.y, at.z, door >= 0 ? m.actors.world.name(m.actors.doors.handle(door)) : "-");
            REQUIRE(door >= 0 && !std::strcmp(m.actors.world.name(m.actors.doors.handle(door)), "o1314_0000"));
            r.player.heal(r.player.maxHealth()); step(r, KEY_B, 1.f / 30); releaseResidencyGpu(&m.actors, &r.renderer);
            for (unsigned k = 0; k < 150; ++k) sealStep(r);
            std::printf("side flag=%d state=%d\n", p.flag(11010160), int(m.actors.doors.state(door)));
            return m.actors.doors.state(door) == DoorState::Open;
        };
        REQUIRE(!use(shut) && !p.flag(11010160));
        REQUIRE(use(open) && p.flag(11010160));
        r.shutdown(); std::puts("side PASS"); return 0;
    }
public:
    // A fight along the eaves (fixture: the player is healed and moved from place to place): whoever leaves the roof dies
    // of it, and none is left falling. Prints what carried each one off.
    static int eaves(GameRuntime& r) {
        auto& A = r.map_.actors;
        fogWalk(r); lotArena(r);
        const float xs[] = {4.f, 17.5f, 11.f}, zs[] = {-82.f, -90.f, -100.f, -106.f};
        bool was[2] = {}; unsigned falls = 0, longest = 0, held[2] = {};
        for (unsigned k = 0; k < 30 * 240; ++k) {
            if (k % 240 == 0) { const unsigned n = k / 240; stand(r, Vec3(xs[n % 3], 50.f, zs[n / 3 % 4]), 0.f); }
            sealStep(r);
            for (unsigned i = 0; i < 2; ++i) {
                auto& g = A.gargoyles[i]; const bool now = g.boss.falling() && !g.dead; const Vec3 at = g.boss.feet();
                if (now && !was[i]) { ++falls; std::printf("EAVES t=%.1f gargoyle %u falls at (%.2f %.2f %.2f) clip %lu state %s player (%.1f %.1f)\n", k / 30.f, i, at.x, at.y, at.z,
                    (unsigned long)g.boss.clipState().anim_id, asylumDemonStateName(g.controller.state()), r.player.position().x, r.player.position().z); }
                if (was[i] && !now) std::printf("EAVES gargoyle %u stops at %.2f %.2f %.2f dead %u\n", i, at.x, at.y, at.z, unsigned(g.dead));
                held[i] = now ? held[i] + 1 : 0; longest = std::max(longest, held[i]); was[i] = now;
            }
            if (A.gargoyles[0].dead && A.gargoyles[1].dead) break;
        }
        std::printf("EAVES falls %u, longest %.1f s, dead %u %u, defeated %u\n", falls, longest / 30.f, unsigned(A.gargoyles[0].dead),
                    unsigned(A.gargoyles[1].dead), unsigned(r.persistent_.progression.flag(gs::kDefeated)));
        REQUIRE(longest < 30 * 9);
        // Past the eaves, whatever carried them there: each dies of it, and the fight is won.
        for (unsigned i = 0; i < 2; ++i) {
            auto& g = A.gargoyles[i];
            if (g.dead) continue;
            for (unsigned k = 0; k < 900 && g.controller.state() == AsylumDemonState::Standby; ++k) sealStep(r);
            for (unsigned k = 0; k < 300 && g.controller.state() == AsylumDemonState::Entrance; ++k) sealStep(r);
            g.boss.setPlacement(Vec3(1.0f, 47.f, i ? -88.f : -91.f), 0.f);
            unsigned k = 0;
            for (; k < 30 * 12 && !g.dead; ++k) sealStep(r);
            std::printf("EAVES gargoyle %u off the roof: dead %u after %.1f s at y %.1f shown %u\n", i, unsigned(g.dead), k / 30.f, g.boss.feet().y, unsigned(A.world.visible(g.boss.handle())));
            REQUIRE(g.dead);
        }
        for (unsigned k = 0; k < 30 * 8; ++k) sealStep(r);
        REQUIRE(r.persistent_.progression.flag(gs::kDefeated));
        REQUIRE(!A.world.visible(A.gargoyles[0].boss.handle()) && !A.world.visible(A.gargoyles[1].boss.handle()));
        r.shutdown(); std::puts("eaves PASS"); return 0;
    }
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
        const bool tail_mode = !std::strcmp(mode, "tail_cut_awards_axe") || !std::strcmp(mode, "tail_after_death_none") ||
                               !std::strcmp(mode, "second_gargoyle_tail_immune") || !std::strcmp(mode, "reload_keeps_cut") ||
                               !std::strcmp(mode, "inventory_full_retries") || !std::strcmp(mode, "tail_victory_frees_c5352") ||
                               !std::strcmp(mode, "tail_full_victory_reload") || !std::strcmp(mode, "tail_no_instance_once");
        const bool lot_mode = !std::strcmp(mode, "death_roll_once") || !std::strcmp(mode, "victory_lot_after_5s") ||
                              !std::strcmp(mode, "victory_lot_lost_on_reload") || !std::strcmp(mode, "death_lot_capacity_retries") ||
                              !std::strcmp(mode, "victory_lot_survives_death");
        const bool music_mode = !std::strcmp(mode, "music_starts_with_ai") || !std::strcmp(mode, "music_after_death") ||
                                !std::strcmp(mode, "taurus_music_kept") || !std::strcmp(mode, "music_old_bundle");
        const bool wind_mode = !std::strcmp(mode, "roof_wind_gated");
        const bool seal_mode = !std::strcmp(mode, "arena_seal_sleeps_parish") || !std::strcmp(mode, "arena_unseal_wakes") ||
                               !std::strcmp(mode, "arena_seal_settled_keys") ||
                               !std::strcmp(mode, "arena_death_unseals") || !std::strcmp(mode, "no_seal_outside_fight") ||
                               !std::strcmp(mode, "arena_seal_pinned_unit");
        const bool sealed_fight = seal_mode && std::strcmp(mode, "no_seal_outside_fight");
        // Fixture: the fog walk (11015390) and the battle region (11015393) already happened.
        if (tail_mode || lot_mode || music_mode || wind_mode || sealed_fight) REQUIRE(p.setFlag(gs::kFogWalked) && p.setFlag(gs::kBattle));
        m.lifecycle_.begin(); std::strcpy(m.map_id_, c.map);
        REQUIRE(r.loadScene()); r.initializeActors(); REQUIRE(r.initializePlayer());
        auto& A = m.actors;
        if (!std::strcmp(mode, "taurus-side")) return taurusSide(r);
        if (!std::strcmp(mode, "tower")) return tower(r);
        if (!std::strcmp(mode, "light")) return light(r);
        if (!std::strcmp(mode, "side")) return side(r);
        if (!std::strcmp(mode, "gate")) return gate(r);
        if (!std::strcmp(mode, "hops")) return hops(r);
        if (!std::strcmp(mode, "moves")) return moves(r);
        if (!std::strcmp(mode, "church")) return church(r);
        if (!std::strcmp(mode, "bell")) return bell(r, persistent);
        if (!std::strcmp(mode, "tail_sizes")) return tailSizes(r);
        REQUIRE(A.gargoyle_model >= 0 && A.gargoyles[0].bound && A.gargoyles[1].bound && A.gargoyle_statue.active());
        REQUIRE(m.gargoyle_barriers.count() == 2);
        if (!std::strcmp(mode, "eaves")) return eaves(r);
        if (seal_mode) return seal(owner, persistent, mode);
        if (!std::strcmp(mode, "arena_models_sleep")) return arenaModels(r);
        const int entry = m.gargoyle_barriers.part(gs::kEntryFog), exit = m.gargoyle_barriers.part(gs::kExitFog);
        REQUIRE(entry >= 0 && exit >= 0 && m.world.partEnabled(entry) && m.world.partEnabled(exit));
        // EMEVD 11010000 before the swap: statue on the tower, 1010800 disabled, 1010801 perched (7000).
        REQUIRE(A.world.visible(A.gargoyle_statue.handle()) && !A.world.visible(A.gargoyles[0].boss.handle()));
        REQUIRE(A.world.visible(A.gargoyles[1].boss.handle()) && A.gargoyles[1].boss.clipState().anim_id == gs::kStandbyClip);
        REQUIRE(A.gargoyles[1].controller.hp() == gs::kSecondStartHp && A.gargoyles[1].controller.maxHp() == kGargoyleHp);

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
        if (!std::strncmp(mode, "breath_", 7) || !std::strcmp(mode, "flame_slots_capped")) return breath(r, mode, frame, place);
        if (tail_mode) return tail(owner, app, persistent, mode);
        if (lot_mode) return lots(owner, app, persistent, mode);
        if (music_mode) return music(owner, app, persistent, mode);
        if (wind_mode) return roofWind(owner, app, persistent);
        // Fog walk: the source anchor box 1012998 facing the wall (forward is -z at yaw 0). "near"
        // starts at the region's wall side, where the capsule already touches the doorway sill.
        const bool near = !std::strcmp(mode, "near");
        place(Vec3(17.34f, 47.9f, near ? -73.85f : -72.9f), 0.f);
        frame(0, 1.f / 60);
        std::printf("fog anchor feet=(%.4f %.4f %.4f) hint=%u\n", r.player.position().x, r.player.position().y,
                    r.player.position().z, unsigned(A.taurus_fog_hint));
        REQUIRE(A.taurus_fog_hint);
        frame(KEY_B, 1.f / 60);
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
        for (unsigned i = 0; i < 900; ++i) { r.player.heal(r.player.maxHealth()); frame(0, 1.f / 30); }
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
        REQUIRE(!applyPlayerDamageToAsylumDemon(first.controller, first.boss, kGargoyleHp * .45f));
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
