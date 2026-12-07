#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "engine/anim/character.h"
#include "engine/scene/scene.h"
#include "gameplay/cutscene/remo_actor_playback.h"
#include "gameplay/cutscene/remo_pose_bits.h"
#include "gameplay/cutscene/cutscene_camera_diagnostic.h"
#include "visuals/visual_zone.h"

using namespace ds;
using namespace ds::gameplay;
namespace fs = std::filesystem;
namespace {
unsigned checks = 0;
#define CHECK(c) do { ++checks; if (!(c)) { std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #c); std::exit(1); } } while (0)
std::map<void*, size_t> allocations;
size_t used = 0, peak = 0, calls = 0, capacity = SIZE_MAX;
bool reject = false;
void* allocate(size_t n) {
    ++calls;
    if (reject || n > capacity - used) return nullptr;
    void* p = std::malloc(n);
    if (p) { allocations[p] = n; used += n; peak = std::max(peak, used); }
    return p;
}
void release(void* p) {
    if (!p) return;
    const auto it = allocations.find(p); CHECK(it != allocations.end());
    used -= it->second; allocations.erase(it); std::free(p);
}
std::vector<uint8_t> read(const fs::path& path) {
    FILE* f = std::fopen(path.c_str(), "rb"); CHECK(f);
    CHECK(!std::fseek(f, 0, SEEK_END)); const long size = std::ftell(f); CHECK(size > 0);
    std::rewind(f); std::vector<uint8_t> bytes(size);
    CHECK(std::fread(bytes.data(), 1, bytes.size(), f) == bytes.size()); std::fclose(f); return bytes;
}
bool sameRoot(const CharTransform& a, const CharTransform& b) {
    return !std::memcmp(&a.position.x, &b.position.x, sizeof(float)) &&
           !std::memcmp(&a.position.y, &b.position.y, sizeof(float)) &&
           !std::memcmp(&a.position.z, &b.position.z, sizeof(float)) &&
           !std::memcmp(a.rotation, b.rotation, sizeof(a.rotation)) &&
           !std::memcmp(&a.scale, &b.scale, sizeof(float));
}
void compare(const RemoActorPlayback& raw, const RemoActorPlayback& packed, float time,
             std::vector<Mat34>& a, std::vector<Mat34>& b) {
    CharTransform ra{}, rb{};
    CHECK(raw.sample(time, &ra, a.data(), uint32_t(a.size())));
    CHECK(packed.sample(time, &rb, b.data(), uint32_t(b.size())));
    CHECK(sameRoot(ra, rb)); CHECK(!std::memcmp(a.data(), b.data(), a.size() * sizeof(Mat34)));
}
}  // namespace

