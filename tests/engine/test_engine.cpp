// Host tests for the platform-independent engine code. Built with ASan/UBSan (tests/engine/CMakeLists.txt).
//   engine_tests <fixture_dir> [real_map_dir]
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "engine/anim/character.h"
#include "engine/assets/scene_file.h"
#include "engine/camera/free_camera.h"
#include "engine/collision/collision_world.h"
#include "engine/scene/scene.h"

using namespace ds;

void runAnimationTests(const std::string& real, int* checks, int* failures);       // test_animation.cpp
void runCollisionQueryTests(const std::string& fixture, const std::string& real, int* checks,
                            int* failures);  // test_collision_query.cpp
void runNavigationTests(const std::string& real, int* checks, int* failures);      // test_navigation.cpp
void runAgentMotionTests(const char* gameplay_map, int* checks, int* failures);     // test_agent_motion.cpp
void runCameraTests(int* checks, int* failures);                                    // test_camera.cpp
void runCutsceneTests(int* checks, int* failures);                                  // test_cutscene.cpp
void runCutsceneCameraDiagnosticTests(const char* gameplay_map, int* checks, int* failures);
void runCutsceneSoundPlaybackTests(int* checks, int* failures);
void runRemoActorPlaybackTests(const char* gameplay_map, int* checks, int* failures);
void runDoorTests(const char* gameplay_map, int* checks, int* failures);            // test_doors.cpp
void runAudioTests(const char* gameplay_map, int* checks, int* failures);           // test_audio.cpp
void runCombatTests(const char* gameplay_map, int* checks, int* failures);          // test_combat.cpp
void runBossTests(const char* baseline_map, const char* gameplay_map, int* checks, int* failures); // test_boss.cpp
void runProgressionTests(int* checks, int* failures);                               // test_progression.cpp
void runEnemyAiTests(int* checks, int* failures);                                   // test_enemy_ai.cpp
void runAgentMotionTests(const char* gameplay_map, int* checks, int* failures);       // test_agent_motion.cpp
void runAsyncWriterTests(int* checks, int* failures);                                // test_async_writer.cpp
void runProfilerTests(int* checks, int* failures);                                   // test_profiler.cpp
void runCoreTests(int* checks, int* failures);                                       // test_core.cpp
void runCompositeCharacterTests(int* checks, int* failures);                         // test_composite_character.cpp