int main(int argc, char** argv) {
    // Exercise every bit width, word-crossing position, zero and all-one delta,
    // final packed word and unsigned wrap boundary without float arithmetic.
    for (uint32_t bits = 0; bits <= 32; ++bits) {
        const uint32_t mask = bits == 32 ? UINT32_MAX : (uint32_t(1) << bits) - 1;
        const uint32_t count = 137;
        const size_t bytes = ((size_t(bits) * count + 31) / 32) * 4;
        std::vector<uint8_t> buffer(bytes + 8, 0);
        std::fill(buffer.end() - 8, buffer.end(), 0xA5);
        const remo_pose_bits::Channel channel{UINT32_MAX - mask, 0, bits};
        std::vector<uint32_t> expected(count);
        uint32_t rng = 12345;
        for (uint32_t i = 0; i < count; ++i) {
            rng = rng * 1664525u + 1013904223u;
            const uint32_t delta = i == 0 ? 0 : i == count - 1 ? mask : rng & mask;
            expected[i] = channel.base + delta;
            remo_pose_bits::write(buffer.data(), channel, i, expected[i]);
        }
        for (uint32_t i = 0; i < count; ++i) CHECK(remo_pose_bits::read(buffer.data(), channel, i) == expected[i]);
        for (size_t i = bytes; i < buffer.size(); ++i) CHECK(buffer[i] == 0xA5);
        CHECK(remo_pose_bits::width(mask) == bits);
    }
    CHECK(argc == 2 || argc == 4);
    const fs::path map(argv[1]);
    std::vector<fs::path> files;
    for (const auto& file : fs::directory_iterator(map))
        if (file.path().extension() == ".dca" && file.path().filename().string().find("cutscene_180101") == 0)
            files.push_back(file.path());
    std::sort(files.begin(), files.end()); CHECK(files.size() == 11);
    struct Model {
        CharacterData data{};
        ~Model() { freeCharacter(&data); }
    };
    std::map<std::string, std::unique_ptr<Model>> models;
    std::vector<std::unique_ptr<RemoActorPlayback>> live;
    size_t original_total = 0, compact_total = 0, samples_compared = 0;
    for (const auto& path : files) {
        const auto source = read(path);
        dsf::CutsceneActorHeader header{}; std::memcpy(&header, source.data(), sizeof(header));
        std::vector<dsf::CutsceneActorTrack> tracks(header.actor_count);
        std::memcpy(tracks.data(), source.data() + sizeof(header), tracks.size() * sizeof(tracks[0]));
        const std::string model_name(tracks[0].model_name);
        if (!models.count(model_name)) {
            auto model = std::make_unique<Model>();
            const auto dsa = map / (model_name[0] == 'o' ? "objs" : "chars") / model_name / (model_name + ".dsa");
            CHECK(loadCharacter(dsa.c_str(), &model->data) == LoadError::None);
            models[model_name] = std::move(model);
        }
        const CharacterData* model = &models.at(model_name)->data;
        RemoActorPlayback raw;
        auto packed = std::make_unique<RemoActorPlayback>(allocate, release);
        CHECK(raw.loadData(source.data(), source.size(), tracks[0].cut_id, tracks[0].entity_id, model));
        CHECK(packed->loadData(source.data(), source.size(), tracks[0].cut_id, tracks[0].entity_id, model));
        const size_t before = packed->residentBytes();
        std::vector<Mat34> a(model->bone_count), b(model->bone_count);
        reject = true; CHECK(!packed->compactLossless()); reject = false;
        CHECK(packed->residentBytes() == before && packed->loaded());
        compare(raw, *packed, 0, a, b);
        CHECK(packed->compactLossless()); CHECK(packed->residentBytes() < before);
        const auto allocation_calls = calls;
        CHECK(packed->compactLossless()); CHECK(calls == allocation_calls);
        for (const auto& track : tracks) {
            CHECK(raw.select(track.cut_id, track.entity_id, model));
            CHECK(packed->select(track.cut_id, track.entity_id, model));
            CHECK(packed->sampleCount() == track.sample_count && packed->boneCount() == track.bone_count);
            CHECK(!std::strcmp(raw.rootName(), packed->rootName()));
            const size_t stride = sizeof(dsf::CutsceneActorRootSample) + size_t(track.bone_count) * sizeof(dsf::CutsceneActorPoseSample);
            float previous = 0;
            for (uint32_t i = 0; i < track.sample_count; ++i) {
                dsf::CutsceneActorRootSample root{};
                std::memcpy(&root, source.data() + track.sample_offset + i * stride, sizeof(root));
                compare(raw, *packed, root.time, a, b); ++samples_compared;
                if (i) { compare(raw, *packed, (previous + root.time) * 0.5f, a, b); ++samples_compared; }
                previous = root.time;
            }
            compare(raw, *packed, -0.1f, a, b); compare(raw, *packed, track.end_time + 0.1f, a, b);
            CharTransform root{};
            CHECK(!packed->sample(std::numeric_limits<float>::quiet_NaN(), &root, b.data(), uint32_t(b.size())));
        }
        CHECK(calls == allocation_calls); // select/sample/idempotent packing allocate nothing
        if (tracks[0].bone_count == 0 && tracks.size() > 1) {
            // Empty bone ranges are legal; overlapping nonempty root samples remain illegal.
            auto malformed = source;
            auto overlap = tracks[0];
            overlap.cut_id = tracks[1].cut_id;
            std::memcpy(malformed.data() + sizeof(header) + sizeof(overlap), &overlap, sizeof(overlap));
            auto changed_header = header;
            changed_header.payload_crc32 = ds::crc32(malformed.data() + sizeof(header), uint32_t(malformed.size() - sizeof(header)));
            std::memcpy(malformed.data(), &changed_header, sizeof(changed_header));
            RemoActorPlayback invalid(allocate, release);
            CHECK(!invalid.loadData(malformed.data(), malformed.size(), tracks[0].cut_id, tracks[0].entity_id, model));
            CHECK(!invalid.loaded() && !invalid.compactLossless());
        }
        if (tracks[0].bone_count && path.filename() == "cutscene_180101.dca") {
            // A tiny valid clip may cost more with channel descriptors. Keep it raw
            // without attempting an allocation, and preserve sampling/cleanup.
            auto tiny_header = header; tiny_header.actor_count = 1;
            tiny_header.table_offset = sizeof(header) + sizeof(dsf::CutsceneActorTrack);
            auto tiny_track = tracks[0]; tiny_track.sample_count = 1; tiny_track.bone_count = 2;
            tiny_track.start_tick = tiny_track.end_tick = 0; tiny_track.start_time = tiny_track.end_time = 0;
            tiny_track.bone_offset = tiny_header.table_offset;
            tiny_track.sample_offset = tiny_track.bone_offset + tiny_track.bone_count * sizeof(dsf::CutsceneActorBone);
            tiny_header.file_size = tiny_track.sample_offset + sizeof(dsf::CutsceneActorRootSample) +
                                    tiny_track.bone_count * sizeof(dsf::CutsceneActorPoseSample);
            std::vector<uint8_t> tiny(tiny_header.file_size);
            std::memcpy(tiny.data() + sizeof(header), &tiny_track, sizeof(tiny_track));
            std::memcpy(tiny.data() + tiny_track.bone_offset, source.data() + tracks[0].bone_offset,
                        tiny_track.bone_count * sizeof(dsf::CutsceneActorBone));
            std::memcpy(tiny.data() + tiny_track.sample_offset, source.data() + tracks[0].sample_offset,
                        sizeof(dsf::CutsceneActorRootSample) + tiny_track.bone_count * sizeof(dsf::CutsceneActorPoseSample));
            tiny_header.payload_crc32 = ds::crc32(tiny.data() + sizeof(header), uint32_t(tiny.size() - sizeof(header)));
            std::memcpy(tiny.data(), &tiny_header, sizeof(tiny_header));
            RemoActorPlayback unchanged(allocate, release), reference;
            CHECK(unchanged.loadData(tiny.data(), tiny.size(), tiny_track.cut_id, tiny_track.entity_id, model));
            CHECK(reference.loadData(tiny.data(), tiny.size(), tiny_track.cut_id, tiny_track.entity_id, model));
            const size_t allocated_before = calls;
            CHECK(!unchanged.compactLossless() && calls == allocated_before && unchanged.residentBytes() == tiny.size());
            compare(reference, unchanged, 0, a, b);
        }
        CHECK(!packed->select(9999, tracks[0].entity_id, model));
        CHECK(packed->select(tracks[0].cut_id, tracks[0].entity_id, model));
        {
            RemoActorPlayback cycle(allocate, release);
            CHECK(cycle.loadData(source.data(), source.size(), tracks[0].cut_id, tracks[0].entity_id, model));
            CHECK(cycle.compactLossless());
            reject = true;
            CHECK(!cycle.loadData(source.data(), source.size(), tracks[0].cut_id, tracks[0].entity_id, model));
            reject = false;
            CHECK(cycle.allocationFailed() && !cycle.loaded() && !cycle.residentBytes());
            CHECK(!cycle.compactLossless());
            CHECK(cycle.loadData(source.data(), source.size(), tracks[0].cut_id, tracks[0].entity_id, model));
            CHECK(cycle.compactLossless());
            CHECK(!cycle.loadData(source.data(), source.size() - 1, tracks[0].cut_id, tracks[0].entity_id, model));
            CHECK(!cycle.loaded() && !cycle.residentBytes());
        }
        original_total += before; compact_total += packed->residentBytes();
        std::printf("%s: %zu -> %zu B; exact source/interpolated poses\n", path.filename().c_str(), before, packed->residentBytes());
        live.push_back(std::move(packed));
    }
    live.clear(); CHECK(allocations.empty() && used == 0);
    // Preserve the previous all-raw startup measurement for comparison.
    capacity = 27u << 20; peak = 0;
    for (const auto& path : files) {
        const auto source = read(path); dsf::CutsceneActorTrack track;
        std::memcpy(&track, source.data() + sizeof(dsf::CutsceneActorHeader), sizeof(track));
        auto playback = std::make_unique<RemoActorPlayback>(allocate, release);
        CHECK(playback->load(path.c_str(), track.cut_id, track.entity_id, &models.at(track.model_name)->data));
        live.push_back(std::move(playback));
    }
    CHECK(used == original_total);
    for (auto& playback : live) CHECK(playback->compactLossless());
    CHECK(used == compact_total); const size_t late_peak = peak;
    live.clear(); CHECK(allocations.empty() && used == 0);
    // Runtime order: map objects, primary Hollow, three extra Hollows, player,
    // Oscar. The same 16 MiB DCA-only pool rejects the late-packing player load
    // and admits all eleven when every owner is packed before the next load.
    // This is a deterministic bounded allocator, not an ARM fragmentation claim.
    const char* order[]={"_o0500_0000","_o8540_0001","_o8540_0002","_o8540_0003",
        "_o8549_0000","","_0010_c2500_0000","_0010_c2500_0006","_0010_c2500_0007",
        "_player","_c0000_0003"};
    capacity=16u<<20;
    for(bool early:{false,true}) {
        peak=0;unsigned admitted=0;
        for(const char* suffix:order) {
            const auto path=map/(std::string("cutscene_180101")+suffix+".dca");
            const auto source=read(path);dsf::CutsceneActorTrack track;
            std::memcpy(&track,source.data()+sizeof(dsf::CutsceneActorHeader),sizeof(track));
            auto playback=std::make_unique<RemoActorPlayback>(allocate,release);
            const bool loaded=playback->load(path.c_str(),track.cut_id,track.entity_id,&models.at(track.model_name)->data);
            if(!loaded) {
                CHECK(!early && admitted==9 && std::strcmp(suffix,"_player")==0);
                CHECK(playback->allocationFailed() && !playback->residentBytes());break;
            }
            if(early)CHECK(playback->compactLossless());
            ++admitted;live.push_back(std::move(playback));
        }
        if(!early){CHECK(admitted==9);live.clear();CHECK(allocations.empty() && used==0);}
        else CHECK(admitted==11 && used==compact_total);
    }
    const size_t startup_peak=peak;CHECK(startup_peak<late_peak);
    std::printf("Startup order: late peak=%zu B, per-owner peak=%zu B, cap=%zu B; player rejection -> all 11 admitted\n",
                late_peak,startup_peak,capacity);
    if (argc == 4) {
        // Replay the physical intro in one bounded pool shared by all packed poses
        // and the actual Scene. Use the measured old 4115 KiB geometry allowance
        // plus reclaimed pose bytes, rounded down to whole MiB (14 MiB here).
        // The retained 2 MiB reserve allows uploads and deferred GPU frees.
        const uint32_t geometry_budget = uint32_t(((4115u * 1024u + original_total - compact_total) >> 20) << 20);
        capacity = compact_total + geometry_budget + (2u << 20);
        struct Backend : SceneBackend {
            std::vector<void*> retired;
            void* allocGeometry(uint32_t n) override { return allocate(n); }
            void freeGeometry(void* p) override { if (p) retired.push_back(p); }
            bool acquireTexture(uint32_t) override { return true; }
            void releaseTexture(uint32_t) override {}
            void finishFrame() { for (void* p : retired) release(p); retired.clear(); }
        } backend;
        unsigned frames = 0, near_fallback_frames = 0, visible_fallback_frames = 0, settled_fallback_frames = 0;
        unsigned fallback_streak = 0, longest_fallback_streak = 0;
        CollisionData collision; CHECK(loadCollision((map / "collision.dsc").c_str(), &collision) == LoadError::None);
        CollisionWorld world; CHECK(world.init(&collision));
        {
            Scene scene; CHECK(scene.open((map / "scene.dsm").c_str(), &backend) == LoadError::None);
            StreamConfig config; config.geometry_budget = geometry_budget;
            config.lod0_radius = scene.data().info->lod1_distance + 16;
            StreamStats stats{};
            CameraSystem cameras; CHECK(cameras.init(2)); const auto camera = cameras.create(); CHECK(camera);
            const auto preview_camera = cameras.create(); CHECK(preview_camera);
            CutsceneCameraDiagnostic diagnostic;
            CHECK(diagnostic.load((map / "cutscene_180101.dcc").c_str(),
                CameraPositionHypothesis::RemoToRuntimeY200ZMirror,
                CameraOrientationHypothesis::XzyWorldAndLocalMirror));
            CHECK(diagnostic.startSequence() && diagnostic.update(0, false, cameras, camera));
            CHECK(diagnostic.time() == 0 && diagnostic.sequenceTime() == 0 && cameras.active() == camera);
            VisParams view, future; view.lod1_distance = scene.data().info->lod1_distance;
            int last_part = -1;
            float preview_refresh = -1; uint32_t preview_cut = ~0u;
            auto setView = [&](const Vec3& eye) {
                view.eye = eye; CameraBasis basis; CHECK(cameras.basis(camera, &basis));
                view.frustum.buildBasis(eye, basis.forward, basis.right, basis.up, cameras.fov(camera),
                                        400.f / 240.f, .15f, view.draw_distance);
                const int part = ds::visuals::visualPartBelow(world, eye, true);
                if (part >= 0) last_part = part;
                view.use_draw_groups = last_part >= 0;
                if (last_part >= 0) std::memcpy(view.draw_groups, collision.parts[last_part].display_groups,
                                               sizeof(view.draw_groups));
            };
            Vec3 initial_eye; CHECK(cameras.position(camera, &initial_eye)); setView(initial_eye);
            config.visibility = &view;
            scene.preload(initial_eye, config, &stats); // actual cut camera, not debug/map spawn
            DrawList draws; CHECK(Scene::allocDrawList(&draws, scene.data().batch_count));
            scene.buildDrawList(view, &draws); CHECK(draws.visible_chunks > 0 && !draws.detail_fallback_chunks);
            std::ifstream profile(argv[2]); CHECK(profile.good()); std::string line; std::getline(profile, line);
            const auto intro_frames = uint32_t(std::stoul(argv[3]));
            while (std::getline(profile, line)) {
                std::stringstream row(line); std::string field; std::vector<std::string> fields;
                while (std::getline(row, field, ',')) fields.push_back(field);
                CHECK(fields.size() >= 24);
                if (std::stoul(fields[0]) >= intro_frames) break;
                const Vec3 eye(std::stof(fields[21]), std::stof(fields[22]), std::stof(fields[23]));
                CHECK(diagnostic.update(std::min(.1f, std::stof(fields[2]) * .001f), false, cameras, camera));
                setView(eye);
                CutsceneCameraPose ahead; float rotation[4];
                const float clock = diagnostic.sequenceTime(); const auto cut = diagnostic.trackId();
                if (clock >= preview_refresh || cut != preview_cut) {
                    CHECK(diagnostic.sampleAhead(.8f, &ahead, rotation));
                    CHECK(diagnostic.sequenceTime() == clock && diagnostic.trackId() == cut && cameras.active() == camera);
                    CHECK(cameras.setPosition(preview_camera, ahead.position) && cameras.setRotation(preview_camera, rotation));
                    CameraBasis preview_basis; CHECK(cameras.basis(preview_camera, &preview_basis));
                    future = view; future.eye = ahead.position; future.draw_distance = view.lod1_distance;
                    future.frustum.buildBasis(future.eye, preview_basis.forward, preview_basis.right, preview_basis.up,
                                              ahead.fov, 400.f/240.f, .15f, future.draw_distance);
                    const int future_part = ds::visuals::visualPartBelow(world, future.eye, true);
                    if (future_part >= 0) {
                        future.use_draw_groups = true;
                        std::memcpy(future.draw_groups, collision.parts[future_part].display_groups, sizeof(future.draw_groups));
                    }
                    preview_refresh = clock + .1f; preview_cut = cut;
                }
                config.prefetch_visibility = &future;
                backend.finishFrame(); scene.updateStreaming(eye, config, &stats);
                CHECK(scene.geometryBytes() <= geometry_budget && !stats.failed_blobs && used <= capacity);
                scene.buildDrawList(view, &draws);
                visible_fallback_frames += draws.detail_fallback_chunks > 0;
                settled_fallback_frames += draws.detail_fallback_chunks > 0 && !stats.loading &&
                                           !stats.loads_this_frame && !stats.unloads_this_frame;
                fallback_streak = draws.detail_fallback_chunks ? fallback_streak + 1 : 0;
                longest_fallback_streak = std::max(longest_fallback_streak, fallback_streak);
                bool missing = false;
                for (uint32_t i = 0; i < scene.data().chunk_count; ++i) {
                    const auto& chunk = scene.data().chunks[i];
                    missing |= chunk.category == dsf::kCatMapPiece && chunk.batch_count &&
                        distanceToAabbSq(eye, chunk.aabb_min, chunk.aabb_max) < 9 &&
                        !scene.blobLoaded(chunk.cell, 0) && scene.blobLoaded(chunk.cell, 1);
                }
                near_fallback_frames += missing; ++frames;
            }
            CHECK(frames == intro_frames && near_fallback_frames == 0 && settled_fallback_frames == 0);
            CHECK(fallback_streak == 0); // no unresolved visible-detail request at the handoff
            Scene::freeDrawList(&draws);
        }
        world.shutdown(); freeCollision(&collision);
        backend.finishFrame(); CHECK(used == compact_total);
        std::printf("Full intro shared-pool replay: %u frames, %u nearby LOD1 fallback frames, geometry %u B, pool cap %zu B\n",
                    frames, near_fallback_frames, geometry_budget, capacity);
        std::printf("Source view/draw groups: %u transient visible-detail fallback frames (longest %u), %u settled failures\n",
                    visible_fallback_frames, longest_fallback_streak, settled_fallback_frames);
    }
    for (auto& playback : live) { playback->shutdown(); playback->shutdown(); CHECK(!playback->compactLossless()); }
    live.clear(); CHECK(allocations.empty() && used == 0);
    std::printf("PASS %u checks; %zu sampled times; source %zu B, packed %zu B; bounded-pool startup peak %zu B\n",
                checks, samples_compared, original_total, compact_total, startup_peak);
}