static int g_failures = 0, g_checks = 0;
#define CHECK(cond)                                                              \
    do {                                                                         \
        g_checks++;                                                              \
        if (!(cond)) {                                                           \
            g_failures++;                                                        \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                        \
    } while (0)

static std::string g_fixture, g_real;
static const char* g_gameplay = nullptr;  // converted gameplay map (animated doors), optional

static std::vector<uint8_t> readFile(const std::string& path) {
    std::vector<uint8_t> d;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return d;
    fseek(f, 0, SEEK_END);
    d.resize(size_t(ftell(f)));
    fseek(f, 0, SEEK_SET);
    if (!d.empty() && fread(d.data(), 1, d.size(), f) != d.size()) d.clear();
    fclose(f);
    return d;
}

static std::string writeTemp(const std::vector<uint8_t>& d, const char* name) {
    std::string path = std::string("/tmp/ds3ds_test_") + name;
    FILE* f = fopen(path.c_str(), "wb");
    if (d.size()) fwrite(d.data(), 1, d.size(), f);
    fclose(f);
    return path;
}

// Mock GPU backend: tracks allocations and texture reference counts.
struct MockBackend : SceneBackend {
    std::map<void*, uint32_t> live;
    std::map<uint32_t, int> refs;
    uint32_t allocs = 0, fail_after = 0xFFFFFFFF;
    void* allocGeometry(uint32_t size) override {
        if (allocs++ >= fail_after) return nullptr;
        void* p = aligned_alloc(16, (size + 15) / 16 * 16);
        live[p] = size;
        return p;
    }
    void freeGeometry(void* p) override {
        CHECK(live.count(p) == 1);
        live.erase(p);
        free(p);
    }
    bool acquireTexture(uint32_t i) override {
        refs[i]++;
        return true;
    }
    void releaseTexture(uint32_t i) override {
        CHECK(refs[i] > 0);
        refs[i]--;
    }
    int totalRefs() const {
        int n = 0;
        for (auto& kv : refs) n += kv.second;
        return n;
    }
};

// Deterministic stand-in for the 3DS reader thread: the job completes after `delay` polls.
struct FakeReader : BlobReader {
    FILE* f = nullptr;
    const SceneData* scene = nullptr;
    uint32_t cell = 0;
    int lod = 0, delay = 3, left = 0;
    uint8_t* dst = nullptr;
    bool busy = false, crc = true;
    LoadError err = LoadError::None;
    uint32_t jobs = 0;
    explicit FakeReader(const std::string& path) { f = fopen(path.c_str(), "rb"); }
    ~FakeReader() override { if (f) fclose(f); }
    bool submit(const SceneData* s, uint32_t c, int l, uint8_t* d, bool check) override {
        if (busy) return false;
        scene = s; cell = c; lod = l; dst = d; crc = check; busy = true; left = delay; jobs++;
        return true;
    }
    void finish() {
        const auto& c = scene->cells[cell];
        err = readAt(f, c.blob_offset[lod], dst, c.blob_size[lod]);
        if (err == LoadError::None && crc && crc32(dst, c.blob_size[lod]) != c.blob_crc32[lod]) err = LoadError::CrcMismatch;
        if (err == LoadError::None) err = validateCellBlob(*scene, cell, lod, dst, c.blob_size[lod], false);
        left = 0;
    }
    int poll() override {
        if (!busy) return -1;
        if (left > 0 && --left > 0) return 0;
        if (left == 0) finish();
        busy = false;
        return err == LoadError::None ? 1 : -1;
    }
    void wait() override { if (busy && left > 0) finish(); }
    LoadError error() const override { return err; }
};

static void test_async_reader_path() {
    MockBackend mb;
    std::string path = g_fixture + "/scene.dsm";
    FakeReader reader(path);
    {
        Scene scene;
        CHECK(scene.open(path.c_str(), &mb, &reader) == LoadError::None);
        StreamConfig cfg;
        cfg.load_radius = cfg.lod0_radius = 200;
        StreamStats st;
        scene.preload(Vec3(0, 2, 0), cfg, &st);
        const SceneData& s = scene.data();
        // The fixture has one always-loaded, exclusively background cell. Its
        // resident full blob supplies every draw; the redundant coarse copy is absent.
        CHECK(st.loaded_blobs[0] == s.cell_count && st.loaded_blobs[1] == s.cell_count - 1);
        CHECK(reader.jobs > 0);
        // Move away and back with jobs in flight: cancellation must not leak or double free.
        cfg.load_radius = 10;
        cfg.lod0_radius = 5;
        for (int i = 0; i < 6; i++) scene.updateStreaming(Vec3(1000, 0, 1000), cfg, &st);
        cfg.load_radius = cfg.lod0_radius = 200;
        for (int i = 0; i < 3; i++) scene.updateStreaming(Vec3(0, 2, 0), cfg, &st);  // leaves a job in flight
        cfg.load_radius = 10;
        cfg.lod0_radius = 5;
        for (int i = 0; i < 20; i++) scene.updateStreaming(Vec3(1000, 0, 1000), cfg, &st);
        cfg.load_radius = cfg.lod0_radius = 200;
        for (int i = 0; i < 200; i++) scene.updateStreaming(Vec3(0, 2, 0), cfg, &st);
        CHECK(st.loaded_blobs[0] == s.cell_count && st.failed_blobs == 0);
        for (int i = 0; i < 2; i++) scene.updateStreaming(Vec3(1000, 0, 1000), cfg, &st);
    }  // close() with a possible job in flight
    CHECK(mb.live.empty() && mb.totalRefs() == 0);
}

static void test_load_fixture() {
    SceneData s;
    LoadError e = loadScene((g_fixture + "/scene.dsm").c_str(), &s);
    CHECK(e == LoadError::None);
    if (e != LoadError::None) return;
    CHECK(s.cell_count == 7 && s.chunk_count == 7 && s.batch_count == 14);
    CHECK(s.material_count == 3 && s.texture_count == 3 && s.env_count == 2 && s.entity_count == 1);
    CHECK(std::strcmp(s.info->map_id, "m99_00_00_00") == 0);
    CHECK(s.info->lod1_distance == 20.0f);
    CHECK(s.materials[1].type == dsf::kMatLightmapBlend2);
    freeScene(&s);
    CHECK(s.meta == nullptr);
}

static void test_missing_files() {
    SceneData s;
    CollisionData c;
    CHECK(loadScene("/nonexistent/scene.dsm", &s) == LoadError::FileNotFound);
    CHECK(loadCollision("/nonexistent/collision.dsc", &c) == LoadError::FileNotFound);
    Scene scene;
    MockBackend mb;
    CHECK(scene.open("/nonexistent/scene.dsm", &mb) == LoadError::FileNotFound);
    CHECK(!scene.isOpen());
}

static void test_truncated_and_garbage() {
    auto data = readFile(g_fixture + "/scene.dsm");
    CHECK(!data.empty());
    size_t lens[] = {0, 1, 16, 31, 32, 100, data.size() / 2, data.size() - 1};
    for (size_t len : lens) {
        std::vector<uint8_t> t(data.begin(), data.begin() + long(len));
        SceneData s;
        LoadError e = loadScene(writeTemp(t, "trunc.dsm").c_str(), &s);
        CHECK(e != LoadError::None);
    }
    std::vector<uint8_t> garbage(4096);
    for (size_t i = 0; i < garbage.size(); i++) garbage[i] = uint8_t(i * 131 + 7);
    SceneData s;
    CHECK(loadScene(writeTemp(garbage, "garbage.dsm").c_str(), &s) == LoadError::BadMagic);
    CollisionData c;
    CHECK(loadCollision(writeTemp(garbage, "garbage.dsc").c_str(), &c) == LoadError::BadVersion);  // two versions: looked at first
}

// Every single-byte corruption of the metadata must be rejected or remain internally consistent.
static void test_metadata_bitflips() {
    auto data = readFile(g_fixture + "/scene.dsm");
    dsf::FileHeader h;
    memcpy(&h, data.data(), sizeof(h));
    int accepted = 0;
    for (uint32_t i = 0; i < h.meta_end; i++) {
        auto d = data;
        d[i] ^= 0xA5;
        auto* buf = static_cast<uint8_t*>(malloc(h.meta_end));
        memcpy(buf, d.data(), h.meta_end);
        SceneData s;
        LoadError e = parseScene(buf, h.meta_end, uint32_t(d.size()), &s);
        if (e == LoadError::None) {
            accepted++;  // only bytes outside the CRC (header flags) can get here
            CHECK(i < sizeof(dsf::FileHeader));
            freeScene(&s);
        } else {
            free(buf);
        }
    }
    CHECK(accepted <= 4);
}

static void test_collision_bitflips() {
    auto data = readFile(g_fixture + "/collision.dsc");
    for (size_t i = 0; i < data.size(); i += 3) {
        auto d = data;
        d[i] ^= 0x5A;
        auto* buf = static_cast<uint8_t*>(malloc(d.size()));
        memcpy(buf, d.data(), d.size());
        CollisionData c;
        if (parseCollision(buf, uint32_t(d.size()), &c) == LoadError::None) {
            CHECK(i < sizeof(dsf::FileHeader));
            freeCollision(&c);
        } else {
            free(buf);
        }
    }
}

static void test_streaming_refcounts() {
    MockBackend mb;
    {
        Scene scene;
        CHECK(scene.open((g_fixture + "/scene.dsm").c_str(), &mb) == LoadError::None);
        StreamConfig cfg;
        cfg.load_radius = 200;
        cfg.lod0_radius = 200;
        StreamStats st;
        scene.preload(Vec3(0, 2, 0), cfg, &st);
        const SceneData& s = scene.data();
        CHECK(st.loaded_blobs[0] == s.cell_count && st.loaded_blobs[1] == s.cell_count - 1);
        // one reference per cell that lists the texture
        for (uint32_t t = 0; t < s.texture_count; t++) {
            int expect = 0;
            for (uint32_t c = 0; c < s.cell_count; c++)
                for (uint32_t k = 0; k < s.cells[c].texref_count; k++) expect += s.texrefs[s.cells[c].first_texref + k] == t;
            CHECK(mb.refs[t] == expect);
        }
        uint32_t bytes = 0;
        for (auto& kv : mb.live) bytes += kv.second;
        CHECK(bytes == st.geometry_bytes && bytes == scene.geometryBytes());

        // Crow preparation evicts the gameplay view without closing the map.
        // Metadata and texture ownership must survive a complete unload/reload.
        const auto* cells = s.cells;
        const auto* parts = s.parts;
        scene.unloadAll();
        CHECK(scene.geometryBytes() == 0);
        CHECK(mb.live.empty() && mb.totalRefs() == 0);
        CHECK(scene.data().cells == cells && scene.data().parts == parts);
        scene.unloadAll(); // Safe if preparation is retried after a failed load.
        scene.preload(Vec3(0, 2, 0), cfg, &st);
        CHECK(st.loaded_blobs[0] == s.cell_count && st.loaded_blobs[1] == s.cell_count - 1);
        CHECK(scene.geometryBytes() == bytes);

        // Far away with a small radius: only the always-loaded background cell stays.
        cfg.load_radius = 10;
        cfg.lod0_radius = 5;
        for (int i = 0; i < 10; i++) scene.updateStreaming(Vec3(1000, 0, 1000), cfg, &st);
        uint32_t always = 0;
        for (uint32_t c = 0; c < s.cell_count; c++) always += (s.cells[c].flags & dsf::kCellAlwaysLoaded) ? 1 : 0;
        CHECK(always == 1);
        CHECK(st.loaded_blobs[0] == always && st.loaded_blobs[1] == 0);
        // Back again: everything reloads (sector switching).
        cfg.load_radius = 200;
        cfg.lod0_radius = 200;
        for (int i = 0; i < 40; i++) scene.updateStreaming(Vec3(0, 2, 0), cfg, &st);
        CHECK(st.loaded_blobs[0] == s.cell_count);
    }
    CHECK(mb.live.empty());
    CHECK(mb.totalRefs() == 0);
}

static void test_incremental_loading() {
    MockBackend mb;
    Scene scene;
    CHECK(scene.open((g_fixture + "/scene.dsm").c_str(), &mb) == LoadError::None);
    StreamConfig cfg;
    cfg.load_radius = cfg.lod0_radius = 200;
    cfg.bytes_per_frame = 64;  // blobs are a few hundred bytes: several frames each
    StreamStats st;
    int frames = 0, frames_loading = 0;
    while (frames < 1000) {
        scene.updateStreaming(Vec3(0, 2, 0), cfg, &st);
        CHECK(st.bytes_read <= 64);
        frames_loading += st.loading ? 1 : 0;
        frames++;
        if (!st.loading && st.loaded_blobs[0] == scene.data().cell_count && st.loaded_blobs[1] == scene.data().cell_count - 1)
            break;
    }
    CHECK(frames < 1000);
    CHECK(frames_loading > 5);
    scene.close();
    CHECK(mb.live.empty() && mb.totalRefs() == 0);
}

static void test_blob_corruption_and_alloc_failure() {
    auto data = readFile(g_fixture + "/scene.dsm");
    SceneData s;
    CHECK(loadScene((g_fixture + "/scene.dsm").c_str(), &s) == LoadError::None);
    // Corrupt one byte inside the first non-empty blob (metadata CRC still valid).
    uint32_t victim = 0;
    for (uint32_t c = 0; c < s.cell_count; c++)
        if (s.cells[c].blob_size[0]) {
            victim = c;
            break;
        }
    data[s.cells[victim].blob_offset[0] + 3] ^= 0xFF;
    freeScene(&s);
    std::string path = writeTemp(data, "blob.dsm");
    MockBackend mb;
    Scene scene;
    CHECK(scene.open(path.c_str(), &mb) == LoadError::None);
    StreamConfig cfg;
    cfg.load_radius = cfg.lod0_radius = 200;
    StreamStats st;
    scene.preload(Vec3(0, 2, 0), cfg, &st);
    CHECK(st.failed_blobs == 1);
    CHECK(!scene.blobLoaded(victim, 0));
    CHECK(scene.lastBlobError() == LoadError::CrcMismatch);
    CHECK(st.loaded_blobs[0] == scene.data().cell_count - 1);
    scene.close();
    CHECK(mb.live.empty() && mb.totalRefs() == 0);

    // Allocation failure is transient (GPU-deferred frees can become available next frame).
    // Only invalid blob data is permanently blacklisted. Preserve the OOM diagnostic and retry.
    MockBackend fail;
    fail.fail_after = 2;
    Scene s2;
    CHECK(s2.open((g_fixture + "/scene.dsm").c_str(), &fail) == LoadError::None);
    s2.preload(Vec3(0, 2, 0), cfg, &st);
    CHECK(st.failed_blobs == 0);
    CHECK(s2.lastBlobError() == LoadError::OutOfMemory);
    fail.fail_after = 0xFFFFFFFF;
    s2.preload(Vec3(0, 2, 0), cfg, &st);
    CHECK(st.failed_blobs == 0);
    CHECK(st.loaded_blobs[0] == s2.data().cell_count && st.loaded_blobs[1] == s2.data().cell_count - 1);
    s2.close();
    CHECK(fail.live.empty() && fail.totalRefs() == 0);
}

static uint32_t countItems(const Scene& scene, const VisParams& vp, DrawList* dl, int* lod1 = nullptr) {
    scene.buildDrawList(vp, dl);
    if (lod1) {
        *lod1 = 0;
        for (uint32_t i = 0; i < dl->count; i++) *lod1 += scene.data().batches[dl->items[i].batch].lod;
    }
    return dl->count;
}

static void test_visibility() {
    MockBackend mb;
    Scene scene;
    CHECK(scene.open((g_fixture + "/scene.dsm").c_str(), &mb) == LoadError::None);
    StreamConfig cfg;
    cfg.load_radius = cfg.lod0_radius = 200;
    StreamStats st;
    scene.preload(Vec3(0, 2, 0), cfg, &st);
    DrawList dl;
    CHECK(Scene::allocDrawList(&dl, scene.data().batch_count));
    const float fov = 55.0f * 3.14159265f / 180.0f;

    // Camera at room A looking at room B (+X): yaw -90 deg turns right.
    VisParams vp;
    vp.eye = Vec3(0, 2, 0);
    vp.draw_distance = 200;
    vp.lod1_distance = 1000;
    vp.frustum.build(vp.eye, -1.5707963f, 0, fov, 400.0f / 240.0f, 0.1f, 200);
    vp.use_draw_groups = false;
    countItems(scene, vp, &dl);
    uint32_t chunks_all = dl.visible_chunks;
    CHECK(chunks_all > 0);
    // Original draw groups: standing in room A (group bit 0) hides room B (group bit 1).
    vp.use_draw_groups = true;
    vp.draw_groups[0] = 1;
    vp.draw_groups[1] = vp.draw_groups[2] = vp.draw_groups[3] = 0;
    countItems(scene, vp, &dl);
    CHECK(dl.culled_groups > 0);
    CHECK(dl.visible_chunks < chunks_all);
    for (uint32_t i = 0; i < dl.count; i++) {
        const auto& ch = scene.data().chunks[dl.items[i].chunk];
        CHECK(ch.category == dsf::kCatBackground || (ch.draw_groups[0] & 1));
    }
    // Looking away from room B with groups off: room B is frustum culled.
    vp.use_draw_groups = false;
    vp.eye = Vec3(36, 2, 0);
    vp.frustum.build(vp.eye, 1.5707963f, 0, fov, 400.0f / 240.0f, 0.1f, 200);  // looking -X (left)
    countItems(scene, vp, &dl);
    CHECK(dl.culled_frustum > 0);
    // LOD: with a small LOD1 distance, far chunks use blob 1.
    vp.eye = Vec3(0, 2, 30);
    vp.lod1_distance = 5;
    vp.frustum.build(vp.eye, 0, 0, fov, 400.0f / 240.0f, 0.1f, 200);  // looking -Z towards room A
    int lod1 = 0;
    countItems(scene, vp, &dl, &lod1);
    CHECK(dl.lod1_chunks > 0 && lod1 > 0);
    // Draw list is sorted by key (state sorting).
    for (uint32_t i = 1; i < dl.count; i++) CHECK(dl.items[i - 1].key <= dl.items[i].key);
    // Draw distance culls everything but the background.
    vp.draw_distance = 1;
    countItems(scene, vp, &dl);
    CHECK(dl.culled_distance > 0);
    Scene::freeDrawList(&dl);
    scene.close();
    CHECK(mb.live.empty() && mb.totalRefs() == 0);
}

static void test_collision_queries_and_walk() {
    CollisionData c;
    CHECK(loadCollision((g_fixture + "/collision.dsc").c_str(), &c) == LoadError::None);
    CollisionWorld w;
    CHECK(w.init(&c));
    RayHit hit;
    CHECK(w.raycastDown(Vec3(0, 5, 0), 50, &hit));
    CHECK(std::fabs(hit.point.y - 0.5f) < 1e-4f && hit.part == 0 && hit.normal.y > 0.99f);
    CHECK(w.raycastDown(Vec3(40, 5, 1), 50, &hit) && hit.part == 1);
    CHECK(!w.raycastDown(Vec3(100, 5, 100), 50, &hit));
    CHECK(!w.raycastDown(Vec3(0, 5, 0), 2, &hit));  // max distance respected
    // Horizontal ray against the wall at z = -4, crossing several grid cells.
    CHECK(w.raycast(Vec3(0, 2, 3.9f), Vec3(0, 0, -1), 50, &hit));
    CHECK(std::fabs(hit.t - 7.9f) < 1e-3f);
    // Sphere pushed out of the wall.
    Vec3 p(0, 2, -3.8f);
    Vec3 gn;
    CHECK(w.resolveSphere(&p, 0.35f, 4, &gn) > 0);
    CHECK(p.z >= -4.0f + 0.35f - 1e-3f);

    // Walk mode: stays on the floor, is stopped by the wall.
    FreeCamera cam;
    cam.setStart(Vec3(0, 0.5f + FreeCamera::kEyeHeight, 0), 0);
    CameraInput in;
    in.toggle_walk = true;
    cam.update(in, 0.033f, &w);
    CHECK(cam.mode() == FreeCamera::Mode::Walk);
    in = CameraInput();
    in.move_z = 1;  // forward = -Z, towards the wall
    for (int i = 0; i < 120; i++) cam.update(in, 0.033f, &w);
    CHECK(cam.grounded());
    CHECK(std::fabs(cam.position().y - (0.5f + FreeCamera::kEyeHeight)) < 0.05f);
    CHECK(cam.position().z > -4.0f + FreeCamera::kRadius - 0.05f);
    // Reset returns to the start.
    in = CameraInput();
    in.reset = true;
    cam.update(in, 0.033f, &w);
    CHECK(std::fabs(cam.position().z) < 1e-5f);
    w.shutdown();
    freeCollision(&c);
}

static void test_character() {
    if (g_real.empty()) {
        printf("character: skipped (no converted map given)\n");
        return;
    }
    std::string path = g_real + "/chars/c2500/c2500.dsa";
    CharacterData c;
    LoadError e = loadCharacter(path.c_str(), &c);
    CHECK(e == LoadError::None);
    if (e != LoadError::None) return;
    std::vector<Mat34> model(c.bone_count), skin(c.bone_count);
    // Static pose: skin matrices of every bone used by a palette must be identity.
    evaluatePose(c, -1, 0, model.data(), skin.data());
    float worst = 0;
    for (uint32_t bi = 0; bi < c.batch_count; bi++)
        for (uint32_t k = 0; k < c.batches[bi].palette_count; k++) {
            const Mat34& m = skin[c.batches[bi].palette[k]];
            for (int r = 0; r < 3; r++)
                for (int col = 0; col < 4; col++) {
                    float expect = (r == col) ? 1.0f : 0.0f;
                    worst = std::fmax(worst, std::fabs(m.m[r][col] - expect));
                }
        }
    printf("character: %lu bones, %lu batches, %lu anims, %lu events; bind-pose skin error %.2e\n",
           (unsigned long)c.bone_count, (unsigned long)c.batch_count, (unsigned long)c.anim_count,
           (unsigned long)c.event_count, worst);
    CHECK(worst < 2e-3f);
    // Animated poses stay finite and bounded; events are found inside their windows.
    for (uint32_t a = 0; a < c.anim_count; a++) {
        for (float t = 0; t < c.anims[a].duration * 2; t += 0.37f) {
            evaluatePose(c, int(a), t, model.data(), skin.data());
            for (uint32_t b = 0; b < c.bone_count; b++)
                for (int r = 0; r < 3; r++) {
                    CHECK(std::isfinite(skin[b].m[r][3]));
                    CHECK(std::fabs(model[b].m[r][3]) < 10.0f);
                }
        }
        for (uint32_t ev = c.anims[a].first_event; ev < c.anims[a].first_event + c.anims[a].event_count; ev++) {
            const dsf::TaeEvent* act[16];
            float mid = (c.events[ev].start + c.events[ev].end) * 0.5f;
            if (mid >= c.anims[a].duration || c.events[ev].end <= c.events[ev].start) continue;  // past the end
            uint32_t n = activeEvents(c, int(a), mid, act, 16);
            bool found = false;
            for (uint32_t i = 0; i < n; i++) found |= act[i] == &c.events[ev];
            CHECK(found);
        }
    }
    // Corruption never crashes the loader.
    auto data = readFile(path);
    for (size_t i = 0; i < data.size(); i += data.size() / 1500 + 1) {
        auto d = data;
        d[i] ^= 0x5A;
        auto* buf = static_cast<uint8_t*>(malloc(d.size()));
        memcpy(buf, d.data(), d.size());
        CharacterData x;
        if (parseCharacter(buf, uint32_t(d.size()), &x) == LoadError::None) freeCharacter(&x);
        else free(buf);
    }
    freeCharacter(&c);
}

static void test_real_map() {
    if (g_real.empty()) {
        printf("real map: skipped (no converted map given)\n");
        return;
    }
    MockBackend mb;
    Scene scene;
    LoadError e = scene.open((g_real + "/scene.dsm").c_str(), &mb);
    CHECK(e == LoadError::None);
    if (e != LoadError::None) return;
    const SceneData& s = scene.data();
    StreamConfig cfg;
    cfg.load_radius = 80;
    cfg.lod0_radius = 40;
    cfg.geometry_budget = 64u << 20;
    StreamStats st;
    Vec3 start = vec3(s.info->start_pos);
    scene.preload(start, cfg, &st);
    CHECK(st.failed_blobs == 0);
    CHECK(st.loaded_blobs[0] > 0 && st.loaded_blobs[1] > 0);
    CollisionData c;
    CHECK(loadCollision((g_real + "/collision.dsc").c_str(), &c) == LoadError::None);
    CollisionWorld w;
    w.init(&c);
    RayHit hit;
    CHECK(w.raycastDown(start + Vec3(0, 0.5f, 0), 10, &hit));  // the player start stands on collision
    DrawList dl;
    Scene::allocDrawList(&dl, s.batch_count);
    VisParams vp;
    vp.eye = start;
    vp.frustum.build(start, s.info->start_yaw, 0, 0.96f, 400.0f / 240.0f, 0.15f, 80);
    memcpy(vp.draw_groups, c.parts[hit.part].display_groups, sizeof(vp.draw_groups));
    scene.buildDrawList(vp, &dl);
    CHECK(dl.count > 0);
    printf("real map: %lu cells, preload %lu+%lu blobs %.1f MiB, start view %lu batches %lu tris (part %s)\n",
           (unsigned long)s.cell_count, (unsigned long)st.loaded_blobs[0], (unsigned long)st.loaded_blobs[1],
           st.geometry_bytes / 1048576.0, (unsigned long)dl.count, (unsigned long)dl.triangles, c.parts[hit.part].name);
    // Walk the map through all entity points: sector switching under the real budget.
    cfg.geometry_budget = 20u << 20;
    for (uint32_t i = 0; i < s.entity_count; i++)
        for (int f = 0; f < 200; f++) scene.updateStreaming(vec3(s.entities[i].pos), cfg, &st);
    CHECK(st.failed_blobs == 0 && st.geometry_bytes <= cfg.geometry_budget);
    Scene::freeDrawList(&dl);
    w.shutdown();
    freeCollision(&c);
    scene.close();
    CHECK(mb.live.empty() && mb.totalRefs() == 0);
}

int main(int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <fixture_dir> [real_map_dir [gameplay_map_dir [--boss-only]]]\n", argv[0]);
        return 2;
    }
    g_fixture = argv[1];
    if (argc > 2) g_real = argv[2];
    if (argc > 3) g_gameplay = argv[3];
    if (argc > 4 && !strcmp(argv[4], "--combat-only")) {
        runCombatTests(g_gameplay, &g_checks, &g_failures);
        printf("%d checks, %d failures (combat-only)\n", g_checks, g_failures);
        return g_failures ? 1 : 0;
    }
    if (argc > 4 && !strcmp(argv[4], "--motion-only")) {
        runAgentMotionTests(g_gameplay, &g_checks, &g_failures);
        printf("%d checks, %d failures (motion-only)\n", g_checks, g_failures);
        return g_failures ? 1 : 0;
    }
    if (argc > 4 && !strcmp(argv[4], "--boss-only")) {
        runBossTests(g_real.c_str(), g_gameplay, &g_checks, &g_failures);
        printf("%d checks, %d failures (boss-only)\n", g_checks, g_failures);
        return g_failures ? 1 : 0;
    }
    runCoreTests(&g_checks, &g_failures);
    test_load_fixture();
    test_missing_files();
    test_truncated_and_garbage();
    test_metadata_bitflips();
    test_collision_bitflips();
    test_streaming_refcounts();
    test_incremental_loading();
    test_async_reader_path();
    test_blob_corruption_and_alloc_failure();
    test_visibility();
    test_collision_queries_and_walk();
    test_real_map();
    test_character();
    runAnimationTests(g_real, &g_checks, &g_failures);
    runCompositeCharacterTests(&g_checks, &g_failures);
    runCollisionQueryTests(g_fixture, g_real, &g_checks, &g_failures);
    runNavigationTests(g_real, &g_checks, &g_failures);
    runAgentMotionTests(g_gameplay, &g_checks, &g_failures);
    runCameraTests(&g_checks, &g_failures);
    runCutsceneTests(&g_checks, &g_failures);
    runCutsceneSoundPlaybackTests(&g_checks, &g_failures);
    if (g_gameplay) {  // both read the converted cutscene files of the gameplay map
        runCutsceneCameraDiagnosticTests(g_gameplay, &g_checks, &g_failures);
        runRemoActorPlaybackTests(g_gameplay, &g_checks, &g_failures);
    } else {
        printf("cutscene camera diagnostic, REMO actor playback: skipped (no gameplay map given)\n");
    }
    runDoorTests(g_gameplay, &g_checks, &g_failures);
    runAudioTests(g_gameplay, &g_checks, &g_failures);
    runCombatTests(g_gameplay, &g_checks, &g_failures);
    runBossTests(g_real.c_str(), g_gameplay, &g_checks, &g_failures);
    runProgressionTests(&g_checks, &g_failures);
    runEnemyAiTests(&g_checks, &g_failures);
    runAgentMotionTests(g_gameplay, &g_checks, &g_failures);
    runAsyncWriterTests(&g_checks, &g_failures);
    runProfilerTests(&g_checks, &g_failures);
    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
